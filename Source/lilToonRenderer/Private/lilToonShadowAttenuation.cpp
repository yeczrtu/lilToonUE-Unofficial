#include "lilToonShadowAttenuation.h"
#include "lilToonUserSceneTexture.h"
#include "lilToonGraphViewResources.h"
#include "lilToonEnvironmentBindings.h"
#include "lilToonEngineShadow.h"
#include "lilToonRenderPassBindings.h"
#include "lilToonRendererSettingsSnapshot.h"
#include "lilToonMeshPassProcessorInternal.h"
#include "MeshPassProcessor.inl"
#include "GlobalShader.h"
#include "PixelShaderUtils.h"
#include "ScenePrivate.h"
#include "SystemTextures.h"
#include "ProfilingDebugging/RealtimeGPUProfiler.h"
#include "ProfilingDebugging/CsvProfiler.h"

DECLARE_GPU_STAT_NAMED(lilAttenuation, TEXT("lilToon Attenuation"));
CSV_DEFINE_CATEGORY(lilToonAttenuation, true);

using namespace lilToon::Renderer::Private;
IMPLEMENT_GLOBAL_SHADER_PARAMETER_STRUCT(FlilToonAttenuationExportUniform, "lilAttenuationExport");
IMPLEMENT_GLOBAL_SHADER_PARAMETER_STRUCT(FlilToonAttenuationOutputUniform, "lilAttenuationOutput");

class FlilToonAttenuationBackgroundPS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonAttenuationBackgroundPS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonAttenuationBackgroundPS, FGlobalShader);
	class FSceneMSAA : SHADER_PERMUTATION_BOOL("LIL_ATTENUATION_SCENE_MSAA");
	using FPermutationDomain = TShaderPermutationDomain<FSceneMSAA>;
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT_REF(FlilToonAttenuationExportUniform, lilAttenuationExport)
		SHADER_PARAMETER_STRUCT_REF(FlilToonShadowMapUniform, lilShadowMap)
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FlilToonVirtualShadowMapSlot, lilVirtualShadowMap)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilAttenuationSceneDepth)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilSceneShadowRawTexture)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform) && IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}
	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		SetlilToonEngineVirtualShadowMapDefines(Parameters.Platform, OutEnvironment);
	}
};
IMPLEMENT_GLOBAL_SHADER(FlilToonAttenuationBackgroundPS,
	"/Plugin/lilToonUE/Private/lilToonShadowAttenuation.usf", "MainPS", SF_Pixel);

BEGIN_SHADER_PARAMETER_STRUCT(FlilToonAttenuationMeshParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FViewShaderParameters, View)
	SHADER_PARAMETER_STRUCT_INCLUDE(FInstanceCullingDrawParams, InstanceCullingDrawParams)
	SHADER_PARAMETER_STRUCT_REF(FlilToonAttenuationExportUniform, Export)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FlilToonAttenuationOutputUniform, Output)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FlilToonEnvironmentShaderParameters, Environment)
	SHADER_PARAMETER_STRUCT_REF(FlilToonShadowMapUniform, ShadowMap)
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FlilToonVirtualShadowMapSlot, lilVirtualShadowMap)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilAttenuationDepth)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilAttenuationSceneDepth)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilSceneShadowRawTexture)
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

void AddlilToonShadowAttenuationPasses(FRDGBuilder& GraphBuilder, const FViewInfo& View,
	FlilToonViewResources& Resources, const FlilToonViewRenderContext& Context)
{
	if (!ShouldExportlilToonShadowAttenuation(View)) return;
	RDG_EVENT_SCOPE_STAT(GraphBuilder, lilAttenuation, "lilToon Shadow Attenuation Export");
	CSV_SCOPED_TIMING_STAT(lilToonAttenuation, Prepare);
	const auto& Settings = GetlilToonRendererSettingsSnapshot_RenderThread();
	const FIntPoint Size = View.UnconstrainedViewRect.Size();
	const FIntRect Rect(FIntPoint::ZeroValue, Size);
	FRDGTextureRef Output = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Size, PF_G8,
		FClearValueBinding::White, TexCreate_RenderTargetable | TexCreate_ShaderResource | TexCreate_UAV), TEXT("UST.lilToonMainLightAttenuation"));
	GraphBuilder.Blackboard.GetOrCreate<FlilToonGraphViewResources>().ShadowAttenuationOutputs.Add(&View, Output);
	AddClearRenderTargetPass(GraphBuilder, Output, FLinearColor::White);

	FlilToonViewResources OutputResources;
	OutputResources.lilTextureExtent = Size;
	OutputResources.lilViewRect = Rect;
	OutputResources.lilColor = Output;
	OutputResources.lilColorMSAA = FRDGTextureMSAA(Output);
	// The normal backend may be disabled by Receive Shadows; export still requests the directional atlas.
	AddlilToonShadowMapPasses(GraphBuilder, View, Resources, Context);
	AddlilToonResetRasterStatePass(GraphBuilder, OutputResources);
	// The engine's virtual shadow map has no atlas here; the export looks it up like the materials do.
	if (!Resources.SceneDepth || !Resources.ShadowMap || (!Resources.ShadowMap->DirectionalAtlas && !Resources.ShadowMap->bEngineVirtual) ||
		!View.CachedViewUniformShaderParameters || Settings.SceneShadowStrength <= 0.0f) return;


	const FIntRect LilRect = Resources.lilViewRect;
	// Match coverage, not just interpolated depth, to the representative MSAA sample.
	// RHI's standard sample table uses a two-unit pixel; convert to pixel coordinates.
	const int32 Samples = Resources.lilDepthMSAA.Target ? Resources.lilDepthMSAA.Target->Desc.NumSamples : 1;
	const FVector2f SampleOffset = GetMSAASampleOffsets(Samples, 0) * 0.5f;
	const FViewShaderParameters OutputView = MakelilToonPassViewShaderParameters(View, OutputResources);
	FViewMatrices LilMatrices = View.ViewMatrices;
	// Same projection as the lilToon depth this export reads back.
	if (ShouldRemovelilToonProjectionJitter(View, Resources.bTemporalIntegration)) LilMatrices.HackRemoveTemporalAAProjectionJitter();
	FlilToonAttenuationExportUniform Uniform;
	Uniform.LilClipToTranslatedWorld = FMatrix44f(LilMatrices.GetClipToTranslatedWorld());
	Uniform.SceneClipToTranslatedWorld = FMatrix44f(View.ViewMatrices.GetClipToTranslatedWorld());
	Uniform.TranslatedWorldToSceneClip = FMatrix44f(View.ViewMatrices.GetTranslatedWorldToClip());
	Uniform.LilRect = FVector4f(LilRect.Min.X, LilRect.Min.Y, LilRect.Width(), LilRect.Height());
	const FIntRect SceneRect = Resources.SceneViewRect.Area() > 0 ? Resources.SceneViewRect : View.ViewRect;
	Uniform.SceneRect = FVector4f(SceneRect.Min.X, SceneRect.Min.Y, SceneRect.Width(), SceneRect.Height());
	Uniform.OutputInvSize = FVector2f(1.0f / Size.X, 1.0f / Size.Y);
	Uniform.RasterSampleOffset = SampleOffset;
	Uniform.Strength = Settings.SceneShadowStrength;
	const auto ExportUB = TUniformBufferRef<FlilToonAttenuationExportUniform>::CreateUniformBufferImmediate(Uniform, UniformBuffer_SingleFrame);
	// The export binds the directional atlas only. Tiles kept in the local atlas are out of its
	// reach, so the engine's cascades then carry the characters' shadows too.
	FlilToonShadowMapResources ExportMaps = *Resources.ShadowMap;
	if (ExportMaps.bCharactersInLocalAtlas) { ExportMaps.Parameters.CharacterControls.X = 0; ExportMaps.Parameters.CharacterFar.W = 0; }
	const auto ShadowUB = CreatelilToonShadowMapUniform(GraphBuilder, &ExportMaps);
	FRDGTextureRef Atlas = Resources.ShadowMap->DirectionalAtlas ? Resources.ShadowMap->DirectionalAtlas : GSystemTextures.GetBlackDummy(GraphBuilder);
	const TRDGUniformBufferBinding<FlilToonVirtualShadowMapSlot> VirtualShadowMap = GetlilToonVirtualShadowMapBinding(View);

	if (Settings.ShadowAttenuationExportMode == ElilToonShadowAttenuationExportMode::FullScreen)
	{
		auto* P = GraphBuilder.AllocParameters<FlilToonAttenuationBackgroundPS::FParameters>();
		P->View = OutputView.View;
		P->lilAttenuationExport = ExportUB;
		P->lilShadowMap = ShadowUB;
		P->lilVirtualShadowMap = VirtualShadowMap;
		P->lilAttenuationSceneDepth = Resources.SceneDepth;
		P->lilSceneShadowRawTexture = Atlas;
		P->RenderTargets[0] = FRenderTargetBinding(Output, ERenderTargetLoadAction::ELoad);
		FlilToonAttenuationBackgroundPS::FPermutationDomain Permutation;
		Permutation.Set<FlilToonAttenuationBackgroundPS::FSceneMSAA>(Resources.SceneDepth->Desc.NumSamples > 1);
		TShaderMapRef<FlilToonAttenuationBackgroundPS> Shader(View.ShaderMap, Permutation);
		FPixelShaderUtils::AddFullscreenPass(GraphBuilder, View.ShaderMap,
			RDG_EVENT_NAME("lilToon Attenuation Background"), Shader, P, Rect);
	}
	if (!Resources.lilDepthMSAA.Target || !Context.HasAnyPass() || LilRect.Area() <= 0) return;
	const FIntPoint RasterSize = LilRect.Size();
	FlilToonViewResources RasterResources = OutputResources;
	RasterResources.bTemporalIntegration = Resources.bTemporalIntegration;
	RasterResources.lilTextureExtent = RasterSize;
	RasterResources.lilViewRect = FIntRect(FIntPoint::ZeroValue, RasterSize);
	auto* P = GraphBuilder.AllocParameters<FlilToonAttenuationMeshParameters>();
	P->View = MakelilToonPassViewShaderParameters(View, RasterResources);
	P->InstanceCullingDrawParams.Scene = View.GetSceneUniforms().GetBuffer(GraphBuilder);
	P->InstanceCullingDrawParams.InstanceCulling = FInstanceCullingContext::CreateDummyInstanceCullingUniformBuffer(GraphBuilder);
	P->Export = ExportUB;
	auto* OutputParameters = GraphBuilder.AllocParameters<FlilToonAttenuationOutputUniform>();
	OutputParameters->Size = FUintVector2(Size.X, Size.Y);
	OutputParameters->Texture = GraphBuilder.CreateUAV(Output);
	const auto OutputUniform = GraphBuilder.CreateUniformBuffer(OutputParameters);
	P->Output = OutputUniform;
	FRHIUniformBuffer* OutputUniformRHI = GraphBuilder.ConvertToExternalUniformBuffer(OutputUniform);
	// Shared material shaders can retain the environment binding in export mode.
	// Export evaluates only coverage and shadows, so no GI atlas is needed here.
	const auto EnvironmentUniform = CreatelilToonEnvironmentUniformBuffer(GraphBuilder, View, nullptr, false);
	P->Environment = EnvironmentUniform;
	const FUniformBufferRHIRef EnvironmentUniformRHI = GraphBuilder.ConvertToExternalUniformBuffer(EnvironmentUniform);
	P->ShadowMap = ShadowUB;
	P->lilVirtualShadowMap = VirtualShadowMap;
	P->lilAttenuationDepth = Resources.lilDepthMSAA.Target;
	P->lilAttenuationSceneDepth = Resources.SceneDepth;
	P->lilSceneShadowRawTexture = Atlas;
	// UAV-only rasterization: the viewport follows lilToon's depth, not the output size.
	// Mesh commands are built in an RDG setup task. Match the existing renderer's
	// input promotion so RHI handles are available then, with no texture copy.
	GraphBuilder.ConvertToExternalTexture(P->lilAttenuationDepth);
	GraphBuilder.ConvertToExternalTexture(P->lilAttenuationSceneDepth);
	GraphBuilder.ConvertToExternalTexture(P->lilSceneShadowRawTexture);
	const bool bMSAA = Resources.lilDepthMSAA.Target->Desc.NumSamples > 1;
	// Keep the original vertex projection. A fractional viewport translation aligns
	// fixed-point raster coverage without introducing projection-matrix roundoff.
	struct FAttenuationDrawCommands
	{
		FDynamicMeshDrawCommandStorage Storage;
		FMeshCommandOneFrameArray Visible;
		FGraphicsMinimalPipelineStateSet PipelineStates;
		bool NeedsShaderInitialisation = false;
	};
	auto& Commands = *GraphBuilder.AllocObject<FAttenuationDrawCommands>();
	GraphBuilder.AddSetupTask([&View, &Context, &Commands, P, bMSAA, OutputUniformRHI, EnvironmentUniformRHI]()
		{
			FDynamicPassMeshDrawListContext DrawContext(Commands.Storage, Commands.Visible,
				Commands.PipelineStates, Commands.NeedsShaderInitialisation);
			auto* DrawList = &DrawContext;
			CSV_SCOPED_TIMING_STAT(lilToonAttenuation, MeshCommands);
			FlilToonViewLightParameters Lights = Context.LightParameters;
			Lights.EnvironmentUniformBuffer = EnvironmentUniformRHI;
			Lights.AttenuationExportUniform = P->Export.GetUniformBufferRef();
			Lights.AttenuationOutputUniform = OutputUniformRHI;
			Lights.AttenuationExportDepth = P->lilAttenuationDepth->GetRHIUnchecked();
			Lights.AttenuationExportSceneDepth = P->lilAttenuationSceneDepth->GetRHIUnchecked();
			Lights.bAttenuationExportMSAA = bMSAA;
			Lights.bAttenuationExportSceneMSAA = P->lilAttenuationSceneDepth->Desc.NumSamples > 1;
			Lights.ShadowMapUniformBuffer = P->ShadowMap.GetUniformBufferRef();
			Lights.SceneShadowRawTextureRHI = P->lilSceneShadowRawTexture->GetRHIUnchecked();
			Lights.SceneShadowFilteredTextureRHI = Lights.SceneShadowRawTextureRHI;
			Lights.RasterSampleCount = 1;
			Lights.bWriteDebugOutputs = false;
			Lights.bUseInlineRayTracingSceneShadow = false;
		Lights.bTraceLocalShadows = false;
			FMeshPassProcessorRenderState State;
			State.SetBlendState(TStaticBlendState<CW_RED>::GetRHI());
			State.SetDepthStencilState(TStaticDepthStencilState<false, CF_Always>::GetRHI());
			const ElilToonViewPassBucket Buckets[] = {ElilToonViewPassBucket::Opaque,
				ElilToonViewPassBucket::TransparentPre, ElilToonViewPassBucket::Transparent, ElilToonViewPassBucket::Overlay};
			FlilToonFakeShadowMeshProcessor FakeShadow(View.Family->Scene->GetRenderScene(), View.GetFeatureLevel(), &View, State, Lights, DrawList);
			FlilToonOutlineMeshProcessor Outline(View.Family->Scene->GetRenderScene(), View.GetFeatureLevel(), &View, State, Lights, DrawList);
			FlilToonFurMeshProcessor Fur(View.Family->Scene->GetRenderScene(), View.GetFeatureLevel(), &View, State, Lights, false, DrawList);
			FlilToonFurMeshProcessor FurPre(View.Family->Scene->GetRenderScene(), View.GetFeatureLevel(), &View, State, Lights, true, DrawList);
			for (const auto& Mesh : Context.ResolvedMeshes)
			{
				if (Mesh.BucketMask & (GetlilToonViewPassBucketBit(ElilToonViewPassBucket::FakeShadow) | GetlilToonViewPassBucketBit(ElilToonViewPassBucket::LateFakeShadow))) FakeShadow.AddResolvedMeshBatch(Mesh.Mesh, ~0ull);
				if (Mesh.BucketMask & GetlilToonViewPassBucketBit(ElilToonViewPassBucket::Outline)) Outline.AddResolvedMeshBatch(Mesh.Mesh, ~0ull);
				if (Mesh.BucketMask & GetlilToonViewPassBucketBit(ElilToonViewPassBucket::Fur)) Fur.AddResolvedMeshBatch(Mesh.Mesh, ~0ull);
				if (Mesh.BucketMask & GetlilToonViewPassBucketBit(ElilToonViewPassBucket::FurPre)) FurPre.AddResolvedMeshBatch(Mesh.Mesh, ~0ull);
			}
			for (const auto Bucket : Buckets)
			{
				FlilToonBaseMeshProcessor Processor(View.Family->Scene->GetRenderScene(), View.GetFeatureLevel(), &View,
					State, Lights, Bucket == ElilToonViewPassBucket::Transparent,
					Bucket == ElilToonViewPassBucket::TransparentPre, Bucket == ElilToonViewPassBucket::Overlay, true, DrawList);
				for (const auto& Mesh : Context.ResolvedMeshes)
					if (Mesh.BucketMask & GetlilToonViewPassBucketBit(Bucket)) Processor.AddResolvedMeshBatch(Mesh.Mesh, ~0ull);
			}
		});
	GraphBuilder.AddPass(RDG_EVENT_NAME("lilToon Attenuation Surfaces"), P, ERDGPassFlags::Raster,
		[&View, &Commands, RasterSize, SampleOffset](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			RHICmdList.SetViewport(-SampleOffset.X, -SampleOffset.Y, 0.0f,
				RasterSize.X - SampleOffset.X, RasterSize.Y - SampleOffset.Y, 1.0f);
			RHICmdList.SetScissorRect(true, 0, 0, RasterSize.X, RasterSize.Y);
			DrawDynamicMeshPassPrivate(View, RHICmdList, Commands.Visible, Commands.Storage,
				Commands.PipelineStates, Commands.NeedsShaderInitialisation, 1);
		});
	AddlilToonResetRasterStatePass(GraphBuilder, OutputResources);
}
