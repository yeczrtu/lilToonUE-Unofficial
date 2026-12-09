#include "lilToonUserSceneTexture.h"
#include "lilToonCompositePass.h"

#include "GlobalShader.h"
#include "PixelShaderUtils.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderUtils.h"
#include "SceneRendering.h"
#include "SceneTextures.h"
#include "ShaderParameterStruct.h"
#include "lilToonRendererSettingsSnapshot.h"

namespace
{
bool SupportsExport(const FSceneView& View)
{
#if PLATFORM_WINDOWS
	return View.bIsViewInfo && View.Family && View.Family->EngineShowFlags.PostProcessing &&
		!View.Family->EngineShowFlags.PathTracing && !View.Family->EngineShowFlags.StereoRendering &&
		!IsMobilePlatform(View.GetShaderPlatform()) && View.GetFeatureLevel() >= ERHIFeatureLevel::SM5 &&
		View.UnconstrainedViewRect.Width() > 0 && View.UnconstrainedViewRect.Height() > 0;
#else
	return false;
#endif
}

}

/** UE 5.8's allocation helper is not exported and inherits scene color's format.
 * Register the existing target directly (RGBA16F color or R8 attenuation), with
 * per-view ownership. Older entries are retained for engine debug events.
 */

void RegisterlilToonUserSceneTexture(const FViewInfo& View, FRDGTextureRef Texture, FName Name, bool bOptionalOutput)
{
	const FSceneTextures& SceneTextures = View.GetSceneTextures();
	auto& Textures = SceneTextures.UserSceneTextures.FindOrAdd(Name);
	const int32 ViewIndex = View.Family->Views.IndexOfByKey(&View);
	FTransientUserSceneTexture Entry{};
	Entry.Texture = Texture;
	Entry.ResolutionDivisor = FIntPoint(1, 1);
	Entry.AllocationOrder = static_cast<uint16>(Textures.Num());
	// This bit is only UE's unused-output diagnostic, not an RDG dependency.
	// An optional export must not enable the automatic debug overlay on normal color.
	Entry.bUsed = bOptionalOutput;
	Entry.ViewMask = ViewIndex >= 0 && ViewIndex < 32 ? (1u << ViewIndex) : 0u;
	Textures.Insert(Entry, 0);
#if !UE_BUILD_SHIPPING
	SceneTextures.UserSceneTextureEvents.Add({EUserSceneTextureEvent::Output, Name,
		Entry.AllocationOrder, static_cast<uint16>(FMath::Max(0, ViewIndex)), nullptr, Texture->Desc.Extent});
#endif
}

class FlilToonUserSceneTexturePS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonUserSceneTexturePS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonUserSceneTexturePS, FGlobalShader);
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER(FScreenTransform, SvPositionToSourceUV)
		SHADER_PARAMETER(uint32, DisplaySRGB)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SourceColor)
		SHADER_PARAMETER_SAMPLER(SamplerState, SourceSampler)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return !IsMobilePlatform(Parameters.Platform) &&
			IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}
};

IMPLEMENT_GLOBAL_SHADER(FlilToonUserSceneTexturePS,
	"/Plugin/lilToonUE/Private/lilToonUserSceneTexture.usf", "MainPS", SF_Pixel);

bool ShouldExportlilToonShadowAttenuation(const FSceneView& View)
{
	const auto& Settings = GetlilToonRendererSettingsSnapshot_RenderThread();
	return Settings.SceneShadowMode == ElilToonSceneShadowMode::ShadowMap &&
		Settings.ShadowAttenuationExportMode != ElilToonShadowAttenuationExportMode::Disabled && SupportsExport(View);
}

bool ShouldExportlilToonUserSceneTexture(const FSceneView& View)
{
	return GetlilToonRendererSettingsSnapshot_RenderThread().UserSceneTextureMode !=
		ElilToonUserSceneTextureMode::Disabled && SupportsExport(View);
}

bool IslilToonUserSceneTextureExportOnly(const FSceneView& View)
{
	return GetlilToonRendererSettingsSnapshot_RenderThread().UserSceneTextureMode ==
		ElilToonUserSceneTextureMode::ExportOnly && SupportsExport(View);
}

void AddlilToonUserSceneTexturePass(FRDGBuilder& GraphBuilder, const FSceneView& View, FScreenPassTexture Source)
{
	if (!ShouldExportlilToonUserSceneTexture(View)) return;
	const FIntPoint Extent = View.UnconstrainedViewRect.Size();
	const FIntRect OutputRect(FIntPoint::ZeroValue, Extent);
	FRDGTextureRef Output = GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(
		Extent, PF_FloatRGBA, FClearValueBinding::Transparent,
		TexCreate_RenderTargetable | TexCreate_ShaderResource), TEXT("UST.lilToonColor"));
	if (Source.IsValid())
	{
		const FScreenPassTextureViewport SourceViewport(Source);
		const FScreenPassTextureViewport OutputViewport(Output, OutputRect);
		auto* Parameters = GraphBuilder.AllocParameters<FlilToonUserSceneTexturePS::FParameters>();
		Parameters->View = View.ViewUniformBuffer;
		Parameters->SvPositionToSourceUV =
			FScreenTransform::ChangeTextureBasisFromTo(OutputViewport, FScreenTransform::ETextureBasis::TexelPosition, FScreenTransform::ETextureBasis::ViewportUV) *
			FScreenTransform::ChangeTextureBasisFromTo(SourceViewport, FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
		Parameters->DisplaySRGB = GetlilToonRendererSettingsSnapshot_RenderThread().UserSceneTextureColorMode ==
			ElilToonUserSceneTextureColorMode::DisplaySRGB ? 1u : 0u;
		Parameters->SourceColor = Source.Texture;
		Parameters->SourceSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		Parameters->RenderTargets[0] = FRenderTargetBinding(Output, ERenderTargetLoadAction::ENoAction);
		TShaderMapRef<FlilToonUserSceneTexturePS> Shader(GetGlobalShaderMap(View.GetFeatureLevel()));
		FPixelShaderUtils::AddFullscreenPass(GraphBuilder, GetGlobalShaderMap(View.GetFeatureLevel()),
			RDG_EVENT_NAME("lilToonUserSceneTexture %dx%d", Extent.X, Extent.Y), Shader, Parameters, OutputRect);
	}
	else
	{
		AddClearRenderTargetPass(GraphBuilder, Output, FLinearColor::Transparent);
	}
	RegisterlilToonUserSceneTexture(static_cast<const FViewInfo&>(View), Output, TEXT("lilToonColor"));
}
