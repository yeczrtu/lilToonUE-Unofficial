#include "lilToonRayTracedShadowPass.h"
#include "lilToonPlatformSupport.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "DeferredShadingRenderer.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "Misc/EngineVersionComparison.h"
#include "RHI.h"
#include "RayTracing/RayTracingMaterialHitShaders.h"
#include "RayTracing/RaytracingOptions.h"
#include "RayTracingDefinitions.h"
#include "RayTracingShaderBindingLayout.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderUtils.h"
#include "RendererUtils.h"
#include "SceneRendererInterface.h"
#include "SceneRendering.h"
#include "ShaderCore.h"
#include "ShaderParameterStruct.h"
#include "lilToonMeshPassProcessor.h"
#include "lilToonRayTracingActivation.h"
#include "lilToonRendererSettingsSnapshot.h"

#if RHI_RAYTRACING
/**
 * The uniform buffers that platforms with a ray tracing shader binding layout read
 * through static slots instead of shader parameters. Unset on other platforms. The view
 * buffer is the lilToon pass view, not the engine's. The caller owns the binding scope:
 * a returned FScopedUniformBufferStaticBindings would clear the bindings again whenever
 * the compiler copies it instead of eliding the copy.
 */
TOptional<FUniformBufferStaticBindings> GetlilToonRayTracingStaticBindings(
	const FViewInfo& View,
	FRHIUniformBuffer* ViewUniformBuffer,
	FRHIUniformBuffer* SceneUniformBuffer,
	FRHIUniformBuffer* NaniteRayTracingUniformBuffer)
{
	const FShaderBindingLayout* BindingLayout = RayTracing::GetShaderBindingLayout(View.GetShaderPlatform());
	if (!BindingLayout)
	{
		return {};
	}
	FRHIUniformBuffer* const StaticBuffers[] = {
		ViewUniformBuffer,
		SceneUniformBuffer,
		NaniteRayTracingUniformBuffer,
		View.LumenHardwareRayTracingUniformBuffer.GetReference(),
	};
	FUniformBufferStaticBindings Bindings(&BindingLayout->RHILayout);
	for (FRHIUniformBuffer* Buffer : StaticBuffers)
	{
		Bindings.AddUniformBuffer(Buffer);
	}
	return Bindings;
}
#endif // RHI_RAYTRACING

namespace
{
constexpr uint32 GlilToonRayTracedShadowMaxSamplesPerPixel = 16u;
constexpr uint32 GlilToonRayTracedShadowMaxFilterPasses = 4u;
constexpr float GlilToonRayTracedShadowMinResolutionScale = 0.25f;
constexpr float GlilToonRayTracedShadowMaxHalfFloat = 65504.0f;
constexpr float GlilToonRayTracedShadowRayTMinCm = 0.01f;

FDelegateHandle GlilToonPrepareRayTracingHandle;

#if RHI_RAYTRACING
bool ArelilToonRayTracingMaskedShadowMaterialsEnabledInternal()
{
	static const IConsoleVariable* CompileMaterialAHS =
		IConsoleManager::Get().FindConsoleVariable(TEXT("r.RayTracing.CompileMaterialAHS"));
	static const IConsoleVariable* EnableMaterials =
		IConsoleManager::Get().FindConsoleVariable(TEXT("r.RayTracing.EnableMaterials"));
	static const IConsoleVariable* EnableShadowMaterials =
		IConsoleManager::Get().FindConsoleVariable(TEXT("r.RayTracing.Shadows.EnableMaterials"));

	// All three controls are render-thread-safe engine CVars. Treat a missing
	// control as unsupported: without the material any-hit path, Masked casters
	// are bound as opaque and violate the RayTracedSoft caster contract.
	// IConsoleVariable::GetInt is safe for the game/render/worker-thread reads
	// used here and matches the engine RayTracingMaterialHitShaders access path.
	return CompileMaterialAHS && CompileMaterialAHS->GetInt() != 0 &&
		EnableMaterials && EnableMaterials->GetInt() != 0 &&
		EnableShadowMaterials && EnableShadowMaterials->GetInt() != 0;
}

class FlilToonRayTracedShadowRGS final : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FlilToonRayTracedShadowRGS)
	SHADER_USE_ROOT_PARAMETER_STRUCT(FlilToonRayTracedShadowRGS, FGlobalShader)

public:
	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return lilToon::Platform::AllowsRayTracing(Parameters.Platform) && ShouldCompileRayTracingShadersForProject(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(
		const FGlobalShaderPermutationParameters& Parameters,
		FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("UE_RAY_TRACING_DYNAMIC_CLOSEST_HIT_SHADER"), 0);
		OutEnvironment.SetDefine(TEXT("UE_RAY_TRACING_DYNAMIC_ANY_HIT_SHADER"), 1);
		OutEnvironment.SetDefine(TEXT("UE_RAY_TRACING_DYNAMIC_MISS_SHADER"), 0);
		OutEnvironment.SetDefine(TEXT("UE_RAY_TRACING_COHERENT_RAYS"), 1);
	}

	static ERayTracingPayloadType GetRayTracingPayloadType(const int32 PermutationId)
	{
		return ERayTracingPayloadType::RayTracingMaterial;
	}

	static const FShaderBindingLayout* GetShaderBindingLayout(const FShaderPermutationParameters& Parameters)
	{
		return RayTracing::GetShaderBindingLayout(Parameters.Platform);
	}

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, ViewUniformBuffer)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FNaniteRayTracingUniformParameters, NaniteRayTracing)
		SHADER_PARAMETER_RDG_BUFFER_SRV(RaytracingAccelerationStructure, TLAS)

		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, ReceiverDepth)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float2>, ReceiverNormal)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, ReceiverCoverageAndLightingChannels)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float2>, OutputRawVisibilityAndHitDistance)

		SHADER_PARAMETER(FIntRect, ReceiverViewRect)
		SHADER_PARAMETER(FIntRect, ViewRect)
		SHADER_PARAMETER(FIntPoint, OutputExtent)
		SHADER_PARAMETER(FVector3f, LightDirection)
		SHADER_PARAMETER(float, DirectionalSourceRadius)
		SHADER_PARAMETER(float, NormalBias)
		SHADER_PARAMETER(float, SlopeBias)
		SHADER_PARAMETER(float, TraceDistance)
		SHADER_PARAMETER(float, MaxOutputHitDistance)
		SHADER_PARAMETER(uint32, SamplesPerPixel)
		SHADER_PARAMETER(uint32, LightLightingChannelMask)
		SHADER_PARAMETER(uint32, RayTracingInstanceMask)
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(
	FlilToonRayTracedShadowRGS,
	"/Plugin/lilToonUE/Private/lilToonRayTracedShadow.usf",
	"MainRGS",
	SF_RayGen);
#endif // RHI_RAYTRACING

class FlilToonShadowFilterCS final : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FlilToonShadowFilterCS)
	SHADER_USE_PARAMETER_STRUCT(FlilToonShadowFilterCS, FGlobalShader)

public:
	static constexpr uint32 ThreadGroupSizeX = 8u;
	static constexpr uint32 ThreadGroupSizeY = 8u;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
	}

	static void ModifyCompilationEnvironment(
		const FGlobalShaderPermutationParameters& Parameters,
		FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("LILTOON_SHADOW_FILTER_GROUP_SIZE_X"), ThreadGroupSizeX);
		OutEnvironment.SetDefine(TEXT("LILTOON_SHADOW_FILTER_GROUP_SIZE_Y"), ThreadGroupSizeY);
	}

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, ViewUniformBuffer)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float2>, InputVisibilityAndHitDistance)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, ReceiverDepth)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float2>, ReceiverNormal)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, ReceiverCoverageAndLightingChannels)
		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float2>, OutputVisibilityAndHitDistance)

		SHADER_PARAMETER(FIntRect, ReceiverViewRect)
		SHADER_PARAMETER(FIntRect, ViewRect)
		SHADER_PARAMETER(FIntPoint, OutputExtent)
		SHADER_PARAMETER(uint32, LightLightingChannelMask)
		SHADER_PARAMETER(uint32, FilterStep)
		SHADER_PARAMETER(float, DepthWeightScale)
		SHADER_PARAMETER(float, NormalWeightExponent)
		SHADER_PARAMETER(float, HitDistanceWeightScale)
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(
	FlilToonShadowFilterCS,
	"/Plugin/lilToonUE/Private/lilToonShadowFilter.usf",
	"MainCS",
	SF_Compute);

bool ValidateReceiverInputs(const FlilToonRayTracedShadowInputs& Inputs, FIntRect& OutReceiverViewRect)
{
	if (!Inputs.ReceiverDepth || !Inputs.ReceiverNormal || !Inputs.ReceiverCoverageAndLightingChannels)
	{
		return false;
	}

	if (Inputs.ReceiverDepth->Desc.NumSamples != 1 ||
		Inputs.ReceiverNormal->Desc.NumSamples != 1 ||
		Inputs.ReceiverCoverageAndLightingChannels->Desc.NumSamples != 1)
	{
		return false;
	}

	if (Inputs.ReceiverNormal->Desc.Format != PF_G16R16F ||
		Inputs.ReceiverCoverageAndLightingChannels->Desc.Format != PF_R8_UINT)
	{
		return false;
	}

	const FIntPoint SharedExtent(
		FMath::Min3(
			Inputs.ReceiverDepth->Desc.Extent.X,
			Inputs.ReceiverNormal->Desc.Extent.X,
			Inputs.ReceiverCoverageAndLightingChannels->Desc.Extent.X),
		FMath::Min3(
			Inputs.ReceiverDepth->Desc.Extent.Y,
			Inputs.ReceiverNormal->Desc.Extent.Y,
			Inputs.ReceiverCoverageAndLightingChannels->Desc.Extent.Y));
	const FIntRect TextureRect(FIntPoint::ZeroValue, SharedExtent);
	OutReceiverViewRect = Inputs.ReceiverViewRect;
	OutReceiverViewRect.Clip(TextureRect);

	return Inputs.ViewUniformBuffer.IsValid() &&
		Inputs.ViewRect.Area() > 0 &&
		OutReceiverViewRect.Area() > 0 &&
		FMath::IsFinite(Inputs.LightDirection.X) &&
		FMath::IsFinite(Inputs.LightDirection.Y) &&
		FMath::IsFinite(Inputs.LightDirection.Z) &&
		Inputs.LightDirection.SizeSquared() > UE_SMALL_NUMBER &&
		FMath::IsFinite(Inputs.DirectionalSourceRadius) &&
		FMath::IsFinite(Inputs.NormalBias) &&
		FMath::IsFinite(Inputs.SlopeBias) &&
		FMath::IsFinite(Inputs.TraceDistance) &&
		FMath::IsFinite(Inputs.ResolutionScale) &&
		(Inputs.LightLightingChannelMask & 0x7u) != 0u &&
		(Inputs.RayTracingInstanceMask & 0xffu) != 0u &&
		Inputs.TraceDistance > GlilToonRayTracedShadowRayTMinCm;
}

#if RHI_RAYTRACING
void PreparelilToonRayTracedShadow(
	const FViewInfo& View,
	TArray<FRHIRayTracingShader*>& OutRayGenShaders)
{
	const FlilToonRendererSettingsSnapshot& Settings =
		GetlilToonRendererSettingsSnapshot_RenderThread();
	if (!Settings.RequestsRayTracedSoftSceneShadow() ||
		!ArelilToonRayTracingMaskedShadowMaterialsEnabledInternal() ||
		(View.Family && View.Family->EngineShowFlags.PathTracing) ||
		IsForwardShadingEnabled(View.GetShaderPlatform()) ||
		!ShouldCompileRayTracingShadersForProject(View.GetShaderPlatform()))
	{
		return;
	}

	FlilToonRayTracingActivationViewFamilyData* ActivationData =
		View.Family
			? const_cast<FSceneViewFamily*>(View.Family)->GetExtentionData<
				FlilToonRayTracingActivationViewFamilyData>()
			: nullptr;
	if (!ActivationData ||
		!ActivationData->bActivationBridgeApplied ||
		ActivationData->RequestedBackend != ElilToonSceneShadowMode::RayTracedSoft)
	{
		return;
	}

	TShaderMapRef<FlilToonRayTracedShadowRGS> RayGenerationShader(View.ShaderMap);
	OutRayGenShaders.Add(RayGenerationShader.GetRayTracingShader());
	ActivationData->bRayTracedShadowRGSPrepared = true;
}
#endif
}

void RegisterlilToonRayTracedShadowDelegates()
{
#if RHI_RAYTRACING
	if (!GlilToonPrepareRayTracingHandle.IsValid())
	{
		GlilToonPrepareRayTracingHandle =
			FGlobalIlluminationPluginDelegates::PrepareRayTracing().AddStatic(
				&PreparelilToonRayTracedShadow);
	}
#endif
}

void UnregisterlilToonRayTracedShadowDelegates()
{
#if RHI_RAYTRACING
	if (GlilToonPrepareRayTracingHandle.IsValid())
	{
		FGlobalIlluminationPluginDelegates::PrepareRayTracing().Remove(
			GlilToonPrepareRayTracingHandle);
		GlilToonPrepareRayTracingHandle.Reset();
	}
#endif
}

bool IslilToonRayTracedShadowSupported(const FViewInfo& View)
{
	if (!lilToon::Platform::AllowsRayTracing(View.GetShaderPlatform())) return false;
#if RHI_RAYTRACING
	if (View.Family && View.Family->EngineShowFlags.PathTracing)
	{
		return false;
	}
	const FlilToonRayTracingActivationViewFamilyData* ActivationData =
		View.Family
			? View.Family->GetExtentionData<
				FlilToonRayTracingActivationViewFamilyData>()
			: nullptr;
	if (!ActivationData ||
		ActivationData->RequestedBackend != ElilToonSceneShadowMode::RayTracedSoft ||
		!ActivationData->bRayTracedShadowRGSPrepared)
	{
		return false;
	}
	return GRHISupportsRayTracing &&
		GRHISupportsRayTracingShaders &&
		ArelilToonRayTracedShadowMaterialsEnabled() &&
		!IsForwardShadingEnabled(View.GetShaderPlatform()) &&
		ShouldCompileRayTracingShadersForProject(View.GetShaderPlatform()) &&
		View.GetFeatureLevel() >= ERHIFeatureLevel::SM6 &&
		View.IsRayTracingAllowedForView() &&
		View.HasRayTracingScene() &&
		View.MaterialRayTracingData.PipelineState != nullptr &&
		View.MaterialRayTracingData.ShaderBindingTable.IsValid();
#else
	return false;
#endif
}

bool ArelilToonRayTracedShadowMaterialsEnabled()
{
#if RHI_RAYTRACING
	return ArelilToonRayTracingMaskedShadowMaterialsEnabledInternal();
#else
	return false;
#endif
}

FlilToonRayTracedShadowOutputs AddlilToonRayTracedShadowPasses(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonRayTracedShadowInputs& Inputs)
{
	FlilToonRayTracedShadowOutputs Outputs;

#if RHI_RAYTRACING
	FIntRect ReceiverViewRect;
	if (!IslilToonRayTracedShadowSupported(View) ||
		!ValidateReceiverInputs(Inputs, ReceiverViewRect) ||
		!View.ViewUniformBuffer)
	{
		return Outputs;
	}

	const float ResolutionScale = FMath::Clamp(
		Inputs.ResolutionScale,
		GlilToonRayTracedShadowMinResolutionScale,
		1.0f);
	Outputs.Extent = FIntPoint(
		FMath::Max(FMath::CeilToInt(static_cast<float>(ReceiverViewRect.Width()) * ResolutionScale), 1),
		FMath::Max(FMath::CeilToInt(static_cast<float>(ReceiverViewRect.Height()) * ResolutionScale), 1));
	Outputs.ViewRect = FIntRect(FIntPoint::ZeroValue, Outputs.Extent);
	const FRDGTextureDesc VisibilityDesc = FRDGTextureDesc::Create2D(
		Outputs.Extent,
		PF_G16R16F,
		FClearValueBinding::None,
		TexCreate_ShaderResource | TexCreate_UAV);
	Outputs.RawVisibilityAndHitDistance = GraphBuilder.CreateTexture(
		VisibilityDesc,
		TEXT("lilToon.RayTracedShadow.RawVisibilityAndHitDistance"));

	FlilToonRayTracedShadowRGS::FParameters* RayParameters =
		GraphBuilder.AllocParameters<FlilToonRayTracedShadowRGS::FParameters>();
	RayParameters->ViewUniformBuffer = Inputs.ViewUniformBuffer;
	RayParameters->Scene = GetSceneUniformBufferRef(GraphBuilder, View);
#if UE_VERSION_OLDER_THAN(5, 9, 0)
	RayParameters->NaniteRayTracing = Nanite::GetPublicGlobalRayTracingUniformBuffer();
#else
	// UE 5.9 creates the Nanite ray tracing uniform buffer per scene renderer.
	RayParameters->NaniteRayTracing = Nanite::GetPublicRayTracingUniformBuffer(GraphBuilder);
#endif
	RayParameters->TLAS = View.GetRayTracingSceneLayerViewChecked(ERayTracingSceneLayer::Base);
	RayParameters->ReceiverDepth = Inputs.ReceiverDepth;
	RayParameters->ReceiverNormal = Inputs.ReceiverNormal;
	RayParameters->ReceiverCoverageAndLightingChannels = Inputs.ReceiverCoverageAndLightingChannels;
	RayParameters->OutputRawVisibilityAndHitDistance =
		GraphBuilder.CreateUAV(Outputs.RawVisibilityAndHitDistance);
	RayParameters->ReceiverViewRect = ReceiverViewRect;
	RayParameters->ViewRect = Inputs.ViewRect;
	RayParameters->OutputExtent = Outputs.Extent;
	RayParameters->LightDirection = Inputs.LightDirection.GetSafeNormal();
	RayParameters->DirectionalSourceRadius = FMath::Clamp(Inputs.DirectionalSourceRadius, 0.0f, 0.9999f);
	RayParameters->NormalBias = FMath::Max(Inputs.NormalBias, 0.0f);
	RayParameters->SlopeBias = FMath::Max(Inputs.SlopeBias, 0.0f);
	RayParameters->TraceDistance = FMath::Max(Inputs.TraceDistance, GlilToonRayTracedShadowRayTMinCm);
	RayParameters->MaxOutputHitDistance = GlilToonRayTracedShadowMaxHalfFloat;
	// A clamped zero-radius light produces the same ray for every sample, so one
	// trace preserves both visibility and closest-hit distance exactly.
	RayParameters->SamplesPerPixel =
		RayParameters->DirectionalSourceRadius == 0.0f
		? 1u
		: FMath::Clamp(
			Inputs.SamplesPerPixel,
			1u,
			GlilToonRayTracedShadowMaxSamplesPerPixel);
	RayParameters->LightLightingChannelMask = Inputs.LightLightingChannelMask & 0x7u;
	RayParameters->RayTracingInstanceMask = Inputs.RayTracingInstanceMask & 0xffu;

	TShaderMapRef<FlilToonRayTracedShadowRGS> RayGenerationShader(View.ShaderMap);
	GraphBuilder.AddPass(
		RDG_EVENT_NAME(
			"lilToon.RayTracedShadow spp=%u %dx%d",
			RayParameters->SamplesPerPixel,
			Outputs.Extent.X,
			Outputs.Extent.Y),
		RayParameters,
		ERDGPassFlags::Compute,
		[&View, RayGenerationShader, RayParameters, OutputExtent = Outputs.Extent](FRHICommandList& RHICmdList)
		{
			FRHIBatchedShaderParameters& GlobalResources = RHICmdList.GetScratchShaderParameters();
			SetShaderParameters(GlobalResources, RayGenerationShader, *RayParameters);

			const TOptional<FUniformBufferStaticBindings> StaticBindings =
				GetlilToonRayTracingStaticBindings(
					View,
					RayParameters->ViewUniformBuffer.GetUniformBuffer(),
					RayParameters->Scene->GetRHI(),
					RayParameters->NaniteRayTracing->GetRHI());
			TOptional<FScopedUniformBufferStaticBindings> StaticBindingScope;
			if (StaticBindings.IsSet())
			{
				StaticBindingScope.Emplace(RHICmdList, StaticBindings.GetValue());
			}

			RHICmdList.RayTraceDispatch(
				View.MaterialRayTracingData.PipelineState,
				RayGenerationShader.GetRayTracingShader(),
				View.MaterialRayTracingData.ShaderBindingTable,
				GlobalResources,
				OutputExtent.X,
				OutputExtent.Y);
		});

	FRDGTextureRef FilterInput = Outputs.RawVisibilityAndHitDistance;
	const uint32 FilterPassCount = FMath::Clamp(
		Inputs.FilterPassCount,
		0u,
		GlilToonRayTracedShadowMaxFilterPasses);
	for (uint32 PassIndex = 0; PassIndex < FilterPassCount; ++PassIndex)
	{
		FRDGTextureRef FilterOutput = GraphBuilder.CreateTexture(
			VisibilityDesc,
			PassIndex + 1u == FilterPassCount
				? TEXT("lilToon.RayTracedShadow.FilteredVisibilityAndHitDistance")
				: TEXT("lilToon.RayTracedShadow.FilterScratch"));

		FlilToonShadowFilterCS::FParameters* FilterParameters =
			GraphBuilder.AllocParameters<FlilToonShadowFilterCS::FParameters>();
		FilterParameters->ViewUniformBuffer = Inputs.ViewUniformBuffer;
		FilterParameters->InputVisibilityAndHitDistance = FilterInput;
		FilterParameters->ReceiverDepth = Inputs.ReceiverDepth;
		FilterParameters->ReceiverNormal = Inputs.ReceiverNormal;
		FilterParameters->ReceiverCoverageAndLightingChannels =
			Inputs.ReceiverCoverageAndLightingChannels;
		FilterParameters->OutputVisibilityAndHitDistance = GraphBuilder.CreateUAV(FilterOutput);
		FilterParameters->ReceiverViewRect = ReceiverViewRect;
		FilterParameters->ViewRect = Inputs.ViewRect;
		FilterParameters->OutputExtent = Outputs.Extent;
		FilterParameters->LightLightingChannelMask = Inputs.LightLightingChannelMask & 0x7u;
		FilterParameters->FilterStep = 1u << PassIndex;
		// Plane-distance weight is expressed in inverse centimetres.
		FilterParameters->DepthWeightScale = 1.0f;
		FilterParameters->NormalWeightExponent = 32.0f;
		FilterParameters->HitDistanceWeightScale = 2.0f;

		TShaderMapRef<FlilToonShadowFilterCS> FilterShader(View.ShaderMap);
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME(
				"lilToon.RayTracedShadow.SpatialFilter step=%u",
				FilterParameters->FilterStep),
			FilterShader,
			FilterParameters,
			FComputeShaderUtils::GetGroupCount(
				Outputs.Extent,
				FIntPoint(
					FlilToonShadowFilterCS::ThreadGroupSizeX,
					FlilToonShadowFilterCS::ThreadGroupSizeY)));

		FilterInput = FilterOutput;
	}

	Outputs.FilteredVisibilityAndHitDistance = FilterInput;
#endif // RHI_RAYTRACING

	return Outputs;
}
