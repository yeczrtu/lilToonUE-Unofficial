#include "lilToonRayTracedAmbientOcclusion.h"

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
#include "lilToonPlatformSupport.h"
#include "lilToonRayTracedShadowPass.h"
#include "lilToonRayTracingActivation.h"
#include "lilToonRendererSettingsSnapshot.h"

namespace
{
constexpr int32 GlilToonRayTracedAmbientOcclusionMaxRayCount = 16;

FDelegateHandle GlilToonPrepareRayTracedAmbientOcclusionHandle;

#if RHI_RAYTRACING
class FlilToonRayTracedAmbientOcclusionRGS final : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FlilToonRayTracedAmbientOcclusionRGS)
	SHADER_USE_ROOT_PARAMETER_STRUCT(FlilToonRayTracedAmbientOcclusionRGS, FGlobalShader)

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
		// The rays end at their first accepted hit without a closest-hit shader; masked materials run their any-hit shader.
		OutEnvironment.SetDefine(TEXT("UE_RAY_TRACING_DYNAMIC_CLOSEST_HIT_SHADER"), 0);
		OutEnvironment.SetDefine(TEXT("UE_RAY_TRACING_DYNAMIC_ANY_HIT_SHADER"), 1);
		OutEnvironment.SetDefine(TEXT("UE_RAY_TRACING_DYNAMIC_MISS_SHADER"), 0);
		OutEnvironment.SetDefine(TEXT("UE_RAY_TRACING_COHERENT_RAYS"), 0);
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

		// lilToonAmbientOcclusionCommon.ush
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, AODepthTexture)
		SHADER_PARAMETER(FIntPoint, AOViewSize)
		SHADER_PARAMETER(FVector4f, AOTexelToViewRay)
		SHADER_PARAMETER(FVector2f, AOSceneRayOffset)
		SHADER_PARAMETER(float, AOPerspective)

		SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, OutVisibility)
		SHADER_PARAMETER(FIntPoint, AORectMin)
		SHADER_PARAMETER(float, AORadius)
		SHADER_PARAMETER(uint32, AORayCount)
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(
	FlilToonRayTracedAmbientOcclusionRGS,
	"/Plugin/lilToonUE/Private/lilToonRayTracedAmbientOcclusion.usf",
	"MainRGS",
	SF_RayGen);

bool ArelilToonRayTracedAmbientOcclusionMaterialsEnabledInternal()
{
	static const IConsoleVariable* CompileMaterialAHS =
		IConsoleManager::Get().FindConsoleVariable(TEXT("r.RayTracing.CompileMaterialAHS"));
	static const IConsoleVariable* EnableMaterials =
		IConsoleManager::Get().FindConsoleVariable(TEXT("r.RayTracing.EnableMaterials"));

	// Without the materials' own hit groups every surface is bound as the opaque default material, and a cutout would
	// occlude as its whole polygon. A missing control counts as unsupported. IConsoleVariable::GetInt is safe on the
	// game, render and worker threads that call this.
	return CompileMaterialAHS && CompileMaterialAHS->GetInt() != 0 &&
		EnableMaterials && EnableMaterials->GetInt() != 0;
}

void PreparelilToonRayTracedAmbientOcclusion(
	const FViewInfo& View,
	TArray<FRHIRayTracingShader*>& OutRayGenShaders)
{
	const FlilToonRendererSettingsSnapshot& Settings =
		GetlilToonRendererSettingsSnapshot_RenderThread();
	if (!Settings.RequestsRayTracedAmbientOcclusion() ||
		!ArelilToonRayTracedAmbientOcclusionMaterialsEnabledInternal() ||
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
		!ActivationData->bRequestedRayTracedAmbientOcclusion)
	{
		return;
	}

	TShaderMapRef<FlilToonRayTracedAmbientOcclusionRGS> RayGenerationShader(View.ShaderMap);
	OutRayGenShaders.Add(RayGenerationShader.GetRayTracingShader());
	ActivationData->bRayTracedAmbientOcclusionRGSPrepared = true;
}
#endif // RHI_RAYTRACING
}

void RegisterlilToonRayTracedAmbientOcclusionDelegates()
{
#if RHI_RAYTRACING
	if (!GlilToonPrepareRayTracedAmbientOcclusionHandle.IsValid())
	{
		GlilToonPrepareRayTracedAmbientOcclusionHandle =
			FGlobalIlluminationPluginDelegates::PrepareRayTracing().AddStatic(
				&PreparelilToonRayTracedAmbientOcclusion);
	}
#endif
}

void UnregisterlilToonRayTracedAmbientOcclusionDelegates()
{
#if RHI_RAYTRACING
	if (GlilToonPrepareRayTracedAmbientOcclusionHandle.IsValid())
	{
		FGlobalIlluminationPluginDelegates::PrepareRayTracing().Remove(
			GlilToonPrepareRayTracedAmbientOcclusionHandle);
		GlilToonPrepareRayTracedAmbientOcclusionHandle.Reset();
	}
#endif
}

bool ArelilToonRayTracedAmbientOcclusionMaterialsEnabled()
{
#if RHI_RAYTRACING
	return ArelilToonRayTracedAmbientOcclusionMaterialsEnabledInternal();
#else
	return false;
#endif
}

bool IslilToonRayTracedAmbientOcclusionSupported(const FViewInfo& View)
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
		!ActivationData->bRequestedRayTracedAmbientOcclusion ||
		!ActivationData->bRayTracedAmbientOcclusionRGSPrepared)
	{
		return false;
	}
	return GRHISupportsRayTracing &&
		GRHISupportsRayTracingShaders &&
		ArelilToonRayTracedAmbientOcclusionMaterialsEnabledInternal() &&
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

FRDGTextureRef AddlilToonRayTracedAmbientOcclusionPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonRayTracedAmbientOcclusionInputs& Inputs)
{
#if RHI_RAYTRACING
	const FIntRect ViewSizeRect(FIntPoint::ZeroValue, Inputs.ViewSize);
	FIntRect Rect = Inputs.Rect;
	Rect.Clip(ViewSizeRect);
	if (!IslilToonRayTracedAmbientOcclusionSupported(View) ||
		!Inputs.Depth ||
		Inputs.Depth->Desc.NumSamples != 1 ||
		Inputs.Depth->Desc.Extent != Inputs.ViewSize ||
		!Inputs.ViewUniformBuffer.IsValid() ||
		Rect.Area() <= 0 ||
		!(Inputs.Radius > 0.0f))
	{
		return nullptr;
	}

	FRDGTextureRef Visibility = GraphBuilder.CreateTexture(
		FRDGTextureDesc::Create2D(Inputs.ViewSize, PF_R8, FClearValueBinding::White, TexCreate_ShaderResource | TexCreate_UAV),
		TEXT("lilToon.AmbientOcclusionVisibility"));

	FlilToonRayTracedAmbientOcclusionRGS::FParameters* Parameters =
		GraphBuilder.AllocParameters<FlilToonRayTracedAmbientOcclusionRGS::FParameters>();
	Parameters->ViewUniformBuffer = Inputs.ViewUniformBuffer;
	Parameters->Scene = GetSceneUniformBufferRef(GraphBuilder, View);
#if UE_VERSION_OLDER_THAN(5, 9, 0)
	Parameters->NaniteRayTracing = Nanite::GetPublicGlobalRayTracingUniformBuffer();
#else
	// UE 5.9 creates the Nanite ray tracing uniform buffer per scene renderer.
	Parameters->NaniteRayTracing = Nanite::GetPublicRayTracingUniformBuffer(GraphBuilder);
#endif
	Parameters->TLAS = View.GetRayTracingSceneLayerViewChecked(ERayTracingSceneLayer::Base);
	Parameters->AODepthTexture = Inputs.Depth;
	Parameters->AOViewSize = Inputs.ViewSize;
	Parameters->AOTexelToViewRay = Inputs.TexelToViewRay;
	Parameters->AOSceneRayOffset = Inputs.SceneRayOffset;
	Parameters->AOPerspective = Inputs.bPerspective ? 1.0f : 0.0f;
	Parameters->OutVisibility = GraphBuilder.CreateUAV(Visibility);
	Parameters->AORectMin = Rect.Min;
	Parameters->AORadius = Inputs.Radius;
	Parameters->AORayCount = static_cast<uint32>(FMath::Clamp(Inputs.RayCount, 1, GlilToonRayTracedAmbientOcclusionMaxRayCount));

	TShaderMapRef<FlilToonRayTracedAmbientOcclusionRGS> RayGenerationShader(View.ShaderMap);
	GraphBuilder.AddPass(
		RDG_EVENT_NAME(
			"lilToonAmbientOcclusionRayTraced %dx%d (%u rays)",
			Rect.Width(),
			Rect.Height(),
			Parameters->AORayCount),
		Parameters,
		ERDGPassFlags::Compute,
		[&View, RayGenerationShader, Parameters, Size = Rect.Size()](FRHICommandList& RHICmdList)
		{
			FRHIBatchedShaderParameters& GlobalResources = RHICmdList.GetScratchShaderParameters();
			SetShaderParameters(GlobalResources, RayGenerationShader, *Parameters);

			const TOptional<FUniformBufferStaticBindings> StaticBindings =
				GetlilToonRayTracingStaticBindings(
					View,
					Parameters->ViewUniformBuffer.GetUniformBuffer(),
					Parameters->Scene->GetRHI(),
					Parameters->NaniteRayTracing->GetRHI());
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
				Size.X,
				Size.Y);
		});
	return Visibility;
#else
	return nullptr;
#endif // RHI_RAYTRACING
}
