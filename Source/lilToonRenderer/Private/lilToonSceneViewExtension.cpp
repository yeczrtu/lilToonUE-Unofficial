#include "lilToonSceneViewExtension.h"
#include "lilToonTemporal.h"
#include "lilToonPlatformSupport.h"
#include "lilToonReferenceEnvironment.h"
#include "lilToonSceneViewExtensionInternal.h"

#include "GlobalShader.h"
#include "DepthRendering.h"
#include "HAL/IConsoleManager.h"
#include "PixelShaderUtils.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "PostProcess/PostProcessInputs.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RendererInterface.h"
#include "ScreenPass.h"
#include "SceneRendering.h"
#include "ScenePrivate.h"
#include "SceneTextures.h"
#include "ShaderParameterStruct.h"
#include "lilToonAmbientOcclusion.h"
#include "lilToonCompositePass.h"
#include "lilToonEarlySceneDepth.h"
#include "lilToonUserSceneTexture.h"
#include "lilToonShadowAttenuation.h"
#include "lilToonGemCoverageResolve.h"
#include "lilToonRenderPasses.h"
#include "lilToonViewRenderContext.h"
#include "lilToonRenderResources.h"
#include "lilToonRayTracingActivation.h"
#include "lilToonRayTracedAmbientOcclusion.h"
#include "lilToonRayTracedShadowPass.h"
#include "lilToonRendererSettingsSnapshot.h"
#include "lilToonSceneProxyData.h"
#include "lilToonSkeletalMeshComponent.h"
#include "lilToonStaticMeshComponent.h"

#include "lilToonGraphViewResources.h"

using namespace lilToon::Renderer::Internal;

DEFINE_LOG_CATEGORY_STATIC(LoglilToonSceneShadow, Log, All);
DEFINE_LOG_CATEGORY_STATIC(LoglilToonAmbientOcclusion, Log, All);

namespace lilToon::Renderer::Internal
{
uint8 GetlilToonMSAASampleCount(ERHIFeatureLevel::Type FeatureLevel)
{
	if (FeatureLevel < ERHIFeatureLevel::SM5)
	{
		return 1;
	}

	const FlilToonRendererSettingsSnapshot& Settings = GetlilToonRendererSettingsSnapshot_RenderThread();
	const ElilToonAAType AntiAliasing = Settings.AntiAliasing;
	switch (AntiAliasing)
	{
	case ElilToonAAType::MSAA2x:
		return 2;
	case ElilToonAAType::MSAA4x:
		return 4;
	case ElilToonAAType::MSAA8x:
		return 8;
	default:
		return 1;
	}
}

bool MarkFallbackWarningView(
	TMap<uint32, uint32>& WarnedViewFrames,
	const uint32 ViewKey,
	const uint32 FrameNumber)
{
	if (uint32* LastSeenFrame = WarnedViewFrames.Find(ViewKey))
	{
		*LastSeenFrame = FrameNumber;
		return false;
	}

	if (WarnedViewFrames.Num() >= MaxFallbackWarningViewCount)
	{
		uint32 OldestViewKey = 0u;
		uint32 OldestAge = 0u;
		bool bFoundOldest = false;
		for (const TPair<uint32, uint32>& Entry : WarnedViewFrames)
		{
			// Unsigned subtraction also gives the intended age across frame-number
			// wrap, provided the bounded cache is not left untouched for 2^31 frames.
			const uint32 Age = FrameNumber - Entry.Value;
			if (!bFoundOldest || Age > OldestAge)
			{
				OldestViewKey = Entry.Key;
				OldestAge = Age;
				bFoundOldest = true;
			}
		}
		if (bFoundOldest)
		{
			WarnedViewFrames.Remove(OldestViewKey);
		}
	}

	WarnedViewFrames.Add(ViewKey, FrameNumber);
	return true;
}

FRDGTextureDesc GetlilToonDepthTargetDesc(
	const FRDGTextureDesc& SceneDepthDesc,
	const FIntPoint lilTextureExtent,
	const uint8 NumSamples)
{
	FRDGTextureDesc Desc = SceneDepthDesc;
	Desc.Extent = lilTextureExtent;
	Desc.NumSamples = FMath::Max<uint8>(NumSamples, 1);
	Desc.Flags |= TexCreate_DepthStencilTargetable | TexCreate_ShaderResource;
	Desc.Flags &= ~(TexCreate_ResolveTargetable | TexCreate_DepthStencilResolveTarget);
	return Desc;
}
}

namespace
{

#if RHI_RAYTRACING
int32 RestorelilToonOriginalDynamicGIMethods(
	FSceneViewFamily& ViewFamily,
	const FlilToonRayTracingActivationViewFamilyData& ActivationData)
{
	const int32 RestoreCount = FMath::Min(
		ViewFamily.Views.Num(),
		ActivationData.OriginalDynamicGIMethods.Num());
	for (int32 ViewIndex = 0; ViewIndex < RestoreCount; ++ViewIndex)
	{
		FSceneView* MutableView = const_cast<FSceneView*>(ViewFamily.Views[ViewIndex]);
		if (MutableView)
		{
			MutableView->FinalPostProcessSettings.DynamicGlobalIlluminationMethod =
				ActivationData.OriginalDynamicGIMethods[ViewIndex];
		}
	}
	return RestoreCount;
}
#endif

TAutoConsoleVariable<float> CVar_lilToonScreenPercentage(
	TEXT("r.lilToon.ScreenPercentage"),
	-1.0f,
	TEXT("Dedicated lilToon renderer screen percentage override.\n")
	TEXT(" -1: Use project settings.\n")
	TEXT("  0: Follow the main renderer primary view resolution.\n")
	TEXT(" >0: Use this percentage with r.lilToon.ScreenPercentage.Basis."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<int32> CVar_lilToonScreenPercentageBasis(
	TEXT("r.lilToon.ScreenPercentage.Basis"),
	-1,
	TEXT("Basis for r.lilToon.ScreenPercentage when using a dedicated percentage.\n")
	TEXT(" -1: Use project settings.\n")
	TEXT("  0: Primary view resolution after main ScreenPercentage.\n")
	TEXT("  1: Secondary/output view resolution."),
	ECVF_RenderThreadSafe);

bool ShouldRender_lilToonWorld(const UWorld* World)
{
	if (!World)
	{
		return false;
	}

	switch (World->WorldType)
	{
	case EWorldType::Game:
	case EWorldType::Editor:
	case EWorldType::EditorPreview:
	case EWorldType::PIE:
	case EWorldType::GamePreview:
		return true;
	default:
		return false;
	}
}

template <typename TComponentType>
bool HasEnabled_lilToonPassComponent(const AActor& Actor)
{
	TInlineComponentArray<TComponentType*> Components;
	Actor.GetComponents(Components);

	for (const TComponentType* Component : Components)
	{
		if (Component &&
			Component->IsRegistered() &&
			Component->IsVisible() &&
			Component->UsesDedicatedlilToonRenderer())
		{
			return true;
		}
	}

	return false;
}

bool HasEnabled_lilToonPassComponent(const UWorld* World)
{
	if (!World)
	{
		return false;
	}
	if (!IsInGameThread())
	{
		return true;
	}

	for (TActorIterator<AActor> ActorIt(const_cast<UWorld*>(World)); ActorIt; ++ActorIt)
	{
		const AActor* Actor = *ActorIt;
		if (Actor && (HasEnabled_lilToonPassComponent<UlilToonSkeletalMeshComponent>(*Actor) ||
			HasEnabled_lilToonPassComponent<UlilToonStaticMeshComponent>(*Actor)))
		{
			return true;
		}
	}

	return false;
}

// Whether the view's family asked for the ray tracing scene for the ambient occlusion: decided per family on the game
// thread, where the lilToon Post Process Volumes of its views are known.
bool RequestedlilToonRayTracedAmbientOcclusion(const FSceneView& View)
{
#if RHI_RAYTRACING
	const FlilToonRayTracingActivationViewFamilyData* ActivationData =
		View.Family ? View.Family->GetExtentionData<FlilToonRayTracingActivationViewFamilyData>() : nullptr;
	return ActivationData &&
		ActivationData->bActivationBridgeApplied &&
		ActivationData->bRequestedRayTracedAmbientOcclusion;
#else
	return false;
#endif
}

bool ShouldRequest_lilToonRayTracingSceneShadow_RenderThread()
{
#if RHI_RAYTRACING
	const FlilToonRendererSettingsSnapshot& Settings = GetlilToonRendererSettingsSnapshot_RenderThread();
	if (!Settings.bAllowRayTracingSceneShadows || !Settings.bReceiveSceneShadows || Settings.SceneShadowStrength <= 0.0f)
	{
		return false;
	}
	if (Settings.SceneShadowMode == ElilToonSceneShadowMode::InlineRayTracing)
	{
		return GRHISupportsInlineRayTracing;
	}
	return Settings.SceneShadowMode == ElilToonSceneShadowMode::RayTracedSoft &&
		GRHISupportsRayTracing &&
		GRHISupportsRayTracingShaders &&
		ArelilToonRayTracedShadowMaterialsEnabled();
#else
	return false;
#endif
}

bool ShouldActivate_lilToonContext(const FSceneViewExtensionContext& Context)
{
	if (!lilToon::Platform::SupportsDedicatedRendering(Context.GetWorld()))
	{
		return false;
	}

	const UWorld* World = Context.GetWorld();
	if (!ShouldRender_lilToonWorld(World))
	{
		return false;
	}

	// Blueprint preview worlds need the dedicated passes too, but unrelated
	// editor previews should not activate the renderer or its RT restore bridge.
	if (World->WorldType == EWorldType::Editor || World->WorldType == EWorldType::EditorPreview)
	{
		return HasEnabled_lilToonPassComponent(World) || IslilToonUserSceneTextureRequested_GameThread();
	}

	return true;
}

ElilToonScreenPercentageBasis Get_lilToonScreenPercentageBasis(const FlilToonRendererSettingsSnapshot& Settings)
{
	const int32 CVarValue = CVar_lilToonScreenPercentageBasis.GetValueOnRenderThread();
	if (CVarValue == 0)
	{
		return ElilToonScreenPercentageBasis::PrimaryView;
	}
	if (CVarValue == 1)
	{
		return ElilToonScreenPercentageBasis::SecondaryView;
	}

	return Settings.ScreenPercentageBasis;
}

float Get_lilToonManualScreenPercentage(const FlilToonRendererSettingsSnapshot& Settings)
{
	const float CVarValue = CVar_lilToonScreenPercentage.GetValueOnRenderThread();
	if (CVarValue == 0.0f)
	{
		return 0.0f;
	}
	if (CVarValue > 0.0f)
	{
		return FMath::Clamp(CVarValue, 1.0f, 400.0f);
	}

	if (Settings.ScreenPercentageMode == ElilToonScreenPercentageMode::Manual)
	{
		return FMath::Clamp(Settings.ScreenPercentage, 1.0f, 400.0f);
	}

	return 0.0f;
}

class FlilToonCopyDepthPS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonCopyDepthPS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonCopyDepthPS, FGlobalShader);

	class FMSAASampleCount : SHADER_PERMUTATION_SPARSE_INT("LILTOON_DEPTH_COPY_MSAA_SAMPLE_COUNT", 1, 2, 4, 8);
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
};

IMPLEMENT_GLOBAL_SHADER(FlilToonCopyDepthPS, "/Plugin/lilToonUE/Private/lilToonDepthCopy.usf", "MainPS", SF_Pixel);

class FlilToonWriteSceneDepthPS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonWriteSceneDepthPS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonWriteSceneDepthPS, FGlobalShader);

	class FMSAASampleCount : SHADER_PERMUTATION_SPARSE_INT("LILTOON_DEPTH_WRITEBACK_MSAA_SAMPLE_COUNT", 1, 2, 4, 8);
	class FAuxiliaryDepth : SHADER_PERMUTATION_BOOL("LIL_TEMPORAL_AUXILIARY_DEPTH");
	using FPermutationDomain = TShaderPermutationDomain<FMSAASampleCount, FAuxiliaryDepth>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(FScreenTransform, SvPositionToLilTextureUV)
		SHADER_PARAMETER(FVector2f, lilDepthTextureExtent)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilColorTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, lilColorSampler)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilDepthTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2DMS, lilDepthTextureMS)
		SHADER_PARAMETER(float, CoverageThreshold)
		SHADER_PARAMETER(uint32, TemporalIntegration)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, TemporalVelocity)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, TemporalSurfaceDepth)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, TemporalRasterDepth)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		const FPermutationDomain Permutation(Parameters.PermutationId);
		return lilToon::Platform::SupportsDedicatedRendering(Parameters.Platform) &&
			(!Permutation.Get<FAuxiliaryDepth>() || Permutation.Get<FMSAASampleCount>() > 1);
	}
};

IMPLEMENT_GLOBAL_SHADER(FlilToonWriteSceneDepthPS, "/Plugin/lilToonUE/Private/lilToonDepthWriteback.usf", "MainPS", SF_Pixel);

FRDGTextureMSAA Create_lilToonTextureMSAA(
	FRDGBuilder& GraphBuilder,
	FRDGTextureDesc Desc,
	uint8 NumSamples,
	const TCHAR* NameMultisampled,
	const TCHAR* NameResolved)
{
	Desc.NumSamples = FMath::Max<uint8>(NumSamples, 1);
	return CreateTextureMSAA(GraphBuilder, Desc, NameMultisampled, NameResolved);
}

FRDGTextureMSAA Create_lilToonDepthTextureMSAA(
	FRDGBuilder& GraphBuilder,
	FRDGTextureDesc Desc,
	uint8 NumSamples,
	const TCHAR* Name)
{
	Desc.NumSamples = FMath::Max<uint8>(NumSamples, 1);
	Desc.Flags |= TexCreate_DepthStencilTargetable;
	Desc.Flags &= ~(TexCreate_ResolveTargetable | TexCreate_DepthStencilResolveTarget);
	return FRDGTextureMSAA(GraphBuilder.CreateTexture(Desc, Name));
}
}

namespace lilToon::Renderer::Internal
{
void AddlilToonSceneDepthAtLilResolutionPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources,
	FRDGTextureRef SourceDepthTexture,
	const FDepthStencilBinding& DestinationBinding,
	FRHIDepthStencilState* DepthStencilState,
	const uint32 StencilRef,
	FRDGEventName&& EventName)
{
	FRDGTextureRef DestinationDepthTexture = DestinationBinding.GetTexture();
	check(SourceDepthTexture && DestinationDepthTexture);

	FlilToonCopyDepthPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FlilToonCopyDepthPS::FParameters>();
	const FIntRect SourceRect = ViewResources.SceneViewRect.Area() > 0 ? ViewResources.SceneViewRect : View.ViewRect;
	const FIntRect DestinationRect = ViewResources.lilViewRect.Area() > 0
		? ViewResources.lilViewRect
		: FIntRect(FIntPoint::ZeroValue, DestinationDepthTexture->Desc.Extent);
	const FScreenPassTextureViewport SourceViewport(SourceDepthTexture, SourceRect);
	const FScreenPassTextureViewport DestinationViewport(DestinationDepthTexture, DestinationRect);
	PassParameters->SvPositionToSourceTextureUV =
		FScreenTransform::ChangeTextureBasisFromTo(DestinationViewport, FScreenTransform::ETextureBasis::TexelPosition, FScreenTransform::ETextureBasis::ViewportUV) *
		FScreenTransform::ChangeTextureBasisFromTo(SourceViewport, FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
	PassParameters->SourceDepthTextureExtent = FVector2f(
		static_cast<float>(SourceDepthTexture->Desc.Extent.X),
		static_cast<float>(SourceDepthTexture->Desc.Extent.Y));
	if (SourceDepthTexture->Desc.NumSamples > 1)
	{
		PassParameters->DepthTextureMS = SourceDepthTexture;
	}
	else
	{
		PassParameters->DepthTexture = SourceDepthTexture;
	}
	PassParameters->RenderTargets.DepthStencil = DestinationBinding;

	const int32 SourceSampleCount = FMath::Clamp<int32>(SourceDepthTexture->Desc.NumSamples, 1, 8);
	FlilToonCopyDepthPS::FPermutationDomain PermutationVector;
	PermutationVector.Set<FlilToonCopyDepthPS::FMSAASampleCount>(SourceSampleCount);
	TShaderMapRef<FlilToonCopyDepthPS> PixelShader(View.ShaderMap, PermutationVector);
	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder,
		View.ShaderMap,
		MoveTemp(EventName),
		PixelShader,
		PassParameters,
		DestinationRect,
		nullptr,
		nullptr,
		DepthStencilState,
		StencilRef);
}
}

namespace
{

void Add_lilToonDepthCopyPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources,
	FRDGTextureRef SourceDepthTexture,
	FRDGTextureRef DestinationDepthTexture)
{
	if (!SourceDepthTexture || !DestinationDepthTexture)
	{
		return;
	}

	AddlilToonSceneDepthAtLilResolutionPass(
		GraphBuilder,
		View,
		ViewResources,
		SourceDepthTexture,
		FDepthStencilBinding(
			DestinationDepthTexture,
			ERenderTargetLoadAction::ENoAction,
			ERenderTargetLoadAction::ELoad,
			FExclusiveDepthStencil::DepthWrite_StencilWrite),
		TStaticDepthStencilState<
			true, CF_Always,
			true, CF_Always, SO_Zero, SO_Zero, SO_Zero,
			true, CF_Always, SO_Zero, SO_Zero, SO_Zero>::GetRHI(),
		0,
		RDG_EVENT_NAME("lilToon.CopyDepthToMSAA"));
}

FRDGTextureRef GetlilToonSceneDepthTexture(const FSceneView& View, const FPostProcessingInputs& Inputs)
{
	if (Inputs.ViewFamilyDepthTexture)
	{
		return Inputs.ViewFamilyDepthTexture;
	}

	if (!View.bIsViewInfo)
	{
		return nullptr;
	}

	const FMinimalSceneTextures& SceneTextures = static_cast<const FViewInfo&>(View).GetSceneTextures();
	if (SceneTextures.Depth.Target)
	{
		return SceneTextures.Depth.Target;
	}

	return SceneTextures.Depth.Resolve;
}

FRDGTextureRef GetlilToonWritableSceneDepthTexture(const FSceneView& View, const FPostProcessingInputs& Inputs)
{
	if (Inputs.ViewFamilyDepthTexture && EnumHasAnyFlags(Inputs.ViewFamilyDepthTexture->Desc.Flags, TexCreate_DepthStencilTargetable))
	{
		return Inputs.ViewFamilyDepthTexture;
	}

	if (!View.bIsViewInfo)
	{
		return nullptr;
	}

	const FMinimalSceneTextures& SceneTextures = static_cast<const FViewInfo&>(View).GetSceneTextures();
	return SceneTextures.Depth.Target;
}

void Add_lilToonSceneDepthWritebackPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& ViewResources)
{
	if (!ViewResources.SceneDepthTarget ||
		!ViewResources.lilColor ||
		!ViewResources.lilDepthMSAA.IsValid() ||
		!ViewResources.lilDepthMSAA.Target)
	{
		return;
	}
	if (!EnumHasAnyFlags(ViewResources.SceneDepthTarget->Desc.Flags, TexCreate_DepthStencilTargetable))
	{
		return;
	}

	const FIntRect ViewRect = ViewResources.SceneViewRect.Width() > 0 && ViewResources.SceneViewRect.Height() > 0
		? ViewResources.SceneViewRect
		: View.ViewRect;
	const FScreenPassTextureViewport OutputViewport(ViewResources.SceneDepthTarget, ViewRect);
	const FIntRect lilViewRect = ViewResources.lilViewRect.Area() > 0
		? ViewResources.lilViewRect
		: FIntRect(FIntPoint::ZeroValue, ViewResources.lilColor->Desc.Extent);
	const FScreenPassTextureViewport lilViewport(ViewResources.lilColor, lilViewRect);

	FlilToonWriteSceneDepthPS::FParameters* PassParameters = GraphBuilder.AllocParameters<FlilToonWriteSceneDepthPS::FParameters>();
	PassParameters->SvPositionToLilTextureUV =
		FScreenTransform::ChangeTextureBasisFromTo(OutputViewport, FScreenTransform::ETextureBasis::TexelPosition, FScreenTransform::ETextureBasis::ViewportUV) *
		FScreenTransform::ChangeTextureBasisFromTo(lilViewport, FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
	PassParameters->lilDepthTextureExtent = FVector2f(
		static_cast<float>(ViewResources.lilDepthMSAA.Target->Desc.Extent.X),
		static_cast<float>(ViewResources.lilDepthMSAA.Target->Desc.Extent.Y));
	PassParameters->lilColorTexture = ViewResources.lilColor;
	PassParameters->lilColorSampler = TStaticSamplerState<SF_Point, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	if (ViewResources.lilDepthMSAA.Target->Desc.NumSamples > 1)
	{
		PassParameters->lilDepthTextureMS = ViewResources.lilDepthMSAA.Target;
	}
	else
	{
		PassParameters->lilDepthTexture = ViewResources.lilDepthMSAA.Target;
	}
	PassParameters->CoverageThreshold = 1.0e-4f;
	PassParameters->TemporalIntegration = ViewResources.bTemporalIntegration ? 1u : 0u;
	PassParameters->TemporalVelocity = ViewResources.TemporalVelocity ? ViewResources.TemporalVelocity : GSystemTextures.GetBlackDummy(GraphBuilder);
	PassParameters->TemporalSurfaceDepth = ViewResources.TemporalSurfaceDepth ? ViewResources.TemporalSurfaceDepth : GSystemTextures.GetBlackDummy(GraphBuilder);
	PassParameters->TemporalRasterDepth = ViewResources.TemporalRasterDepth ? ViewResources.TemporalRasterDepth : GSystemTextures.GetBlackDummy(GraphBuilder);
	PassParameters->RenderTargets.DepthStencil = FDepthStencilBinding(
		ViewResources.SceneDepthTarget,
		ERenderTargetLoadAction::ELoad,
		ERenderTargetLoadAction::ELoad,
		FExclusiveDepthStencil::DepthWrite_StencilNop);

	FRHIDepthStencilState* DepthStencilState = TStaticDepthStencilState<true, CF_Always>::GetRHI();
	const int32 SourceSampleCount = FMath::Clamp<int32>(ViewResources.lilDepthMSAA.Target->Desc.NumSamples, 1, 8);
	FlilToonWriteSceneDepthPS::FPermutationDomain PermutationVector;
	PermutationVector.Set<FlilToonWriteSceneDepthPS::FMSAASampleCount>(SourceSampleCount);
	PermutationVector.Set<FlilToonWriteSceneDepthPS::FAuxiliaryDepth>(ViewResources.TemporalSurfaceDepth != nullptr);
	TShaderMapRef<FlilToonWriteSceneDepthPS> PixelShader(View.ShaderMap, PermutationVector);
	ClearUnusedGraphResources(PixelShader, PassParameters);
	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder,
		View.ShaderMap,
		RDG_EVENT_NAME("lilToon.WriteSceneDepth %dx%d", ViewRect.Width(), ViewRect.Height()),
		PixelShader,
		PassParameters,
		ViewRect,
		nullptr,
		nullptr,
		DepthStencilState,
		0);
}
}

namespace lilToon::Renderer::Internal
{
bool ShouldRender_lilToonView(const FSceneView& View)
{
	const FSceneViewFamily* ViewFamily = View.Family;
	const FSceneInterface* Scene = ViewFamily ? ViewFamily->Scene : nullptr;
	return Scene && ShouldRender_lilToonWorld(Scene->GetWorld());
}

FlilToonResolutionInfo Get_lilToonResolutionInfo(const FViewInfo& View)
{
	const FlilToonRendererSettingsSnapshot& Settings = GetlilToonRendererSettingsSnapshot_RenderThread();
	const float ManualScreenPercentage = Get_lilToonManualScreenPercentage(Settings);

	FIntPoint BaseExtent = View.ViewRect.Size();
	float Scale = 1.0f;
	if (ManualScreenPercentage > 0.0f)
	{
		Scale = ManualScreenPercentage / 100.0f;
		if (Get_lilToonScreenPercentageBasis(Settings) == ElilToonScreenPercentageBasis::SecondaryView)
		{
			BaseExtent = View.GetSecondaryViewRectSize();
			if (BaseExtent.X <= 0 || BaseExtent.Y <= 0)
			{
				BaseExtent = View.UnscaledViewRect.Size();
			}
		}
	}

	FlilToonResolutionInfo Result;
	Result.TextureExtent = FIntPoint(
		FMath::Max(1, FMath::RoundToInt(static_cast<float>(FMath::Max(BaseExtent.X, 1)) * Scale)),
		FMath::Max(1, FMath::RoundToInt(static_cast<float>(FMath::Max(BaseExtent.Y, 1)) * Scale)));
	Result.ViewRect = FIntRect(FIntPoint::ZeroValue, Result.TextureExtent);
	return Result;
}

}

#if RHI_RAYTRACING
FlilToonRayTracingActivationRestoreViewExtension::FlilToonRayTracingActivationRestoreViewExtension(
	const FAutoRegister& AutoRegister)
	: FSceneViewExtensionBase(AutoRegister)
{
}

bool FlilToonRayTracingActivationRestoreViewExtension::IsActiveThisFrame_Internal(
	const FSceneViewExtensionContext& Context) const
{
	return ShouldActivate_lilToonContext(Context);
}

int32 FlilToonRayTracingActivationRestoreViewExtension::GetPriority() const
{
	// Active extensions are sorted in descending priority for both callbacks.
	// The main extension mutates last in BeginRenderViewFamily; this companion
	// restores first in PostCreateSceneRenderer.
	return MAX_int32;
}

void FlilToonRayTracingActivationRestoreViewExtension::PostCreateSceneRenderer(
	const FSceneViewFamily& InViewFamily,
	ISceneRenderer* Renderer)
{
	(void)Renderer;

	FSceneViewFamily& MutableViewFamily = const_cast<FSceneViewFamily&>(InViewFamily);
	FlilToonRayTracingActivationViewFamilyData* ActivationData =
		MutableViewFamily.GetExtentionData<FlilToonRayTracingActivationViewFamilyData>();
	if (!ActivationData ||
		!ActivationData->bActivationBridgeApplied ||
		ActivationData->bGameThreadOriginalMethodsRestored)
	{
		return;
	}

	const int32 RestoreCount = RestorelilToonOriginalDynamicGIMethods(
		MutableViewFamily,
		*ActivationData);
	ensureMsgf(
		RestoreCount == MutableViewFamily.Views.Num() &&
		RestoreCount == ActivationData->OriginalDynamicGIMethods.Num(),
		TEXT("lilToon RayTracedSoft activation bridge game-thread view count changed."));
	ActivationData->bGameThreadOriginalMethodsRestored = true;
}

void FlilToonRayTracingActivationRestoreViewExtension::PreRenderViewFamily_RenderThread(
	FRDGBuilder& GraphBuilder,
	FSceneViewFamily& InViewFamily)
{
	(void)GraphBuilder;

	FlilToonRayTracingActivationViewFamilyData* ActivationData =
		InViewFamily.GetExtentionData<FlilToonRayTracingActivationViewFamilyData>();
	if (!ActivationData ||
		!ActivationData->bActivationBridgeApplied ||
		ActivationData->bRenderThreadOriginalMethodsRestored)
	{
		return;
	}

	const int32 RestoreCount = RestorelilToonOriginalDynamicGIMethods(
		InViewFamily,
		*ActivationData);
	ensureMsgf(
		RestoreCount == InViewFamily.Views.Num() &&
		RestoreCount == ActivationData->OriginalDynamicGIMethods.Num(),
		TEXT("lilToon RayTracedSoft activation bridge view count changed before render."));
	ActivationData->bRenderThreadOriginalMethodsRestored = true;
}
#endif

void AddlilToonTemporalDepthSeed(FRDGBuilder& GraphBuilder, const FViewInfo& View,
	const FlilToonViewResources& Resources, FRDGTextureRef Destination)
{
	if (GetlilToonRendererSettingsSnapshot_RenderThread().bCopySceneDepthTolilDepth)
		Add_lilToonDepthCopyPass(GraphBuilder, View, Resources, Resources.SceneDepth, Destination);
}

FlilToonSceneViewExtension::FlilToonSceneViewExtension(const FAutoRegister& AutoRegister)
	: FSceneViewExtensionBase(AutoRegister)
{
	bool bRequestRayTracing = ShouldRequestlilToonRayTracingSceneShadow_AnyThread();
#if RHI_RAYTRACING
	bRequestRayTracing = bRequestRayTracing && GRHISupportsRayTracing &&
		(!ShouldRequestlilToonRayTracedSoftSceneShadow_AnyThread() ||
			ArelilToonRayTracedShadowMaterialsEnabled());
#else
	bRequestRayTracing = false;
#endif
	bRequestRayTracingSceneShadow.Store(bRequestRayTracing);
}

bool FlilToonSceneViewExtension::IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const
{
	return ShouldActivate_lilToonContext(Context);
}

int32 FlilToonSceneViewExtension::GetPriority() const
{
	// The UE 5.8 RT activation bridge temporarily changes a copied view field in
	// BeginRenderViewFamily. Run after ordinary extensions so they always observe
	// the authored GI method during their game-thread setup.
	return MIN_int32;
}

ESceneViewExtensionFlags FlilToonSceneViewExtension::GetFlags() const
{
	bool bRequestRayTracing = bRequestRayTracingSceneShadow.Load() || bRequestRayTracedAmbientOcclusion.Load();
	bool bRequestInlineRayTracing =
		ShouldRequestlilToonInlineRayTracingSceneShadow_AnyThread();

#if RHI_RAYTRACING
	// UE queries these flags on the render thread while processing a specific
	// family. Use the queued render-thread snapshot there, rather than the
	// game-thread atomics that may already describe a later frame.
	if (IsInRenderingThread() || IsInParallelRenderingThread())
	{
		const FlilToonRendererSettingsSnapshot& Settings =
			GetlilToonRendererSettingsSnapshot_RenderThread();
		bRequestInlineRayTracing =
			Settings.RequestsInlineRayTracingSceneShadow() &&
			GRHISupportsInlineRayTracing;
		const bool bRequestRayTracedSoft =
			Settings.RequestsRayTracedSoftSceneShadow() &&
			GRHISupportsRayTracing &&
			GRHISupportsRayTracingShaders &&
			ArelilToonRayTracedShadowMaterialsEnabled();
		// No family is known here. The callback this subscribes to acts only for a family that asked for the ambient
		// occlusion, and the subscription alone builds no ray tracing scene.
		const bool bRequestRayTracedAmbientOcclusionMethod =
			Settings.RequestsRayTracedAmbientOcclusion() &&
			GRHISupportsRayTracing &&
			GRHISupportsRayTracingShaders &&
			ArelilToonRayTracedAmbientOcclusionMaterialsEnabled();
		bRequestRayTracing = bRequestInlineRayTracing || bRequestRayTracedSoft || bRequestRayTracedAmbientOcclusionMethod;
	}
#else
	bRequestRayTracing = false;
	bRequestInlineRayTracing = false;
#endif

	if (!bRequestRayTracing)
	{
		return ESceneViewExtensionFlags::None;
	}

	ESceneViewExtensionFlags Flags =
		ESceneViewExtensionFlags::SubscribesToPostTLASBuild;
	if (bRequestInlineRayTracing)
	{
		Flags |= ESceneViewExtensionFlags::RequiresHardwareInlineRayTracing;
	}
	return Flags;
}

void FlilToonSceneViewExtension::BeginRenderViewFamily(FSceneViewFamily& InViewFamily)
{
	const FlilToonRendererSettingsSnapshot Snapshot =
		QueuelilToonRendererSettingsSnapshotUpdate_GameThread(
			InViewFamily.Views.IsEmpty() ? GMaxRHIShaderPlatform : InViewFamily.Views[0]->GetShaderPlatform());
	bool bRequestRayTracing = Snapshot.RequestsRayTracingSceneShadow();
#if RHI_RAYTRACING
	bRequestRayTracing = bRequestRayTracing && GRHISupportsRayTracing &&
		(Snapshot.SceneShadowMode != ElilToonSceneShadowMode::InlineRayTracing || GRHISupportsInlineRayTracing) &&
		(Snapshot.SceneShadowMode != ElilToonSceneShadowMode::RayTracedSoft ||
			(GRHISupportsRayTracingShaders && ArelilToonRayTracedShadowMaterialsEnabled()));
	if (bRequestRayTracing &&
		Snapshot.SceneShadowMode == ElilToonSceneShadowMode::RayTracedSoft)
	{
		const FSceneView* FirstView = InViewFamily.Views.IsEmpty()
			? nullptr
			: InViewFamily.Views[0];
		bRequestRayTracing = FirstView && !IsForwardShadingEnabled(FirstView->GetShaderPlatform());
	}
	if (InViewFamily.EngineShowFlags.PathTracing)
	{
		// UE builds a path-tracing-only material RTPSO and deliberately skips GI
		// plugin ray-generation preparation for this family.
		bRequestRayTracing = false;
	}
#else
	bRequestRayTracing = false;
#endif
	bRequestRayTracingSceneShadow.Store(bRequestRayTracing);

	// The ambient occlusion needs the ray tracing scene only in a family where a lilToon Post Process Volume turns it on.
	// The volumes are already blended into the views here.
	bool bRequestAmbientOcclusion = false;
#if RHI_RAYTRACING
	if (Snapshot.RequestsRayTracedAmbientOcclusion() &&
		GRHISupportsRayTracing &&
		GRHISupportsRayTracingShaders &&
		ArelilToonRayTracedAmbientOcclusionMaterialsEnabled() &&
		!InViewFamily.EngineShowFlags.PathTracing &&
		!InViewFamily.Views.IsEmpty() &&
		InViewFamily.Views[0] &&
		!IsForwardShadingEnabled(InViewFamily.Views[0]->GetShaderPlatform()))
	{
		for (const FSceneView* View : InViewFamily.Views)
		{
			if (View && HaslilToonAmbientOcclusion(*View))
			{
				bRequestAmbientOcclusion = true;
				break;
			}
		}
	}
#endif
	bRequestRayTracedAmbientOcclusion.Store(bRequestAmbientOcclusion);

#if RHI_RAYTRACING
	// FDeferredShadingSceneRenderer copies the family immediately after this
	// callback. Marking the copied views as GI-plugin views lets UE's exported
	// AnyRayTracingPassEnabled delegate request TLAS setup before the first
	// render-thread view-extension callback. RayTracedSoft also gets its material
	// RTPSO through the GI prepare delegate; Inline uses only the early TLAS
	// activation side of this bridge. The marker is temporary.
	// The ambient occlusion uses the bridge the way RayTracedSoft does.
	const bool bCanApplySceneShadowActivationBridge = bRequestRayTracing &&
		(Snapshot.SceneShadowMode == ElilToonSceneShadowMode::RayTracedSoft ||
			(Snapshot.SceneShadowMode == ElilToonSceneShadowMode::InlineRayTracing &&
			 GRHISupportsRayTracingShaders));
	const bool bCanApplyActivationBridge = bCanApplySceneShadowActivationBridge || bRequestAmbientOcclusion;
	if (bCanApplyActivationBridge &&
		!InViewFamily.Views.IsEmpty())
	{
		FlilToonRayTracingActivationViewFamilyData* ActivationData =
			InViewFamily.GetOrCreateExtentionData<FlilToonRayTracingActivationViewFamilyData>();
		ActivationData->OriginalDynamicGIMethods.Reset(InViewFamily.Views.Num());
		ActivationData->bActivationBridgeApplied = true;
		ActivationData->bGameThreadOriginalMethodsRestored = false;
		ActivationData->bRenderThreadOriginalMethodsRestored = false;
		ActivationData->RequestedBackend = bCanApplySceneShadowActivationBridge
			? Snapshot.SceneShadowMode
			: ElilToonSceneShadowMode::Disabled;
		ActivationData->bRayTracedShadowRGSPrepared = false;
		ActivationData->bRequestedRayTracedAmbientOcclusion = bRequestAmbientOcclusion;
		ActivationData->bRayTracedAmbientOcclusionRGSPrepared = false;

		for (const FSceneView* ConstView : InViewFamily.Views)
		{
			FSceneView* MutableView = const_cast<FSceneView*>(ConstView);
			if (!MutableView)
			{
				ActivationData->OriginalDynamicGIMethods.Add(
					EDynamicGlobalIlluminationMethod::None);
				continue;
			}

			ActivationData->OriginalDynamicGIMethods.Add(
				MutableView->FinalPostProcessSettings.DynamicGlobalIlluminationMethod);
			MutableView->FinalPostProcessSettings.DynamicGlobalIlluminationMethod =
				EDynamicGlobalIlluminationMethod::Plugin;
		}
	}
#endif
}

void FlilToonSceneViewExtension::PreRenderView_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& InView)
{
	GraphBuilder.Blackboard.GetOrCreate<FlilToonGraphViewResources>().Views.AddUnique(&InView);
#if RHI_RAYTRACING
	const bool bSceneShadow = ShouldRequest_lilToonRayTracingSceneShadow_RenderThread();
	if ((!bSceneShadow && !RequestedlilToonRayTracedAmbientOcclusion(InView)) ||
		!InView.bIsViewInfo ||
		(InView.Family && InView.Family->EngineShowFlags.PathTracing))
	{
		return;
	}

	FViewInfo& View = static_cast<FViewInfo&>(InView);
	if (View.IsRayTracingAllowedForView())
	{
		// RayTracedSoft and the ambient occlusion were requested before UE initialized
		// the family and only need the material pipeline. Do not claim native RT
		// shadows for them: that would add every UE shadow ray-gen permutation to the
		// RTPSO even though lilToon dispatches only its own visibility shaders.
		View.bHasAnyRayTracingPass = true;
		if (bSceneShadow &&
			GetlilToonRendererSettingsSnapshot_RenderThread().SceneShadowMode ==
			ElilToonSceneShadowMode::InlineRayTracing)
		{
			View.bHasRayTracingShadows = true;
		}
	}
#endif
}

void FlilToonSceneViewExtension::PostTLASBuild_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& InView)
{
#if RHI_RAYTRACING
	const bool bSceneShadow = ShouldRequest_lilToonRayTracingSceneShadow_RenderThread();
	if ((!bSceneShadow && !RequestedlilToonRayTracedAmbientOcclusion(InView)) ||
		!InView.bIsViewInfo ||
		(InView.Family && InView.Family->EngineShowFlags.PathTracing))
	{
		return;
	}

	FViewInfo& View = static_cast<FViewInfo&>(InView);
	if (View.IsRayTracingAllowedForView())
	{
		View.bHasAnyRayTracingPass = true;
		if (bSceneShadow &&
			GetlilToonRendererSettingsSnapshot_RenderThread().SceneShadowMode ==
			ElilToonSceneShadowMode::InlineRayTracing)
		{
			View.bHasRayTracingShadows = true;
		}
	}
#endif
}

void FlilToonSceneViewExtension::PreRenderBasePass_RenderThread(FRDGBuilder& GraphBuilder, const bool bDepthBufferIsPopulated)
{
	// Early scene depth goes in here where it can: the base pass then skips what the character hides.
	if (bDepthBufferIsPopulated)
	{
		AddlilToonEarlySceneDepthInstallBeforeBasePass(GraphBuilder);
	}
}

void FlilToonSceneViewExtension::PostRenderBasePassDeferred_RenderThread(
	FRDGBuilder& GraphBuilder,
	FSceneView& InView,
	const FRenderTargetBindingSlots& RenderTargets,
	TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures)
{
	// The last hook before UE copies scene depth into its history and runs Lumen. Views that
	// took early depth before the base pass are skipped.
	if (InView.bIsViewInfo)
	{
		AddlilToonEarlySceneDepthInstall(GraphBuilder, static_cast<FViewInfo&>(InView), &RenderTargets);
		// Before the engine requests virtual shadow map pages from depth and G-buffer.
		AddlilToonEarlySceneDepthShadowPages(GraphBuilder, static_cast<const FViewInfo&>(InView));
	}
}

void FlilToonSceneViewExtension::PrePostProcessPass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessingInputs& Inputs)
{
	if (InView.bIsViewInfo)
	{
		// Normally done at PostOpaque. Nothing below may read scene depth before this.
		AddlilToonEarlySceneDepthRestore(GraphBuilder, static_cast<const FViewInfo&>(InView),
			GetlilToonWritableSceneDepthTexture(InView, Inputs));
	}
	const auto* State = GraphBuilder.Blackboard.Get<FlilToonGraphViewResources>();
	if (State && State->PreTranslucencyCompositeViews.Contains(&InView))
	{
		return;
	}
	RegisterlilToonPasses(GraphBuilder, InView, Inputs.ViewFamilyTexture,
		GetlilToonSceneDepthTexture(InView, Inputs), GetlilToonWritableSceneDepthTexture(InView, Inputs));
}

void FlilToonSceneViewExtension::SubscribeToPostProcessingPass(EPostProcessingPass PassId, const FSceneView& View, FPostProcessingPassDelegateArray& InOutPassCallbacks, bool bIsPassEnabled)
{
	if (!ShouldRender_lilToonView(View))
	{
		return;
	}

	const FlilToonRendererSettingsSnapshot& Settings = GetlilToonRendererSettingsSnapshot_RenderThread();
	const ElilToonCompositeLocation CompositeLocation = Settings.CompositeLocation;

	if (PassId == EPostProcessingPass::BeforeDOF && (ShouldExportlilToonUserSceneTexture(View) || ShouldExportlilToonShadowAttenuation(View)))
	{
		InOutPassCallbacks.Add(FPostProcessingPassDelegate::CreateRaw(this, &FlilToonSceneViewExtension::ExportUserSceneTexture_RenderThread));
	}
	if (!IslilToonUserSceneTextureExportOnly(View) && PassId == GetPostProcessingPassForLocation(CompositeLocation))
	{
		InOutPassCallbacks.Add(FPostProcessingPassDelegate::CreateRaw(this, &FlilToonSceneViewExtension::PostProcessPass_RenderThread));
	}

}

void FlilToonSceneViewExtension::PostOpaqueRender_RenderThread(FPostOpaqueRenderParameters& Parameters)
{
	if (!Parameters.GraphBuilder || !Parameters.View)
	{
		return;
	}
	FRDGBuilder& GraphBuilder = *Parameters.GraphBuilder;
	const FViewInfo& View = *Parameters.View;
	// Before any early return: the passes below, and UE translucency after them, must read the
	// original scene depth wherever early depth was written.
	AddlilToonEarlySceneDepthRestore(GraphBuilder, View, Parameters.DepthTexture);
	auto* State = GraphBuilder.Blackboard.GetMutable<FlilToonGraphViewResources>();
	// Shared with the early scene depth hook, which must know whether this composite will run.
	if (!WilllilToonCompositeBeforeTranslucency(State, View, Parameters.ColorTexture, Parameters.DepthTexture))
	{
		return;
	}
	const FRDGTextureMSAA& SceneDepth = View.GetSceneTextures().Depth;

	const bool bVelocityWasProduced = HasBeenProduced(Parameters.VelocityTexture);
	RegisterlilToonPasses(GraphBuilder, View, Parameters.ColorTexture, Parameters.DepthTexture, Parameters.DepthTexture, Parameters.VelocityTexture);
	if (!bVelocityWasProduced && HasBeenProduced(Parameters.VelocityTexture))
	{
		// Earlier UE UBs may still reference the black fallback. Recreate the
		// family UB so translucency and post processing see the new producer.
		auto& SceneTextures = const_cast<FSceneTextures&>(View.GetSceneTextures());
		SceneTextures.UniformBuffer = CreateSceneTextureUniformBuffer(
			GraphBuilder, &SceneTextures, View.GetFeatureLevel(), SceneTextures.SetupMode);
		Parameters.SceneTexturesUniformParams = SceneTextures.UniformBuffer;
	}
	const FlilToonViewResources* Resources = State->CompositeResources.Find(&View);
	if (!Resources)
	{
		return;
	}

	FPostProcessMaterialInputs Inputs;
	Inputs.SetInput(GraphBuilder, EPostProcessMaterialInput::SceneColor,
		FScreenPassTexture(Parameters.ColorTexture, View.ViewRect));
	const FScreenPassTexture Output = AddlilToonCompositePass(
		GraphBuilder, View, Inputs, ElilToonCompositeLocation::SceneIntegrated, Resources);
	// Composite reads scene color and writes a distinct texture. Only copy this view's
	// rectangle back: other split-screen views can share the same scene targets.
	// CMAA2 produces RGBA16F even when scene color is R11G11B10. The draw helper
	// converts differing formats and retains a hardware copy for matching formats.
	if (Output.IsValid() && Output.Texture != Parameters.ColorTexture)
	{
		AddDrawTexturePass(GraphBuilder, FScreenPassViewInfo(View), Output.Texture, Parameters.ColorTexture,
			Output.ViewRect.Min, View.ViewRect.Min, View.ViewRect.Size());
	}
	// Separate translucency may sample the resolved depth rather than the attachment.
	if (SceneDepth.IsSeparate())
	{
		FlilToonViewResources ResolveResources = *Resources;
		ResolveResources.SceneDepthTarget = SceneDepth.Resolve;
		Add_lilToonSceneDepthWritebackPass(GraphBuilder, View, ResolveResources);
	}
	State->PreTranslucencyCompositeViews.Add(&View);
	State->CompositeResources.Remove(&View);
}

void FlilToonSceneViewExtension::RegisterlilToonPasses(FRDGBuilder& GraphBuilder, const FSceneView& View,
	FRDGTextureRef SceneColor, FRDGTextureRef SceneDepth, FRDGTextureRef SceneDepthTarget, FRDGTextureRef SceneVelocity)
{
	if (!ShouldRender_lilToonView(View))
	{
		return;
	}
	if (!View.bIsViewInfo)
	{
		return;
	}

	auto& ViewResourcesByKey = GraphBuilder.Blackboard.GetOrCreate<FlilToonGraphViewResources>().CompositeResources;
	const uint32 FrameNumber = View.Family ? View.Family->FrameNumber : MAX_uint32;

	RDG_EVENT_SCOPE(GraphBuilder, "lilToon View Resources");

	if (!SceneColor)
	{
		return;
	}

	const FViewInfo& ViewInfo = static_cast<const FViewInfo&>(View);
	const FlilToonViewRenderContext* RenderContext =
		CreatelilToonViewRenderContext(GraphBuilder, ViewInfo);
	if (!RenderContext)
	{
		ViewResourcesByKey.Remove(&View);
		return;
	}
	if (!RenderContext->HasAnyPass())
	{
		// Empty views can reach both the pre-translucency delegate and PrePostProcess:
		// they have no color composite to mark PreTranslucencyCompositeViews.
		// Keep the already-generated export so this view allocates only one R8 target.
		if (GraphBuilder.Blackboard.GetOrCreate<FlilToonGraphViewResources>().ShadowAttenuationOutputs.Contains(&View)) return;
		FlilToonViewResources ExportResources;
		ExportResources.SceneDepth = SceneDepth;
		ExportResources.SceneViewRect = ViewInfo.ViewRect;
		AddlilToonShadowAttenuationPasses(GraphBuilder, ViewInfo, ExportResources, *RenderContext);
		return;
	}
	const FlilToonRendererSettingsSnapshot& Settings = GetlilToonRendererSettingsSnapshot_RenderThread();
	const FlilToonSceneShadowBackendDecision& BackendDecision =
		GetlilToonSceneShadowBackendDecision(*RenderContext);
	if (BackendDecision.bUsedExplicitFallback)
	{
		const uint32 StableViewKey = View.GetViewKey() != 0 ? View.GetViewKey() : PointerHash(&View);
		if (lilToon::Renderer::Internal::MarkFallbackWarningView(
			WarnedRayTracingFallbackViewFrames,
			StableViewKey,
			FrameNumber))
		{
			UE_LOG(
				LoglilToonSceneShadow,
				Warning,
				TEXT("RayTracedSoft scene shadow is unavailable for view %u; using the explicitly configured ScreenSpace fallback."),
				StableViewKey);
		}
	}
	const FlilToonResolutionInfo ResolutionInfo = Get_lilToonResolutionInfo(ViewInfo);
	const uint8 MSAASampleCount = GetlilToonMSAASampleCount(View.GetFeatureLevel());
	FRDGTextureDesc ColorDesc = FRDGTextureDesc::Create2D(
		ResolutionInfo.TextureExtent,
		PF_FloatRGBA,
		FClearValueBinding::Transparent,
		TexCreate_RenderTargetable | TexCreate_ShaderResource);

	FlilToonViewResources Resources;
	Resources.bTemporalIntegration = ResolvelilToonTemporalIntegration(ViewInfo, SceneVelocity, *RenderContext);
	const auto& Reference = GetlilToonReferenceEnvironment(*RenderContext);
	Resources.bReferenceTarget = Reference.bEnabled && Reference.bUseBackground;
	Resources.bReferenceGamma = Reference.ColorSpace == ElilToonSourceUnityColorSpace::Gamma;
	Resources.SceneColor = SceneColor;
	Resources.GemSceneColor = ViewInfo.GetSceneTextures().Color.Resolve;
	Resources.SceneViewRect = ViewInfo.ViewRect;
	Resources.lilTextureExtent = ResolutionInfo.TextureExtent;
	Resources.lilViewRect = ResolutionInfo.ViewRect;
	const uint32 DebugView = Settings.GetDebugViewValue();
	const bool bCreateDebugTargets = Settings.ShouldWriteDebugOutputs(View.GetFeatureLevel());
	// R is diagnostic raster coverage; G retains Gem PRE background erasure.
	const bool bHasGem = NeedslilToonGemCoverageResource(*RenderContext);
	const bool bHasAlphaToCoverage = MSAASampleCount > 1u && RenderContext->ResolvedMeshes.ContainsByPredicate(
		[](const FlilToonResolvedViewMesh& Mesh) { return Mesh.Mesh.RenderParameters->bAlphaToMask || Mesh.Mesh.RenderParameters->bOutlineAlphaToMask; });
	const bool bCreateStencilMask =
		bHasGem || bHasAlphaToCoverage || Resources.bReferenceTarget || bCreateDebugTargets ||
		DebugView == static_cast<uint32>(ElilToonDebugView::AdditionalLights) ||
		DebugView == static_cast<uint32>(ElilToonDebugView::CompositeMask);
	FRDGTextureDesc WorkingColorDesc = ColorDesc;
	// Keep source-space accumulation precise before the single output conversion.
	// In particular, repeated half rounding in Gamma amplifies HDR errors.
	if (Resources.bReferenceTarget) WorkingColorDesc.Format = PF_A32B32G32R32F;
	Resources.lilColorMSAA = Create_lilToonTextureMSAA(
		GraphBuilder,
		WorkingColorDesc,
		MSAASampleCount,
		TEXT("lilToon.ColorMSAA"),
		TEXT("lilToon.Color"));
	Resources.lilColor = Resources.lilColorMSAA.Resolve;
	AddClearRenderTargetPass(GraphBuilder, Resources.lilColorMSAA.Target, Resources.bReferenceTarget ? Reference.Background : FLinearColor::Transparent);

	if (bCreateDebugTargets)
	{
		FRDGTextureDesc NormalDesc = ColorDesc;
		NormalDesc.ClearValue = FClearValueBinding(FLinearColor(0.5f, 0.5f, 1.0f, 0.0f));
		Resources.lilNormalMSAA = Create_lilToonTextureMSAA(
			GraphBuilder,
			NormalDesc,
			MSAASampleCount,
			TEXT("lilToon.NormalMSAA"),
			TEXT("lilToon.Normal"));
		Resources.lilNormal = Resources.lilNormalMSAA.Resolve;
		AddClearRenderTargetPass(GraphBuilder, Resources.lilNormalMSAA.Target, FLinearColor(0.5f, 0.5f, 1.0f, 0.0f));

		FRDGTextureDesc LightingDebugDesc = ColorDesc;
		LightingDebugDesc.ClearValue = FClearValueBinding::Transparent;
		Resources.lilLightingDebugMSAA = Create_lilToonTextureMSAA(
			GraphBuilder,
			LightingDebugDesc,
			MSAASampleCount,
			TEXT("lilToon.LightingDebugMSAA"),
			TEXT("lilToon.LightingDebug"));
		Resources.lilLightingDebug = Resources.lilLightingDebugMSAA.Resolve;
		AddClearRenderTargetPass(GraphBuilder, Resources.lilLightingDebugMSAA.Target, FLinearColor::Transparent);

		FRDGTextureDesc FeatureDebugDesc = ColorDesc;
		FeatureDebugDesc.ClearValue = FClearValueBinding::Transparent;
		Resources.lilFeatureDebug0MSAA = Create_lilToonTextureMSAA(
			GraphBuilder,
			FeatureDebugDesc,
			MSAASampleCount,
			TEXT("lilToon.FeatureDebug0MSAA"),
			TEXT("lilToon.FeatureDebug0"));
		Resources.lilFeatureDebug0 = Resources.lilFeatureDebug0MSAA.Resolve;
		AddClearRenderTargetPass(GraphBuilder, Resources.lilFeatureDebug0MSAA.Target, FLinearColor::Transparent);
		Resources.lilFeatureDebug1MSAA = Create_lilToonTextureMSAA(
			GraphBuilder,
			FeatureDebugDesc,
			MSAASampleCount,
			TEXT("lilToon.FeatureDebug1MSAA"),
			TEXT("lilToon.FeatureDebug1"));
		Resources.lilFeatureDebug1 = Resources.lilFeatureDebug1MSAA.Resolve;
		AddClearRenderTargetPass(GraphBuilder, Resources.lilFeatureDebug1MSAA.Target, FLinearColor::Transparent);
		Resources.lilFeatureDebug2MSAA = Create_lilToonTextureMSAA(
			GraphBuilder,
			FeatureDebugDesc,
			MSAASampleCount,
			TEXT("lilToon.FeatureDebug2MSAA"),
			TEXT("lilToon.FeatureDebug2"));
		Resources.lilFeatureDebug2 = Resources.lilFeatureDebug2MSAA.Resolve;
		AddClearRenderTargetPass(GraphBuilder, Resources.lilFeatureDebug2MSAA.Target, FLinearColor::Transparent);
		Resources.lilBaseColorDebugMSAA = Create_lilToonTextureMSAA(
			GraphBuilder,
			FeatureDebugDesc,
			MSAASampleCount,
			TEXT("lilToon.BaseColorDebugMSAA"),
			TEXT("lilToon.BaseColorDebug"));
		Resources.lilBaseColorDebug = Resources.lilBaseColorDebugMSAA.Resolve;
		AddClearRenderTargetPass(GraphBuilder, Resources.lilBaseColorDebugMSAA.Target, FLinearColor::Transparent);
	}

	if (bCreateStencilMask)
	{
		FRDGTextureDesc MaskDesc = FRDGTextureDesc::Create2D(
			ResolutionInfo.TextureExtent,
			PF_R8G8,
			FClearValueBinding::Black,
			TexCreate_RenderTargetable | TexCreate_ShaderResource);
		Resources.lilStencilMaskMSAA = Create_lilToonTextureMSAA(
			GraphBuilder,
			MaskDesc,
			MSAASampleCount,
			TEXT("lilToon.StencilMaskMSAA"),
			TEXT("lilToon.StencilMask"));
		Resources.lilStencilMask = Resources.lilStencilMaskMSAA.Resolve;
		AddClearRenderTargetPass(GraphBuilder, Resources.lilStencilMaskMSAA.Target, FLinearColor::Black);
	}

	FRDGTextureRef SourceDepthTexture = SceneDepth;
	if (SourceDepthTexture)
	{
		Resources.SceneDepth = SourceDepthTexture;
		Resources.SceneDepthTarget = SceneDepthTarget;

		// Shared with the early scene depth candidate so both can use one pooled texture.
		const FRDGTextureDesc DepthDesc =
			GetlilToonDepthTargetDesc(SourceDepthTexture->Desc, ResolutionInfo.TextureExtent, 1);
		Resources.lilDepthMSAA = Create_lilToonDepthTextureMSAA(
			GraphBuilder,
			DepthDesc,
			MSAASampleCount,
			MSAASampleCount > 1 ? TEXT("lilToon.DepthMSAA") : TEXT("lilToon.Depth"));

		if (Settings.bCopySceneDepthTolilDepth)
		{
			Add_lilToonDepthCopyPass(
				GraphBuilder,
				ViewInfo,
				Resources,
				SourceDepthTexture,
				Resources.lilDepthMSAA.Target);
			Resources.lilDepth = MSAASampleCount > 1 ? SourceDepthTexture : Resources.lilDepthMSAA.Target;
		}
		else
		{
			AddClearDepthStencilPass(
				GraphBuilder,
				Resources.lilDepthMSAA.Target,
				true,
				0.0f,
				true,
				0);
			Resources.lilDepth = MSAASampleCount > 1 ? SourceDepthTexture : Resources.lilDepthMSAA.Target;
		}

		if (NeedslilToonFakeShadowReceiverDepthResource(*RenderContext))
		{
			Resources.lilFakeShadowReceiverDepthMSAA = Create_lilToonDepthTextureMSAA(
				GraphBuilder,
				DepthDesc,
				MSAASampleCount,
				MSAASampleCount > 1
					? TEXT("lilToon.FakeShadowReceiverDepthMSAA")
					: TEXT("lilToon.FakeShadowReceiverDepth"));
			if (Settings.bCopySceneDepthTolilDepth)
			{
				Add_lilToonDepthCopyPass(
					GraphBuilder,
					ViewInfo,
					Resources,
					SourceDepthTexture,
					Resources.lilFakeShadowReceiverDepthMSAA.Target);
			}
			else
			{
				AddClearDepthStencilPass(
					GraphBuilder,
					Resources.lilFakeShadowReceiverDepthMSAA.Target,
					true,
					0.0f,
					true,
					0);
			}
			Resources.lilFakeShadowReceiverDepth =
				Resources.lilFakeShadowReceiverDepthMSAA.Target;
			Resources.lilQueueLocalDepthScratchMSAA = Create_lilToonDepthTextureMSAA(
				GraphBuilder,
				DepthDesc,
				MSAASampleCount,
				MSAASampleCount > 1
					? TEXT("lilToon.QueueLocalDepthScratchMSAA")
					: TEXT("lilToon.QueueLocalDepthScratch"));
			// The depth backup copy deliberately leaves stencil untouched. Seed both
			// planes so the following HTile resummarize can load a defined stencil plane.
			AddClearDepthStencilPass(
				GraphBuilder,
				Resources.lilQueueLocalDepthScratchMSAA.Target,
				true,
				0.0f,
				true,
				0);
		}

		if (NeedslilToonSceneShadowDepthResource(*RenderContext))
		{
			Resources.lilSceneShadowDepthMSAA = Create_lilToonDepthTextureMSAA(
				GraphBuilder,
				DepthDesc,
				1,
				TEXT("lilToon.SceneShadowDepth"));
			Add_lilToonDepthCopyPass(
				GraphBuilder,
				ViewInfo,
				Resources,
				SourceDepthTexture,
				Resources.lilSceneShadowDepthMSAA.Target);
			Resources.lilSceneShadowDepth = Resources.lilSceneShadowDepthMSAA.Target;
		}

		if (NeedslilToonReceiverPrepassResources(*RenderContext))
		{
			Resources.lilShadowReceiverDepthMSAA = Create_lilToonDepthTextureMSAA(
				GraphBuilder,
				DepthDesc,
				1,
				TEXT("lilToon.RayTracedShadow.ReceiverDepth"));
			// SceneDepth uses the main view's temporal jitter, while the dedicated
			// receiver pass and ray reconstruction use lilToon's unjittered view.
			// Clear to the texture's optimized far plane and let only the matching
			// unjittered receiver prepass write this depth target.
			AddClearDepthStencilPass(
				GraphBuilder,
				Resources.lilShadowReceiverDepthMSAA.Target);
			Resources.lilShadowReceiverDepth = Resources.lilShadowReceiverDepthMSAA.Target;

			const FRDGTextureDesc ReceiverNormalDesc = FRDGTextureDesc::Create2D(
				ResolutionInfo.TextureExtent,
				PF_G16R16F,
				FClearValueBinding::Black,
				TexCreate_RenderTargetable | TexCreate_ShaderResource);
			Resources.lilShadowReceiverNormal = GraphBuilder.CreateTexture(
				ReceiverNormalDesc,
				TEXT("lilToon.RayTracedShadow.ReceiverNormal"));
			AddClearRenderTargetPass(GraphBuilder, Resources.lilShadowReceiverNormal, FLinearColor::Black);

			const FRDGTextureDesc ReceiverMaskDesc = FRDGTextureDesc::Create2D(
				ResolutionInfo.TextureExtent,
				PF_R8_UINT,
				FClearValueBinding::Black,
				TexCreate_RenderTargetable | TexCreate_ShaderResource);
			Resources.lilShadowReceiverMask = GraphBuilder.CreateTexture(
				ReceiverMaskDesc,
				TEXT("lilToon.RayTracedShadow.ReceiverCoverageAndLightingChannels"));
			AddClearRenderTargetPass(GraphBuilder, Resources.lilShadowReceiverMask, FLinearColor::Black);
		}
	}

	Resources.AmbientOcclusion = ResolvelilToonAmbientOcclusion(GraphBuilder, ViewInfo, Resources, *RenderContext);
	if (Resources.AmbientOcclusion.IsEnabled() && Resources.AmbientOcclusion.bRayTracedFallback)
	{
		const uint32 StableViewKey = View.GetViewKey() != 0 ? View.GetViewKey() : PointerHash(&View);
		if (lilToon::Renderer::Internal::MarkFallbackWarningView(
			WarnedRayTracedAmbientOcclusionFallbackViewFrames,
			StableViewKey,
			FrameNumber))
		{
			UE_LOG(
				LoglilToonAmbientOcclusion,
				Warning,
				TEXT("Ray Traced ambient occlusion is unavailable for view %u; using Visibility Bitmask."),
				StableViewKey);
		}
	}
	AddlilToonRenderPasses(GraphBuilder, View, Resources, *RenderContext);
	AddlilToonTemporalPasses(GraphBuilder, ViewInfo, Resources, *RenderContext, SceneVelocity);
	AddlilToonShadowAttenuationPasses(GraphBuilder, ViewInfo, Resources, *RenderContext);
	if (bHasGem || bHasAlphaToCoverage || Resources.bReferenceTarget) AddlilToonGemCoverageResolvePass(GraphBuilder, ViewInfo, Resources);
	// Unity Gamma averages MSAA samples in the working color space before output conversion.
	if (Resources.bReferenceTarget && Resources.bReferenceGamma) AddlilToonGemColorSpacePass(GraphBuilder, ViewInfo, Resources, false, true);

	const ElilToonCompositeLocation CompositeLocation = Settings.CompositeLocation;
	if (!IslilToonUserSceneTextureExportOnly(View) && IslilToonSceneIntegratedCompositeLocation(CompositeLocation))
	{
		Add_lilToonSceneDepthWritebackPass(GraphBuilder, static_cast<const FViewInfo&>(View), Resources);
	}

	if (ShouldExportlilToonUserSceneTexture(View))
	{
		GraphBuilder.Blackboard.GetOrCreate<FlilToonGraphViewResources>().UserSceneTextureSources.Add(
			&View, FScreenPassTexture(Resources.lilColor, Resources.lilViewRect));
	}
	if (!IslilToonUserSceneTextureExportOnly(View)) ViewResourcesByKey.Add(&View, Resources);
}

FScreenPassTexture FlilToonSceneViewExtension::ExportUserSceneTexture_RenderThread(
	FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessMaterialInputs& Inputs)
{
	auto& Sources = GraphBuilder.Blackboard.GetOrCreate<FlilToonGraphViewResources>().UserSceneTextureSources;
	const FScreenPassTexture* Source = Sources.Find(&View);
	AddlilToonUserSceneTexturePass(GraphBuilder, View, Source ? *Source : FScreenPassTexture());
	Sources.Remove(&View);
	auto& Attenuation = GraphBuilder.Blackboard.GetOrCreate<FlilToonGraphViewResources>().ShadowAttenuationOutputs;
	if (FRDGTextureRef* Texture = Attenuation.Find(&View))
	{
		RegisterlilToonUserSceneTexture(static_cast<const FViewInfo&>(View), *Texture, TEXT("lilToonMainLightAttenuation"), true);
		Attenuation.Remove(&View);
	}
	return Inputs.ReturnUntouchedSceneColorForPostProcessing(GraphBuilder);
}

FScreenPassTexture FlilToonSceneViewExtension::PostProcessPass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessMaterialInputs& Inputs)
{
	if (!ShouldRender_lilToonView(View))
	{
		return Inputs.ReturnUntouchedSceneColorForPostProcessing(GraphBuilder);
	}

	auto& ViewResourcesByKey = GraphBuilder.Blackboard.GetOrCreate<FlilToonGraphViewResources>().CompositeResources;
	const FSceneView* ViewResourceKey = &View;
	const FlilToonViewResources* ViewResources = ViewResourcesByKey.Find(ViewResourceKey);
	if (!ViewResources || !ViewResources->lilColor)
	{
		return Inputs.ReturnUntouchedSceneColorForPostProcessing(GraphBuilder);
	}

	const FlilToonRendererSettingsSnapshot& Settings = GetlilToonRendererSettingsSnapshot_RenderThread();
	const ElilToonCompositeLocation CompositeLocation = Settings.CompositeLocation;
	FScreenPassTexture Output = AddlilToonCompositePass(GraphBuilder, View, Inputs, CompositeLocation, ViewResources);
	ViewResourcesByKey.Remove(ViewResourceKey);
	return Output;
}

ISceneViewExtension::EPostProcessingPass FlilToonSceneViewExtension::GetPostProcessingPassForLocation(ElilToonCompositeLocation CompositeLocation) const
{
	switch (CompositeLocation)
	{
	case ElilToonCompositeLocation::SceneIntegrated:
		return EPostProcessingPass::BeforeDOF;
	case ElilToonCompositeLocation::ReferenceColor:
	default:
		return EPostProcessingPass::Tonemap;
	}
}
