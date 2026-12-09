#include "lilToonRenderPassBindings.h"
#include "lilToonEngineShadow.h"
#include "lilToonEnvironmentBindings.h"
#include "lilToonPlatformSupport.h"
#include "lilToonRenderPasses.h"
#include "lilToonRenderPassesInternal.h"
#include "MeshPassProcessor.inl"
#include "GlobalShader.h"
#include "GlobalRenderResources.h"
#include "InstanceCulling/InstanceCullingContext.h"
#include "LightSceneInfo.h"
#include "LightSceneProxy.h"
#include "RHI.h"
#include "RenderGraphBuilder.h"
#include "RenderResource.h"
#include "RenderUtils.h"
#include "RayTracingDefinitions.h"
#include "PixelShaderUtils.h"
#include "SceneManagement.h"
#include "SceneProxies/SkyLightSceneProxy.h"
#include "SceneCore.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "SceneRendering.h"
#include "ScenePrivate.h"
#include "SceneUtils.h"
#include "ShaderParameterStruct.h"
#include "SystemTextures.h"
#include "lilToonMeshPassProcessorInternal.h"
#include "lilToonRenderResources.h"
#include "lilToonRayTracedShadowPass.h"
#include "lilToonRendererSettingsSnapshot.h"


using namespace lilToon::Renderer::Private;

namespace lilToon::Renderer::Private
{
BEGIN_SHADER_PARAMETER_STRUCT(FlilToonRasterStatePassParameters, )
	RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

class FlilToonQueueDepthCopyPS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonQueueDepthCopyPS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonQueueDepthCopyPS, FGlobalShader);

	class FMSAASampleCount : SHADER_PERMUTATION_SPARSE_INT("LILTOON_QUEUE_DEPTH_COPY_MSAA_SAMPLE_COUNT", 1, 2, 4, 8);
	using FPermutationDomain = TShaderPermutationDomain<FMSAASampleCount>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(FScreenTransform, SvPositionToSourceTextureUV)
		SHADER_PARAMETER(FVector2f, SourceDepthTextureExtent)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, DepthTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DMS, DepthTextureMS)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return lilToon::Platform::SupportsDedicatedRendering(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(
		const FGlobalShaderPermutationParameters& Parameters,
		FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("LILTOON_QUEUE_DEPTH_COPY"), 1);
	}
};

IMPLEMENT_GLOBAL_SHADER(
	FlilToonQueueDepthCopyPS,
	"/Plugin/lilToonUE/Private/lilToonDepthCopy.usf",
	"QueueDepthCopyPS",
	SF_Pixel);

FRenderTargetBinding Make_lilToonRenderTargetBinding(const FRDGTextureMSAA& Texture, ERenderTargetLoadAction LoadAction)
{
	check(Texture.IsValid());
	return Texture.IsSeparate()
		? FRenderTargetBinding(Texture.Target, Texture.Resolve, LoadAction)
		: FRenderTargetBinding(Texture.Target, LoadAction);
}

FDepthStencilBinding Make_lilToonDepthStencilBinding(
	const FRDGTextureMSAA& Texture,
	ERenderTargetLoadAction LoadAction,
	FExclusiveDepthStencil Access)
{
	check(Texture.IsValid());
	return Texture.IsSeparate()
		? FDepthStencilBinding(Texture.Target, Texture.Resolve, LoadAction, Access)
		: FDepthStencilBinding(Texture.Target, LoadAction, Access);
}

FIntRect Get_lilToonPassViewRect(const FViewInfo& View, const FlilToonViewResources& ViewResources)
{
	if (ViewResources.lilViewRect.Area() > 0)
	{
		return ViewResources.lilViewRect;
	}

	return View.ViewRect;
}

void AddlilToonDepthPlaneCopyPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources,
	FRDGTextureRef SourceDepth,
	FRDGTextureRef DestinationDepth,
	const TCHAR* PassName)
{
	if (!SourceDepth || !DestinationDepth)
	{
		return;
	}

	checkf(
		SourceDepth != DestinationDepth,
		TEXT("Queue-local FakeShadow depth copies require distinct source and destination textures."));
	checkf(
		SourceDepth->Desc.Extent == DestinationDepth->Desc.Extent,
		TEXT("Queue-local FakeShadow depth copies require matching extents."));
	checkf(
		SourceDepth->Desc.Format == DestinationDepth->Desc.Format,
		TEXT("Queue-local FakeShadow depth copies require matching formats."));
	checkf(
		SourceDepth->Desc.NumSamples == DestinationDepth->Desc.NumSamples,
		TEXT("Queue-local FakeShadow depth copies require matching MSAA sample counts."));
	const int32 SampleCount = SourceDepth->Desc.NumSamples;
	checkf(
		SampleCount == 1 || SampleCount == 2 || SampleCount == 4 || SampleCount == 8,
		TEXT("Queue-local FakeShadow depth copies support only 1x, 2x, 4x, or 8x MSAA."));
	checkf(
		EnumHasAnyFlags(SourceDepth->Desc.Flags, TexCreate_ShaderResource),
		TEXT("Queue-local FakeShadow receiver/backup depth must be shader-readable."));
	checkf(
		EnumHasAnyFlags(DestinationDepth->Desc.Flags, TexCreate_DepthStencilTargetable),
		TEXT("Queue-local FakeShadow depth-copy destination must be depth-stencil targetable."));

	FlilToonQueueDepthCopyPS::FParameters* PassParameters =
		GraphBuilder.AllocParameters<FlilToonQueueDepthCopyPS::FParameters>();
	// Each view owns only its active lilViewRect inside the shared texture extent.
	// The three swap copies use the same rect, so no inactive view pixels participate.
	const FIntRect CopyRect = Get_lilToonPassViewRect(View, ViewResources);
	checkf(
		CopyRect.Min.X >= 0 && CopyRect.Min.Y >= 0 &&
		CopyRect.Max.X <= SourceDepth->Desc.Extent.X &&
		CopyRect.Max.Y <= SourceDepth->Desc.Extent.Y &&
		CopyRect.Area() > 0,
		TEXT("Queue-local FakeShadow depth-copy rect must stay within the shared texture extent."));
	const FScreenPassTextureViewport SourceViewport(SourceDepth, CopyRect);
	const FScreenPassTextureViewport DestinationViewport(DestinationDepth, CopyRect);
	PassParameters->SvPositionToSourceTextureUV =
		FScreenTransform::ChangeTextureBasisFromTo(
			DestinationViewport,
			FScreenTransform::ETextureBasis::TexelPosition,
			FScreenTransform::ETextureBasis::ViewportUV) *
		FScreenTransform::ChangeTextureBasisFromTo(
			SourceViewport,
			FScreenTransform::ETextureBasis::ViewportUV,
			FScreenTransform::ETextureBasis::TextureUV);
	PassParameters->SourceDepthTextureExtent = FVector2f(
		static_cast<float>(SourceDepth->Desc.Extent.X),
		static_cast<float>(SourceDepth->Desc.Extent.Y));
	if (SourceDepth->Desc.NumSamples > 1)
	{
		PassParameters->DepthTextureMS = SourceDepth;
	}
	else
	{
		PassParameters->DepthTexture = SourceDepth;
	}
	PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(
		DestinationDepth,
		ERenderTargetLoadAction::ENoAction,
		ERenderTargetLoadAction::ENoAction,
		FExclusiveDepthStencil::DepthWrite_StencilNop);

	FlilToonQueueDepthCopyPS::FPermutationDomain PermutationVector;
	PermutationVector.Set<FlilToonQueueDepthCopyPS::FMSAASampleCount>(SampleCount);
	TShaderMapRef<FlilToonQueueDepthCopyPS> PixelShader(View.ShaderMap, PermutationVector);
	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder,
		View.ShaderMap,
		RDG_EVENT_NAME("%s", PassName),
		PixelShader,
		PassParameters,
		CopyRect,
		nullptr,
		nullptr,
		TStaticDepthStencilState<true, CF_Always>::GetRHI(),
		0);
	AddResummarizeHTilePass(GraphBuilder, DestinationDepth);
}

FIntPoint Get_lilToonPassBufferSize(const FViewInfo& View, const FlilToonViewResources& ViewResources)
{
	if (ViewResources.lilTextureExtent.X > 0 && ViewResources.lilTextureExtent.Y > 0)
	{
		return ViewResources.lilTextureExtent;
	}

	const FIntRect ViewRect = Get_lilToonPassViewRect(View, ViewResources);
	return FIntPoint(FMath::Max(ViewRect.Max.X, 1), FMath::Max(ViewRect.Max.Y, 1));
}

int32 Get_lilToonPassMSAASampleCount(const FlilToonViewResources& ViewResources)
{
	return ViewResources.lilColorMSAA.IsValid() && ViewResources.lilColorMSAA.Target
		? FMath::Max<int32>(ViewResources.lilColorMSAA.Target->Desc.NumSamples, 1)
		: 1;
}

FVector4f Make_lilToonTextureUVFromViewportUV(const FIntRect& TextureViewRect, const FIntPoint& TextureExtent)
{
	const float InvExtentX = TextureExtent.X > 0 ? 1.0f / static_cast<float>(TextureExtent.X) : 1.0f;
	const float InvExtentY = TextureExtent.Y > 0 ? 1.0f / static_cast<float>(TextureExtent.Y) : 1.0f;
	return FVector4f(
		static_cast<float>(TextureViewRect.Width()) * InvExtentX,
		static_cast<float>(TextureViewRect.Height()) * InvExtentY,
		static_cast<float>(TextureViewRect.Min.X) * InvExtentX,
		static_cast<float>(TextureViewRect.Min.Y) * InvExtentY);
}

FVector4f Make_lilToonTextureUVFromSvPosition(
	const FIntRect& TextureViewRect,
	const FIntPoint& TextureExtent,
	const FIntRect& SvPositionViewRect)
{
	const float SourceWidth = static_cast<float>(FMath::Max(TextureViewRect.Width(), 1));
	const float SourceHeight = static_cast<float>(FMath::Max(TextureViewRect.Height(), 1));
	const float SvWidth = static_cast<float>(FMath::Max(SvPositionViewRect.Width(), 1));
	const float SvHeight = static_cast<float>(FMath::Max(SvPositionViewRect.Height(), 1));
	const float InvExtentX = TextureExtent.X > 0 ? 1.0f / static_cast<float>(TextureExtent.X) : 1.0f;
	const float InvExtentY = TextureExtent.Y > 0 ? 1.0f / static_cast<float>(TextureExtent.Y) : 1.0f;
	const float ScaleX = SourceWidth / SvWidth;
	const float ScaleY = SourceHeight / SvHeight;

	return FVector4f(
		ScaleX * InvExtentX,
		ScaleY * InvExtentY,
		(static_cast<float>(TextureViewRect.Min.X) - static_cast<float>(SvPositionViewRect.Min.X) * ScaleX) * InvExtentX,
		(static_cast<float>(TextureViewRect.Min.Y) - static_cast<float>(SvPositionViewRect.Min.Y) * ScaleY) * InvExtentY);
}

void AddlilToonResetRasterStatePass(FRDGBuilder& GraphBuilder, const FlilToonViewResources& ViewResources)
{
	if (!ViewResources.lilColor)
	{
		return;
	}

	FlilToonRasterStatePassParameters* PassParameters = GraphBuilder.AllocParameters<FlilToonRasterStatePassParameters>();
	PassParameters->RenderTargets[0] = Make_lilToonRenderTargetBinding(ViewResources.lilColorMSAA, ERenderTargetLoadAction::ELoad);

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("lilToon.ResetRasterState"),
		PassParameters,
		ERDGPassFlags::Raster | ERDGPassFlags::NeverCull,
		[](FRDGAsyncTask, FRHICommandList& RHICmdList)
		{
			RHICmdList.SetScissorRect(false, 0, 0, 0, 0);
		});
}

uint32 GetlilToonDebugViewValue()
{
	return GetlilToonRendererSettingsSnapshot_RenderThread().GetDebugViewValue();
}

void BindlilToonBasePassColorTargets(
	FlilToonMeshPassParameters& PassParameters,
	const FlilToonViewResources& ViewResources)
{
	PassParameters.RenderTargets[0] = Make_lilToonRenderTargetBinding(
		ViewResources.lilColorMSAA,
		ERenderTargetLoadAction::ELoad);

	if (!ViewResources.lilNormal)
	{
		// Normal rendering uses the compact BasePS permutation. The mask target is
		// bound only for debug modes that explicitly request silhouette coverage.
		if (ViewResources.lilStencilMask)
		{
			PassParameters.RenderTargets[1] = Make_lilToonRenderTargetBinding(
				ViewResources.lilStencilMaskMSAA,
				ERenderTargetLoadAction::ELoad);
		}
		return;
	}

	// The expanded eight-MRT layout exists only for an explicitly selected
	// debug view on SM6.  All resources are created as one atomic layout.
	PassParameters.RenderTargets[1] = Make_lilToonRenderTargetBinding(ViewResources.lilNormalMSAA, ERenderTargetLoadAction::ELoad);
	PassParameters.RenderTargets[2] = Make_lilToonRenderTargetBinding(ViewResources.lilStencilMaskMSAA, ERenderTargetLoadAction::ELoad);
	PassParameters.RenderTargets[3] = Make_lilToonRenderTargetBinding(ViewResources.lilLightingDebugMSAA, ERenderTargetLoadAction::ELoad);
	PassParameters.RenderTargets[4] = Make_lilToonRenderTargetBinding(ViewResources.lilFeatureDebug0MSAA, ERenderTargetLoadAction::ELoad);
	PassParameters.RenderTargets[5] = Make_lilToonRenderTargetBinding(ViewResources.lilFeatureDebug1MSAA, ERenderTargetLoadAction::ELoad);
	PassParameters.RenderTargets[6] = Make_lilToonRenderTargetBinding(ViewResources.lilBaseColorDebugMSAA, ERenderTargetLoadAction::ELoad);
	PassParameters.RenderTargets[7] = Make_lilToonRenderTargetBinding(ViewResources.lilFeatureDebug2MSAA, ERenderTargetLoadAction::ELoad);
}

bool ShouldRemovelilToonProjectionJitter(const FViewInfo& View, bool bTemporalIntegration)
{
	// UE adds projection jitter itself only for TAA/TSR, judged on the temporal
	// source view (custom render passes and scene captures share its jitter).
	// Jitter on any other view comes from its owner, e.g. Movie Render Queue
	// spatial samples with None/FXAA, and moves the whole scene camera: lilToon
	// must follow it or its coverage never changes between samples.
	const FViewInfo& TemporalView = View.TemporalSourceView ? *View.TemporalSourceView : View;
	return !bTemporalIntegration && IsTemporalAccumulationBasedMethod(TemporalView.AntiAliasingMethod);
}

namespace
{
/** Size, view rect and sample count of the lilToon targets a view's passes draw into. */
struct FlilToonPassTargetLayout
{
	FIntPoint BufferSize;
	FIntRect ViewRect;
	int32 SampleCount = 1;
};

/**
 * The view uniform data of one eye for the lilToon targets. A temporal-integrated pass
 * keeps UE's jittered matrices and the real previous frame. Every other pass draws
 * without UE's TAA/TSR jitter and with no motion history: its previous frame is the
 * current one.
 */
FViewUniformShaderParameters BuildlilToonPassViewUniformData(
	const FViewInfo& EyeView,
	const FlilToonViewResources& ViewResources,
	const FlilToonPassTargetLayout& Layout)
{
	FViewMatrices Matrices = EyeView.ViewMatrices;
	FViewMatrices PreviousMatrices = EyeView.PrevViewInfo.ViewMatrices;
	if (!ViewResources.bTemporalIntegration)
	{
		if (ShouldRemovelilToonProjectionJitter(EyeView, false))
		{
			Matrices.HackRemoveTemporalAAProjectionJitter();
		}
		PreviousMatrices = Matrices;
	}

	FViewUniformShaderParameters Data = *EyeView.CachedViewUniformShaderParameters;
	FBox TranslucencyVolumeBounds[TVC_MAX];
	EyeView.SetupUniformBufferParameters(Matrices, PreviousMatrices, TranslucencyVolumeBounds, TVC_MAX, Data);
	EyeView.SetupCommonViewUniformBufferParameters(
		Data,
		Layout.BufferSize,
		Layout.SampleCount,
		Layout.ViewRect,
		Matrices,
		PreviousMatrices);
	return Data;
}
}

FViewShaderParameters MakelilToonPassViewShaderParameters(
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources)
{
	FViewShaderParameters Result;
	if (!View.CachedViewUniformShaderParameters)
	{
		// Nothing to rebuild from: use the view's own buffers.
		Result.View = View.ViewUniformBuffer;
		Result.InstancedView = View.GetInstancedViewUniformBuffer();
		return Result;
	}

	// Both eyes draw into the targets laid out for this view.
	FlilToonPassTargetLayout Layout;
	Layout.BufferSize = Get_lilToonPassBufferSize(View, ViewResources);
	Layout.ViewRect = Get_lilToonPassViewRect(View, ViewResources);
	Layout.SampleCount = Get_lilToonPassMSAASampleCount(ViewResources);

	const FViewUniformShaderParameters ViewData =
		BuildlilToonPassViewUniformData(View, ViewResources, Layout);
	Result.View = TUniformBufferRef<FViewUniformShaderParameters>::CreateUniformBufferImmediate(
		ViewData,
		UniformBuffer_SingleFrame);

	if (View.bShouldBindInstancedViewUB)
	{
		// Instanced stereo reads both eyes from one buffer: entry 0 is this view, and
		// entry 1 its instanced partner when it has one.
		FInstancedViewUniformShaderParameters EyeData;
		InstancedViewParametersUtils::CopyIntoInstancedViewParameters(EyeData, ViewData, 0);
		if (const FViewInfo* PartnerView = View.GetInstancedView())
		{
			InstancedViewParametersUtils::CopyIntoInstancedViewParameters(
				EyeData,
				BuildlilToonPassViewUniformData(*PartnerView, ViewResources, Layout),
				1);
		}
		Result.InstancedView = TUniformBufferRef<FInstancedViewUniformShaderParameters>::CreateUniformBufferImmediate(
			EyeData,
			UniformBuffer_SingleFrame);
	}
	return Result;
}

void SetuplilToonMeshPassParameters(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources,
	FlilToonMeshPassParameters& PassParameters,
	const FlilToonSceneShadowBackendDecision& BackendDecision,
	bool bSampleSceneShadowDepth,
	bool bPrepareEnvironment,
	bool bNeedFilmLUT)
{
	PassParameters.View = MakelilToonPassViewShaderParameters(View, ViewResources);
	PassParameters.ShadowMap = CreatelilToonShadowMapUniform(GraphBuilder, ViewResources.ShadowMap);
	// Material shaders that compile the engine's virtual shadow map lookup in need its buffer in
	// every pass, whichever backend the view runs.
	PassParameters.lilVirtualShadowMap = GetlilToonVirtualShadowMapBinding(View);
	PassParameters.lilToonEnvironment = GetShaderBinding(CreatelilToonEnvironmentUniformBuffer(
		GraphBuilder, View, ViewResources.ReferenceShadowAtlas, bPrepareEnvironment, bNeedFilmLUT));
	PassParameters.InstanceCullingDrawParams.Scene = View.GetSceneUniforms().GetBuffer(GraphBuilder);
	PassParameters.InstanceCullingDrawParams.InstanceCulling =
		FInstanceCullingContext::CreateDummyInstanceCullingUniformBuffer(GraphBuilder);

	float GemSkyLightEnabled = 0.0f;
	float GemSkyLightMaxMip = 1.0f;
	float GemSkyLightSource = 2.0f;
	FVector3f GemSkyLightColor = FVector3f::ZeroVector;

	const FScene* Scene = View.Family && View.Family->Scene ? View.Family->Scene->GetRenderScene() : nullptr;
	const bool bApplySkyLight = View.Family && View.Family->EngineShowFlags.SkyLighting;
	if (Scene && Scene->SkyLight && Scene->SkyLight->ProcessedTexture && bApplySkyLight)
	{
		const FSkyLightSceneProxy& SkyLight = *Scene->SkyLight;
		FTextureRHIRef SkyLightTextureResource = SkyLight.ProcessedTexture->TextureRHI;

		if (SkyLightTextureResource)
		{
			GemSkyLightMaxMip = FMath::Max(
				FMath::Log2(static_cast<float>(FMath::Max(SkyLight.ProcessedTexture->GetSizeX(), 1u))),
				1.0f);
			GemSkyLightEnabled = 1.0f;
			GemSkyLightSource = 1.0f;
			const FLinearColor ViewSkyLightColor = View.CachedViewUniformShaderParameters
				? View.CachedViewUniformShaderParameters->SkyLightColor
				: FLinearColor::Black;
			GemSkyLightColor = FVector3f(
				FMath::Max(ViewSkyLightColor.R, 0.0f),
				FMath::Max(ViewSkyLightColor.G, 0.0f),
				FMath::Max(ViewSkyLightColor.B, 0.0f));
		}
	}

	PassParameters.lilGemSkyLightParameters = FVector4f(GemSkyLightMaxMip, GemSkyLightEnabled, GemSkyLightSource, 0.0f);
	PassParameters.lilGemSkyLightColor = FVector4f(GemSkyLightColor.X, GemSkyLightColor.Y, GemSkyLightColor.Z, 1.0f);
	PassParameters.lilSceneColorTexture = ViewResources.SceneColor ? ViewResources.SceneColor : GSystemTextures.GetBlackDummy(GraphBuilder);
	PassParameters.lilSceneColorSampler = TStaticSamplerState<SF_Trilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	const FRDGTextureRef SceneShadowDepthTexture =
		bSampleSceneShadowDepth && ViewResources.lilSceneShadowDepth
			? ViewResources.lilSceneShadowDepth
			: ViewResources.SceneDepth;
	PassParameters.lilSceneDepthTexture = SceneShadowDepthTexture ? SceneShadowDepthTexture : GSystemTextures.GetWhiteDummy(GraphBuilder);
	PassParameters.lilSceneDepthSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	PassParameters.lilReferenceShadowAtlas = ViewResources.ReferenceShadowAtlas ? ViewResources.ReferenceShadowAtlas : GSystemTextures.GetWhiteDummy(GraphBuilder);
	PassParameters.lilSceneShadowRawTexture = ViewResources.lilSceneShadowRaw
		? ViewResources.lilSceneShadowRaw
		: GSystemTextures.GetWhiteDummy(GraphBuilder);
	PassParameters.lilSceneShadowFilteredTexture = ViewResources.lilSceneShadowFiltered
		? ViewResources.lilSceneShadowFiltered
		: GSystemTextures.GetWhiteDummy(GraphBuilder);
	if (ViewResources.ShadowMap && BackendDecision.ActiveBackend == ElilToonSceneShadowMode::ShadowMap)
	{
		if (ViewResources.ShadowMap->DirectionalAtlas) PassParameters.lilSceneShadowRawTexture = ViewResources.ShadowMap->DirectionalAtlas;
		if (ViewResources.ShadowMap->LocalAtlas) PassParameters.lilSceneShadowFilteredTexture = ViewResources.ShadowMap->LocalAtlas;
	}
	const bool bEngineLocalMaps = ViewResources.ShadowMap && BackendDecision.ActiveBackend == ElilToonSceneShadowMode::ShadowMap;
	PassParameters.lilSceneShadowEngineSpotTexture = bEngineLocalMaps && ViewResources.ShadowMap->EngineSpotAtlas
		? ViewResources.ShadowMap->EngineSpotAtlas : GSystemTextures.GetBlackDummy(GraphBuilder);
	PassParameters.lilSceneShadowEngineCubeTexture = bEngineLocalMaps && ViewResources.ShadowMap->EngineCube
		? ViewResources.ShadowMap->EngineCube : GSystemTextures.GetCubeBlackDummy(GraphBuilder);
	PassParameters.lilSceneShadowSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	const FIntRect lilViewRect = Get_lilToonPassViewRect(View, ViewResources);
	const FIntRect SceneViewRect = ViewResources.SceneViewRect.Area() > 0 ? ViewResources.SceneViewRect : View.ViewRect;
	PassParameters.lilSceneColorUVFromSvPosition = Make_lilToonTextureUVFromSvPosition(
		SceneViewRect,
		PassParameters.lilSceneColorTexture->Desc.Extent,
		lilViewRect);

	const bool bUseDedicatedSceneShadowDepth = bSampleSceneShadowDepth && ViewResources.lilSceneShadowDepth;
	const FIntRect SceneDepthViewRect = bUseDedicatedSceneShadowDepth
		? lilViewRect
		: SceneViewRect;
	PassParameters.lilSceneDepthUVFromViewportUV = Make_lilToonTextureUVFromViewportUV(
		SceneDepthViewRect,
		PassParameters.lilSceneDepthTexture->Desc.Extent);

	const FlilToonRendererSettingsSnapshot& Settings = GetlilToonRendererSettingsSnapshot_RenderThread();
	const bool bUseInlineRayTracingSceneShadow =
		BackendDecision.ActiveBackend == ElilToonSceneShadowMode::InlineRayTracing;
	const bool bUseScreenSpaceSceneShadow =
		BackendDecision.ActiveBackend == ElilToonSceneShadowMode::ScreenSpace;
	const bool bUseRayTracedSoftSceneShadow =
		BackendDecision.ActiveBackend == ElilToonSceneShadowMode::RayTracedSoft &&
		ViewResources.lilSceneShadowFiltered != nullptr;
	const bool bUseShadowMap = BackendDecision.ActiveBackend == ElilToonSceneShadowMode::ShadowMap && ViewResources.ShadowMap;
	const float SceneShadowStrength = (bUseShadowMap || bUseInlineRayTracingSceneShadow || bUseScreenSpaceSceneShadow || bUseRayTracedSoftSceneShadow)
		? FMath::Clamp(Settings.SceneShadowStrength, 0.0f, 1.0f)
		: 0.0f;
	PassParameters.lilSceneShadowControls = FVector4f(
		SceneShadowStrength,
		FMath::Max(Settings.SceneShadowTraceDistance, 0.0f),
		FMath::Max(Settings.ScreenSpaceDepthBias, 0.0f),
		static_cast<float>(FMath::Clamp(Settings.ScreenSpaceStepCount, 1, 16)));
	PassParameters.lilSceneShadowBackendControls = FVector4f(
		static_cast<float>(Settings.SceneShadowMode),
		bUseShadowMap ? static_cast<float>(ElilToonSceneShadowMode::ShadowMap) : bUseRayTracedSoftSceneShadow
			? static_cast<float>(ElilToonSceneShadowMode::RayTracedSoft)
			: bUseInlineRayTracingSceneShadow
				? static_cast<float>(ElilToonSceneShadowMode::InlineRayTracing)
				: bUseScreenSpaceSceneShadow
					? static_cast<float>(ElilToonSceneShadowMode::ScreenSpace)
					: static_cast<float>(ElilToonSceneShadowMode::Disabled),
		0.0f,
		0.0f);
	PassParameters.lilSceneShadowUVFromViewportUV = bUseRayTracedSoftSceneShadow
		? Make_lilToonTextureUVFromViewportUV(
			ViewResources.lilSceneShadowOutputRect,
			ViewResources.lilSceneShadowFiltered->Desc.Extent)
		: FVector4f(1.0f, 1.0f, 0.0f, 0.0f);
#if RHI_RAYTRACING
	// The shadow map backend's draws take the inline ray query permutation when a light of the view
	// is traced (bTraceLocalShadows), with or without shadow map resources: bind the scene whenever
	// that can be.
	if (bUseInlineRayTracingSceneShadow ||
		(BackendDecision.ActiveBackend == ElilToonSceneShadowMode::ShadowMap && ShouldTracelilToonLocalShadows(View)))
	{
		PassParameters.lilRayTracingScene = View.GetRayTracingSceneLayerViewChecked(ERayTracingSceneLayer::Base);
	}
#endif
}

void SetuplilToonSceneShaderBindings(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonMeshPassParameters& PassParameters,
	FlilToonViewLightParameters& ViewLightParameters,
	const bool bAllowRayTracedSoftSceneShadow)
{
	const FRDGTextureRef ColorTarget = PassParameters.RenderTargets[0].GetTexture();
	ViewLightParameters.RasterSampleCount = ColorTarget ? ColorTarget->Desc.NumSamples : 1u;
	const auto GetMeshDrawTextureRHI = [&GraphBuilder](FRDGTextureRef Texture) -> FRHITexture*
	{
		if (!Texture)
		{
			return nullptr;
		}

		// Dynamic mesh commands are built by an RDG setup task, before the raster
		// pass executes. Promote graph-created inputs so their RHI resources exist
		// while the commands are built. The RDG fields in FlilToonMeshPassParameters
		// still declare the read dependencies and keep the resources alive.
		GraphBuilder.ConvertToExternalTexture(Texture);
		return Texture->GetRHIUnchecked();
	};

	ViewLightParameters.ShadowMapUniformBuffer = PassParameters.ShadowMap.GetUniformBufferRef();
	// Mesh commands are built before pass execution. Materialize the uniform
	// now while retaining its RDG binding above for resource read dependencies.
	ViewLightParameters.EnvironmentUniformBuffer =
		GraphBuilder.ConvertToExternalUniformBuffer(PassParameters.lilToonEnvironment.GetUniformBuffer());
	ViewLightParameters.GemSkyLightParameters = PassParameters.lilGemSkyLightParameters;
	ViewLightParameters.GemSkyLightColor = PassParameters.lilGemSkyLightColor;
	ViewLightParameters.SceneShadowControls = PassParameters.lilSceneShadowControls;
	ViewLightParameters.SceneShadowBackendControls = PassParameters.lilSceneShadowBackendControls;
	// The shader ANDs W with the receiver's channels (Z, set per draw), so a main
	// light that does not cast, is absent, or misses the receiver traces nothing.
	ViewLightParameters.SceneShadowBackendControls.W = ViewLightParameters.bMainLightCastsSceneShadow
		? static_cast<float>(ViewLightParameters.MainLightChannelMask & 0x7u)
		: 0.0f;
	ViewLightParameters.SceneShadowUVFromViewportUV = PassParameters.lilSceneShadowUVFromViewportUV;
	ViewLightParameters.ReferenceShadowAtlasRHI = GetMeshDrawTextureRHI(PassParameters.lilReferenceShadowAtlas);
	ViewLightParameters.SceneColorUVFromSvPosition = PassParameters.lilSceneColorUVFromSvPosition;
	ViewLightParameters.SceneDepthUVFromViewportUV = PassParameters.lilSceneDepthUVFromViewportUV;
	ViewLightParameters.SceneColorTextureRHI = GetMeshDrawTextureRHI(PassParameters.lilSceneColorTexture);
	ViewLightParameters.SceneDepthTextureRHI = GetMeshDrawTextureRHI(PassParameters.lilSceneDepthTexture);
	ViewLightParameters.SceneShadowRawTextureRHI = GetMeshDrawTextureRHI(PassParameters.lilSceneShadowRawTexture);
	ViewLightParameters.SceneShadowFilteredTextureRHI = GetMeshDrawTextureRHI(PassParameters.lilSceneShadowFilteredTexture);
	ViewLightParameters.SceneShadowEngineSpotTextureRHI = GetMeshDrawTextureRHI(PassParameters.lilSceneShadowEngineSpotTexture);
	ViewLightParameters.SceneShadowEngineCubeTextureRHI = GetMeshDrawTextureRHI(PassParameters.lilSceneShadowEngineCubeTexture);
	if (!bAllowRayTracedSoftSceneShadow &&
		FMath::IsNearlyEqual(
			ViewLightParameters.SceneShadowBackendControls.Y,
			static_cast<float>(ElilToonSceneShadowMode::RayTracedSoft),
			0.25f))
	{
		// v1 receiver data only exists for opaque/cutout surfaces. Do not let
		// overlay or transparent fragments sample the visibility of an unrelated
		// opaque receiver behind them.
		ViewLightParameters.SceneShadowControls.X = 0.0f;
		ViewLightParameters.SceneShadowBackendControls.Y =
			static_cast<float>(ElilToonSceneShadowMode::Disabled);
	}
#if RHI_RAYTRACING
	ViewLightParameters.RayTracingSceneRHI.SafeRelease();
	if (PassParameters.lilRayTracingScene &&
		View.HasRayTracingScene())
	{
		if (const FScene* Scene = View.Family && View.Family->Scene ? View.Family->Scene->GetRenderScene() : nullptr)
		{
			ViewLightParameters.RayTracingSceneRHI =
				Scene->RayTracingScene.CreateLayerViewRHI(GraphBuilder.RHICmdList, ERayTracingSceneLayer::Base, View.GetRayTracingSceneViewHandle());
		}
	}
#endif
}

}
