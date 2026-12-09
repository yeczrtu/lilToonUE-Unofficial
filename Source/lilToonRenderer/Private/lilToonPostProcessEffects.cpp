#include "lilToonPostProcessEffects.h"

#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "PixelShaderUtils.h"
#include "PostProcess/PostProcessWeightedSampleSum.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneRendering.h"
#include "ShaderParameterStruct.h"
#include "SystemTextures.h"
#include "lilToonCompositePass.h"
#include "lilToonFilmLUT.h"
#include "lilToonLookLUT.h"
#include "lilToonPlatformSupport.h"
#include "lilToonPostProcessVolume.h"

namespace
{
TAutoConsoleVariable<int32> CVarlilToonPara(
	TEXT("r.lilToon.PostProcess.Para"),
	1,
	TEXT("Applies the paras of lilToon Post Process Volumes to lilToon pixels.\n")
	TEXT(" 0: Off (the composite runs without para, as if no volume overrode it).\n")
	TEXT(" 1: On (default)."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<int32> CVarlilToonGlow(
	TEXT("r.lilToon.PostProcess.Glow"),
	1,
	TEXT("Applies the glow of lilToon Post Process Volumes.\n")
	TEXT(" 0: Off (no glow pass runs, as if no volume overrode it).\n")
	TEXT(" 1: On (default)."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<int32> CVarlilToonLightWrap(
	TEXT("r.lilToon.PostProcess.LightWrap"),
	1,
	TEXT("Applies the light wrap of lilToon Post Process Volumes to lilToon pixels.\n")
	TEXT(" 0: Off (as if no volume overrode it).\n")
	TEXT(" 1: On (default)."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<int32> CVarlilToonDiffusion(
	TEXT("r.lilToon.PostProcess.Diffusion"),
	1,
	TEXT("Applies the diffusion of lilToon Post Process Volumes.\n")
	TEXT(" 0: Off (no diffusion pass runs, as if no volume overrode it).\n")
	TEXT(" 1: On (default)."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<int32> CVarlilToonColorCast(
	TEXT("r.lilToon.PostProcess.ColorCast"),
	1,
	TEXT("Applies the color cast of lilToon Post Process Volumes to lilToon pixels.\n")
	TEXT(" 0: Off (as if no volume overrode it).\n")
	TEXT(" 1: On (default)."),
	ECVF_RenderThreadSafe);

// Glow: blurs whose radii double from the widest one's 1/32, each on the downsample level that keeps its radius
// within MaxGlowStageRadius texels. Level 1 is half the view.
constexpr int32 NumGlowBlurs = 6;
constexpr int32 MaxGlowLevel = 6;
constexpr float MaxGlowStageRadius = 16.0f;
// Light wrap and color cast: the background is downsampled to 1x1 (the average of the whole view) at most.
constexpr int32 MaxBackgroundLevel = 16;

class FlilToonParaBoundsCS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonParaBoundsCS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonParaBoundsCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilColorTexture)
		SHADER_PARAMETER(FUintVector4, BoundsViewRect)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWParaBounds)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return lilToon::Platform::SupportsDedicatedRendering(Parameters.Platform);
	}
};

IMPLEMENT_GLOBAL_SHADER(FlilToonParaBoundsCS, "/Plugin/lilToonUE/Private/lilToonParaBounds.usf", "MainCS", SF_Compute);

class FlilToonGlowPrefilterPS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonGlowPrefilterPS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonGlowPrefilterPS, FGlobalShader);

	// The glow comes from the graded lilToon color with its color cast and paras, like the composite shows it.
	class FColorGradingDim : SHADER_PERMUTATION_BOOL("LIL_COLOR_GRADING");
	class FParaDim : SHADER_PERMUTATION_BOOL("LIL_PARA");
	class FBackgroundDim : SHADER_PERMUTATION_BOOL("LIL_BACKGROUND");
	using FPermutationDomain = TShaderPermutationDomain<FColorGradingDim, FParaDim, FBackgroundDim>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilColorTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, lilColorSampler)
		SHADER_PARAMETER(FScreenTransform, SvPositionToLilTextureUV)
		SHADER_PARAMETER(FVector4f, GlowLilUVClamp)
		SHADER_PARAMETER(FVector2f, GlowTapOffset)
		SHADER_PARAMETER(float, GlowInputScale)
		SHADER_PARAMETER(float, GlowThreshold)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLilTonemapCompParameters, TonemapComp)
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonFilmLUTParameters, FilmLUT)
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonFilmInverseLUTParameters, FilmInverseLUT)
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonLookWhiteParameters, LookWhite)
		SHADER_PARAMETER(float, FilmSlope)
		SHADER_PARAMETER(float, FilmToe)
		SHADER_PARAMETER(float, FilmShoulder)
		SHADER_PARAMETER(float, FilmBlackClip)
		SHADER_PARAMETER(float, FilmWhiteClip)
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonColorGradingParameters, ColorGrading)
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonParaParameters, Para)
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonBackgroundParameters, Background)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return lilToon::Platform::SupportsDedicatedRendering(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("GLOW_PREFILTER"), 1);
	}
};

IMPLEMENT_GLOBAL_SHADER(FlilToonGlowPrefilterPS, "/Plugin/lilToonUE/Private/lilToonGlow.usf", "PrefilterPS", SF_Pixel);

class FlilToonBackgroundPrefilterPS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonBackgroundPrefilterPS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonBackgroundPrefilterPS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, SceneColorTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, SceneColorSampler)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilColorTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, lilColorSampler)
		SHADER_PARAMETER(FScreenTransform, SvPositionToSceneUV)
		SHADER_PARAMETER(FScreenTransform, SvPositionToLilUV)
		SHADER_PARAMETER(FVector4f, SceneUVClamp)
		SHADER_PARAMETER(FVector4f, LilUVClamp)
		SHADER_PARAMETER(FVector2f, SceneTapOffset)
		SHADER_PARAMETER(FVector2f, LilTapOffset)
		SHADER_PARAMETER(uint32, bSceneColorSRGB)
		SHADER_PARAMETER(float, BackgroundExposureScale)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return lilToon::Platform::SupportsDedicatedRendering(Parameters.Platform);
	}
};

IMPLEMENT_GLOBAL_SHADER(FlilToonBackgroundPrefilterPS, "/Plugin/lilToonUE/Private/lilToonBackground.usf", "PrefilterPS", SF_Pixel);

class FlilToonGlowDownsamplePS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonGlowDownsamplePS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonGlowDownsamplePS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, GlowInputTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, GlowInputSampler)
		SHADER_PARAMETER(FVector2f, GlowInputTexelSize)
		SHADER_PARAMETER(FVector2f, GlowOutputTexelSize)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return lilToon::Platform::SupportsDedicatedRendering(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.SetDefine(TEXT("GLOW_DOWNSAMPLE"), 1);
	}
};

IMPLEMENT_GLOBAL_SHADER(FlilToonGlowDownsamplePS, "/Plugin/lilToonUE/Private/lilToonGlow.usf", "DownsamplePS", SF_Pixel);

// A para changes the color when either end is not fully transparent.
bool IslilToonParaActive(const FlilToonParaViewData& Para)
{
	constexpr float Tolerance = 1.0e-6f;
	return Para.StartColor.A > Tolerance || Para.EndColor.A > Tolerance;
}

uint32 PacklilToonParaMode(const FlilToonParaViewData& Para)
{
	return static_cast<uint32>(Para.Shape) |
		(static_cast<uint32>(Para.Space) << 2u) |
		(static_cast<uint32>(Para.BlendMode) << 4u);
}

FVector4f ToVector4f(const FLinearColor& Color)
{
	return FVector4f(Color.R, Color.G, Color.B, Color.A);
}

// The rectangle around the covered lilToon texels, kept on the GPU for lilToonPostProcessColor.ush.
FRDGBufferRef AddlilToonParaBoundsPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, FRDGTextureRef lilColor, const FIntRect& lilViewRect)
{
	FRDGBufferRef Bounds = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), 4), TEXT("lilToon.ParaBounds"));
	FRDGBufferUAVRef BoundsUAV = GraphBuilder.CreateUAV(Bounds, PF_R32_UINT);
	AddClearUAVPass(GraphBuilder, BoundsUAV, 0xFFFFFFFFu);

	auto* Parameters = GraphBuilder.AllocParameters<FlilToonParaBoundsCS::FParameters>();
	Parameters->lilColorTexture = lilColor;
	Parameters->BoundsViewRect = FUintVector4(
		static_cast<uint32>(lilViewRect.Min.X), static_cast<uint32>(lilViewRect.Min.Y),
		static_cast<uint32>(lilViewRect.Max.X), static_cast<uint32>(lilViewRect.Max.Y));
	Parameters->RWParaBounds = BoundsUAV;
	TShaderMapRef<FlilToonParaBoundsCS> Shader(GetGlobalShaderMap(View.GetFeatureLevel()));
	FComputeShaderUtils::AddPass(
		GraphBuilder,
		RDG_EVENT_NAME("lilToonParaBounds %dx%d", lilViewRect.Width(), lilViewRect.Height()),
		Shader,
		Parameters,
		FComputeShaderUtils::GetGroupCount(lilViewRect.Size(), 8));
	return Bounds;
}

// Returns the slots that change the color (bit mask) and fills the composite's para parameters.
uint32 SetlilToonParaParameters(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonPostProcessViewData& Data,
	const FlilToonPostProcessEffectsInputs& Inputs,
	FlilToonParaParameters& OutParameters)
{
	using namespace lilToon::PostProcess;
	uint32 ActiveMask = 0;
	bool bNeedsBounds = false;
	uint32 Modes[NumParaSlots] = {};
	for (int32 Slot = 0; Slot < NumParaSlots; ++Slot)
	{
		const FlilToonParaViewData& Para = Data.Para[Slot];
		OutParameters.ParaPoints[Slot] = FVector4f(Para.StartPoint.X, Para.StartPoint.Y, Para.EndPoint.X, Para.EndPoint.Y);
		OutParameters.ParaStartColors[Slot] = ToVector4f(Para.StartColor);
		OutParameters.ParaEndColors[Slot] = ToVector4f(Para.EndColor);
		Modes[Slot] = PacklilToonParaMode(Para);
		if (IslilToonParaActive(Para))
		{
			ActiveMask |= 1u << Slot;
			bNeedsBounds |= Para.Space == ElilToonParaSpace::lilToonBounds;
		}
	}
	static_assert(NumParaSlots == 2, "ParaModes packs two slots");
	OutParameters.ParaModes = FUintVector4(Modes[0], Modes[1], ActiveMask, 0u);
	OutParameters.ParaLilViewRect = FVector4f(
		static_cast<float>(Inputs.lilViewRect.Min.X), static_cast<float>(Inputs.lilViewRect.Min.Y),
		static_cast<float>(Inputs.lilViewRect.Width()), static_cast<float>(Inputs.lilViewRect.Height()));
	OutParameters.ParaLilTextureSize = FVector2f(Inputs.lilColor->Desc.Extent);
	OutParameters.ParaExposureScale = Inputs.ExposureScale;
	if (ActiveMask == 0u)
	{
		return 0u;
	}
	FRDGBufferRef Bounds = bNeedsBounds
		? AddlilToonParaBoundsPass(GraphBuilder, View, Inputs.lilColor, Inputs.lilViewRect)
		: GSystemTextures.GetDefaultBuffer(GraphBuilder, sizeof(uint32));
	OutParameters.ParaBounds = GraphBuilder.CreateSRV(Bounds, PF_R32_UINT);
	return ActiveMask;
}

FScreenPassTexture CreatelilToonGlowTexture(FRDGBuilder& GraphBuilder, const FIntPoint& Size, const TCHAR* Name)
{
	const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(
		Size, PF_FloatRGBA, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_RenderTargetable);
	return FScreenPassTexture(GraphBuilder.CreateTexture(Desc, Name), FIntRect(FIntPoint::ZeroValue, Size));
}

FIntPoint GetlilToonGlowLevelSize(const FIntPoint& ViewSize, const int32 Level)
{
	return FIntPoint(
		FMath::Max(1, FMath::DivideAndRoundUp(ViewSize.X, 1 << Level)),
		FMath::Max(1, FMath::DivideAndRoundUp(ViewSize.Y, 1 << Level)));
}

// UV of a viewport's first and last texel centers in its texture, so taps stay inside the view.
FVector4f GetlilToonViewportUVClamp(const FScreenPassTextureViewport& Viewport)
{
	const FVector2f Extent(Viewport.Extent);
	return FVector4f(
		(static_cast<float>(Viewport.Rect.Min.X) + 0.5f) / Extent.X,
		(static_cast<float>(Viewport.Rect.Min.Y) + 0.5f) / Extent.Y,
		(static_cast<float>(Viewport.Rect.Max.X) - 0.5f) / Extent.X,
		(static_cast<float>(Viewport.Rect.Max.Y) - 0.5f) / Extent.Y);
}

// A quarter of an output texel of size OutputSize, in the texture UV of a viewport.
FVector2f GetlilToonQuarterTapOffset(const FScreenPassTextureViewport& Viewport, const FIntPoint& OutputSize)
{
	const FVector2f Extent(Viewport.Extent);
	return FVector2f(
		0.25f * static_cast<float>(Viewport.Rect.Width()) / (static_cast<float>(OutputSize.X) * Extent.X),
		0.25f * static_cast<float>(Viewport.Rect.Height()) / (static_cast<float>(OutputSize.Y) * Extent.Y));
}

// The downsample level that keeps the radius of a blur of Size (percent of the view width, a diameter like the engine's
// KernelSizePercent) within MaxGlowStageRadius texels.
int32 GetlilToonBlurLevel(const FIntPoint& ViewSize, const float Size, const int32 MaxLevel)
{
	const float Radius = static_cast<float>(ViewSize.X) * Size * 0.01f * 0.5f;
	return FMath::Clamp(FMath::CeilToInt(FMath::Log2(FMath::Max(Radius / MaxGlowStageRadius, 1.0e-6f))), 1, MaxLevel);
}

// The lilToon color above Threshold at half the view size, in exposed units: the glow's source, and with threshold 0 the
// diffusion's.
FScreenPassTexture AddlilToonGlowPrefilterPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const TCHAR* Name,
	const float Threshold,
	const FlilToonPostProcessEffectsInputs& Inputs,
	const FlilToonParaParameters& Para,
	const bool bPara,
	const FlilToonBackgroundParameters& Background,
	const bool bBackground,
	const FIntPoint& Size)
{
	const FScreenPassTexture Output = CreatelilToonGlowTexture(GraphBuilder, Size, TEXT("lilToon.GlowSource"));
	const FScreenPassTextureViewport OutputViewport(Output);
	const FScreenPassTextureViewport lilViewport(Inputs.lilColor, Inputs.lilViewRect);
	const FVector2f lilExtent(Inputs.lilColor->Desc.Extent);

	auto* Parameters = GraphBuilder.AllocParameters<FlilToonGlowPrefilterPS::FParameters>();
	Parameters->lilColorTexture = Inputs.lilColor;
	Parameters->lilColorSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	Parameters->SvPositionToLilTextureUV =
		FScreenTransform::ChangeTextureBasisFromTo(OutputViewport, FScreenTransform::ETextureBasis::TexelPosition, FScreenTransform::ETextureBasis::ViewportUV) *
		FScreenTransform::ChangeTextureBasisFromTo(lilViewport, FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
	Parameters->GlowLilUVClamp = FVector4f(
		(static_cast<float>(Inputs.lilViewRect.Min.X) + 0.5f) / lilExtent.X,
		(static_cast<float>(Inputs.lilViewRect.Min.Y) + 0.5f) / lilExtent.Y,
		(static_cast<float>(Inputs.lilViewRect.Max.X) - 0.5f) / lilExtent.X,
		(static_cast<float>(Inputs.lilViewRect.Max.Y) - 0.5f) / lilExtent.Y);
	// A quarter of an output texel, in lilToon texture UV.
	Parameters->GlowTapOffset = FVector2f(
		0.25f * static_cast<float>(Inputs.lilViewRect.Width()) / (static_cast<float>(Size.X) * lilExtent.X),
		0.25f * static_cast<float>(Inputs.lilViewRect.Height()) / (static_cast<float>(Size.Y) * lilExtent.Y));
	Parameters->GlowInputScale = Inputs.ExposureScale;
	Parameters->GlowThreshold = Threshold;
	check(Inputs.Compensation);
	SetlilToonTonemapCompParameters(Parameters->TonemapComp, *Inputs.Compensation);
	lilToon::Renderer::Private::SetlilToonFilmLUTParameters(GraphBuilder, View, Parameters->FilmLUT, true);
	lilToon::Renderer::Private::SetlilToonFilmInverseLUTParameters(GraphBuilder, View, false, Parameters->FilmInverseLUT);
	lilToon::Renderer::Private::SetlilToonLookWhiteParameters(GraphBuilder, View, Parameters->LookWhite);
	Parameters->FilmSlope = View.FinalPostProcessSettings.FilmSlope;
	Parameters->FilmToe = View.FinalPostProcessSettings.FilmToe;
	Parameters->FilmShoulder = View.FinalPostProcessSettings.FilmShoulder;
	Parameters->FilmBlackClip = View.FinalPostProcessSettings.FilmBlackClip;
	Parameters->FilmWhiteClip = View.FinalPostProcessSettings.FilmWhiteClip;
	if (Inputs.ColorGrading)
	{
		Parameters->ColorGrading = *Inputs.ColorGrading;
	}
	Parameters->Para = Para;
	Parameters->Background = Background;
	Parameters->RenderTargets[0] = FRenderTargetBinding(Output.Texture, ERenderTargetLoadAction::ENoAction);

	FlilToonGlowPrefilterPS::FPermutationDomain Permutation;
	Permutation.Set<FlilToonGlowPrefilterPS::FColorGradingDim>(Inputs.bColorGrading && Inputs.ColorGrading);
	Permutation.Set<FlilToonGlowPrefilterPS::FParaDim>(bPara);
	Permutation.Set<FlilToonGlowPrefilterPS::FBackgroundDim>(bBackground);
	TShaderMapRef<FlilToonGlowPrefilterPS> Shader(GetGlobalShaderMap(View.GetFeatureLevel()), Permutation);
	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder,
		GetGlobalShaderMap(View.GetFeatureLevel()),
		RDG_EVENT_NAME("%s %dx%d", Name, Size.X, Size.Y),
		Shader,
		Parameters,
		Output.ViewRect);
	return Output;
}

FScreenPassTexture AddlilToonGlowDownsamplePass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTexture& Input, const FIntPoint& Size)
{
	const FScreenPassTexture Output = CreatelilToonGlowTexture(GraphBuilder, Size, TEXT("lilToon.GlowDownsample"));
	auto* Parameters = GraphBuilder.AllocParameters<FlilToonGlowDownsamplePS::FParameters>();
	Parameters->GlowInputTexture = Input.Texture;
	Parameters->GlowInputSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	Parameters->GlowInputTexelSize = FVector2f(1.0f / static_cast<float>(Input.ViewRect.Width()), 1.0f / static_cast<float>(Input.ViewRect.Height()));
	Parameters->GlowOutputTexelSize = FVector2f(1.0f / static_cast<float>(Size.X), 1.0f / static_cast<float>(Size.Y));
	Parameters->RenderTargets[0] = FRenderTargetBinding(Output.Texture, ERenderTargetLoadAction::ENoAction);
	TShaderMapRef<FlilToonGlowDownsamplePS> Shader(GetGlobalShaderMap(View.GetFeatureLevel()));
	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder,
		GetGlobalShaderMap(View.GetFeatureLevel()),
		RDG_EVENT_NAME("lilToonGlowDownsample %dx%d", Size.X, Size.Y),
		Shader,
		Parameters,
		Output.ViewRect);
	return Output;
}

// The glow of the view at the resolution of its smallest blur, in exposed units.
FScreenPassTexture AddlilToonGlowPasses(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonPostProcessViewData& Data,
	const FlilToonPostProcessEffectsInputs& Inputs,
	const FlilToonParaParameters& Para,
	const bool bPara,
	const FlilToonBackgroundParameters& Background,
	const bool bBackground)
{
	RDG_EVENT_SCOPE(GraphBuilder, "lilToonGlow");
	const FIntPoint ViewSize = Inputs.OutputViewport.Rect.Size();
	// The radius of the widest blur in view pixels: GlowSize is a diameter in percent of the view width, like the
	// engine's KernelSizePercent.
	const float WidestRadius = static_cast<float>(ViewSize.X) * Data.GlowSize * 0.01f * 0.5f;
	int32 Levels[NumGlowBlurs];
	int32 DeepestLevel = 1;
	for (int32 Blur = 0; Blur < NumGlowBlurs; ++Blur)
	{
		const float Radius = WidestRadius / static_cast<float>(1 << (NumGlowBlurs - 1 - Blur));
		const int32 Level = FMath::Clamp(FMath::CeilToInt(FMath::Log2(FMath::Max(Radius / MaxGlowStageRadius, 1.0e-6f))), 1, MaxGlowLevel);
		Levels[Blur] = Level;
		DeepestLevel = FMath::Max(DeepestLevel, Level);
	}

	FScreenPassTexture Stages[MaxGlowLevel + 1];
	Stages[1] = AddlilToonGlowPrefilterPass(GraphBuilder, View, TEXT("lilToonGlowSource"), Data.GlowThreshold, Inputs, Para, bPara, Background, bBackground,
		GetlilToonGlowLevelSize(ViewSize, 1));
	for (int32 Level = 2; Level <= DeepestLevel; ++Level)
	{
		Stages[Level] = AddlilToonGlowDownsamplePass(GraphBuilder, View, Stages[Level - 1], GetlilToonGlowLevelSize(ViewSize, Level));
	}

	// From the widest blur to the smallest, each adding the previous result, like the engine's Gaussian bloom.
	// The tint changes from the halo tint to the core tint; equal weights sum to the glow intensity.
	FScreenPassTexture Accumulated;
	for (int32 Blur = NumGlowBlurs - 1; Blur >= 0; --Blur)
	{
		const float HaloAmount = static_cast<float>(Blur) / static_cast<float>(NumGlowBlurs - 1);
		FLinearColor Tint = FMath::Lerp(Data.GlowCoreTint, Data.GlowHaloTint, HaloAmount) * (Data.GlowIntensity / static_cast<float>(NumGlowBlurs));
		Tint.A = 0.0f;
		FGaussianBlurInputs BlurInputs;
		BlurInputs.NameX = TEXT("lilToonGlowX");
		BlurInputs.NameY = TEXT("lilToonGlowY");
		BlurInputs.Filter = FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, Stages[Levels[Blur]]);
		BlurInputs.Additive = Accumulated;
		BlurInputs.TintColor = Tint;
		BlurInputs.KernelSizePercent = Data.GlowSize / static_cast<float>(1 << (NumGlowBlurs - 1 - Blur));
		Accumulated = AddGaussianBlurPass(GraphBuilder, View, BlurInputs);
	}
	return Accumulated;
}

// The scene behind the lilToon pixels at half the view size: RGB = exposed background x (1 - coverage), A = 1 - coverage.
FScreenPassTexture AddlilToonBackgroundPrefilterPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonPostProcessEffectsInputs& Inputs,
	const FIntPoint& Size)
{
	const FScreenPassTexture Output = CreatelilToonGlowTexture(GraphBuilder, Size, TEXT("lilToon.BackgroundSource"));
	const FScreenPassTextureViewport OutputViewport(Output);
	const FScreenPassTextureViewport SceneViewport(Inputs.SceneColor);
	const FScreenPassTextureViewport lilViewport(Inputs.lilColor, Inputs.lilViewRect);
	const FScreenTransform OutputToViewportUV =
		FScreenTransform::ChangeTextureBasisFromTo(OutputViewport, FScreenTransform::ETextureBasis::TexelPosition, FScreenTransform::ETextureBasis::ViewportUV);

	auto* Parameters = GraphBuilder.AllocParameters<FlilToonBackgroundPrefilterPS::FParameters>();
	Parameters->SceneColorTexture = Inputs.SceneColor.Texture;
	Parameters->SceneColorSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	Parameters->lilColorTexture = Inputs.lilColor;
	Parameters->lilColorSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	Parameters->SvPositionToSceneUV = OutputToViewportUV *
		FScreenTransform::ChangeTextureBasisFromTo(SceneViewport, FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
	Parameters->SvPositionToLilUV = OutputToViewportUV *
		FScreenTransform::ChangeTextureBasisFromTo(lilViewport, FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
	Parameters->SceneUVClamp = GetlilToonViewportUVClamp(SceneViewport);
	Parameters->LilUVClamp = GetlilToonViewportUVClamp(lilViewport);
	Parameters->SceneTapOffset = GetlilToonQuarterTapOffset(SceneViewport, Size);
	Parameters->LilTapOffset = GetlilToonQuarterTapOffset(lilViewport, Size);
	Parameters->bSceneColorSRGB = Inputs.bSceneColorSRGB ? 1u : 0u;
	Parameters->BackgroundExposureScale = Inputs.ExposureScale;
	Parameters->RenderTargets[0] = FRenderTargetBinding(Output.Texture, ERenderTargetLoadAction::ENoAction);
	TShaderMapRef<FlilToonBackgroundPrefilterPS> Shader(GetGlobalShaderMap(View.GetFeatureLevel()));
	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder,
		GetGlobalShaderMap(View.GetFeatureLevel()),
		RDG_EVENT_NAME("lilToonBackgroundSource %dx%d", Size.X, Size.Y),
		Shader,
		Parameters,
		Output.ViewRect);
	return Output;
}

// The color cast and light wrap of the view. Returns false (and adds nothing) when neither is active.
bool AddlilToonBackgroundPasses(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonPostProcessViewData& Data,
	const FlilToonPostProcessEffectsInputs& Inputs,
	FlilToonBackgroundParameters& OutParameters)
{
	const bool bWrap = CVarlilToonLightWrap.GetValueOnRenderThread() != 0 && Data.LightWrapIntensity > 1.0e-6f;
	const bool bCast = CVarlilToonColorCast.GetValueOnRenderThread() != 0 && Data.ColorCastAmount > 1.0e-6f;
	if ((!bWrap && !bCast) || !Inputs.SceneColor.IsValid())
	{
		return false;
	}
	RDG_EVENT_SCOPE(GraphBuilder, "lilToonBackground");
	const FIntPoint ViewSize = Inputs.OutputViewport.Rect.Size();
	// The level where the view is one texel: its downsample is the average of the whole visible background.
	const int32 ViewLevel = FMath::Clamp(FMath::CeilToInt(FMath::Log2(static_cast<float>(FMath::Max(ViewSize.X, ViewSize.Y)))), 1, MaxBackgroundLevel);
	const int32 WrapLevel = bWrap ? GetlilToonBlurLevel(ViewSize, Data.LightWrapSize, ViewLevel) : 1;
	const int32 CastLevel = bCast ? GetlilToonBlurLevel(ViewSize, Data.ColorCastSize, ViewLevel) : 1;
	const int32 DeepestLevel = FMath::Max3(WrapLevel, CastLevel, bCast ? ViewLevel : 1);

	FScreenPassTexture Stages[MaxBackgroundLevel + 1];
	Stages[1] = AddlilToonBackgroundPrefilterPass(GraphBuilder, View, Inputs, GetlilToonGlowLevelSize(ViewSize, 1));
	for (int32 Level = 2; Level <= DeepestLevel; ++Level)
	{
		Stages[Level] = AddlilToonGlowDownsamplePass(GraphBuilder, View, Stages[Level - 1], GetlilToonGlowLevelSize(ViewSize, Level));
	}

	const auto Blur = [&](const int32 Level, const float Size, const TCHAR* NameX, const TCHAR* NameY)
	{
		// Both the weighted background (RGB) and the weight (A) are blurred.
		FGaussianBlurInputs BlurInputs;
		BlurInputs.NameX = NameX;
		BlurInputs.NameY = NameY;
		BlurInputs.Filter = FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, Stages[Level]);
		BlurInputs.TintColor = FLinearColor(1.0f, 1.0f, 1.0f, 1.0f);
		BlurInputs.KernelSizePercent = Size;
		return AddGaussianBlurPass(GraphBuilder, View, BlurInputs);
	};
	FRDGTextureRef Black = GSystemTextures.GetBlackDummy(GraphBuilder);
	OutParameters.BackgroundWrapTexture = bWrap ? Blur(WrapLevel, Data.LightWrapSize, TEXT("lilToonLightWrapX"), TEXT("lilToonLightWrapY")).Texture : Black;
	OutParameters.BackgroundCastTexture = bCast ? Blur(CastLevel, Data.ColorCastSize, TEXT("lilToonColorCastX"), TEXT("lilToonColorCastY")).Texture : Black;
	OutParameters.BackgroundViewTexture = bCast ? Stages[ViewLevel].Texture : Black;
	OutParameters.BackgroundSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	// The background textures hold exactly the view, so their texture UV is the view's UV.
	OutParameters.LilUVToBackgroundUV = FScreenTransform::ChangeTextureBasisFromTo(
		FScreenPassTextureViewport(Inputs.lilColor, Inputs.lilViewRect), FScreenTransform::ETextureBasis::TextureUV, FScreenTransform::ETextureBasis::ViewportUV);
	OutParameters.LightWrapIntensity = bWrap ? Data.LightWrapIntensity : 0.0f;
	OutParameters.ColorCastAmount = bCast ? Data.ColorCastAmount : 0.0f;
	OutParameters.BackgroundExposureScale = Inputs.ExposureScale;
	return true;
}

// The lilToon color (premultiplied by coverage, in exposed units) blurred to Diffusion Size.
FScreenPassTexture AddlilToonDiffusionPasses(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonPostProcessViewData& Data,
	const FlilToonPostProcessEffectsInputs& Inputs,
	const FlilToonParaParameters& Para,
	const bool bPara,
	const FlilToonBackgroundParameters& Background,
	const bool bBackground)
{
	RDG_EVENT_SCOPE(GraphBuilder, "lilToonDiffusion");
	const FIntPoint ViewSize = Inputs.OutputViewport.Rect.Size();
	const int32 ViewLevel = FMath::Clamp(FMath::CeilToInt(FMath::Log2(static_cast<float>(FMath::Max(ViewSize.X, ViewSize.Y)))), 1, MaxBackgroundLevel);
	const int32 Level = GetlilToonBlurLevel(ViewSize, Data.DiffusionSize, ViewLevel);
	// The glow's source with threshold 0: the whole lilToon color, as the composite shows it before the light wrap.
	FScreenPassTexture Stage = AddlilToonGlowPrefilterPass(GraphBuilder, View, TEXT("lilToonDiffusionSource"), 0.0f, Inputs, Para, bPara,
		Background, bBackground, GetlilToonGlowLevelSize(ViewSize, 1));
	for (int32 Down = 2; Down <= Level; ++Down)
	{
		Stage = AddlilToonGlowDownsamplePass(GraphBuilder, View, Stage, GetlilToonGlowLevelSize(ViewSize, Down));
	}
	FGaussianBlurInputs BlurInputs;
	BlurInputs.NameX = TEXT("lilToonDiffusionX");
	BlurInputs.NameY = TEXT("lilToonDiffusionY");
	BlurInputs.Filter = FScreenPassTextureSlice::CreateFromScreenPassTexture(GraphBuilder, Stage);
	BlurInputs.TintColor = FLinearColor(1.0f, 1.0f, 1.0f, 0.0f);
	BlurInputs.KernelSizePercent = Data.DiffusionSize;
	return AddGaussianBlurPass(GraphBuilder, View, BlurInputs);
}
}

FlilToonPostProcessEffects AddlilToonPostProcessEffectPasses(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonPostProcessEffectsInputs& Inputs,
	FlilToonParaParameters& OutPara,
	FlilToonBackgroundParameters& OutBackground,
	FlilToonDiffusionCompositeParameters& OutDiffusion,
	FlilToonGlowCompositeParameters& OutGlow)
{
	FlilToonPostProcessEffects Effects;
	if (!Inputs.lilColor || Inputs.lilViewRect.Area() <= 0 || Inputs.OutputViewport.Rect.Area() <= 0 || !(Inputs.ExposureScale > 0.0f))
	{
		return Effects;
	}
	const FlilToonPostProcessViewData Data = AlilToonPostProcessVolume::GetViewData(View);

	if (CVarlilToonPara.GetValueOnRenderThread() != 0)
	{
		Effects.bPara = SetlilToonParaParameters(GraphBuilder, View, Data, Inputs, OutPara) != 0u;
	}

	// Before the glow: its source applies the color cast.
	Effects.bBackground = AddlilToonBackgroundPasses(GraphBuilder, View, Data, Inputs, OutBackground);

	if (CVarlilToonDiffusion.GetValueOnRenderThread() != 0 && Data.DiffusionIntensity > 1.0e-6f)
	{
		const FScreenPassTexture Diffusion = AddlilToonDiffusionPasses(GraphBuilder, View, Data, Inputs, OutPara, Effects.bPara, OutBackground, Effects.bBackground);
		OutDiffusion.DiffusionTexture = Diffusion.Texture;
		OutDiffusion.DiffusionSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		OutDiffusion.SvPositionToDiffusionUV =
			FScreenTransform::ChangeTextureBasisFromTo(Inputs.OutputViewport, FScreenTransform::ETextureBasis::TexelPosition, FScreenTransform::ETextureBasis::ViewportUV) *
			FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(Diffusion), FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
		OutDiffusion.DiffusionIntensity = Data.DiffusionIntensity;
		OutDiffusion.DiffusionSpill = Data.DiffusionSpill;
		OutDiffusion.DiffusionBlendMode = static_cast<uint32>(Data.DiffusionBlendMode);
		OutDiffusion.DiffusionExposureScale = Inputs.ExposureScale;
		Effects.bDiffusion = true;
	}

	if (CVarlilToonGlow.GetValueOnRenderThread() != 0 && Data.GlowIntensity > 1.0e-6f)
	{
		const FScreenPassTexture Glow = AddlilToonGlowPasses(GraphBuilder, View, Data, Inputs, OutPara, Effects.bPara, OutBackground, Effects.bBackground);
		OutGlow.GlowTexture = Glow.Texture;
		OutGlow.GlowSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
		OutGlow.SvPositionToGlowUV =
			FScreenTransform::ChangeTextureBasisFromTo(Inputs.OutputViewport, FScreenTransform::ETextureBasis::TexelPosition, FScreenTransform::ETextureBasis::ViewportUV) *
			FScreenTransform::ChangeTextureBasisFromTo(FScreenPassTextureViewport(Glow), FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
		OutGlow.GlowOutputScale = 1.0f / Inputs.ExposureScale;
		Effects.bGlow = true;
	}
	return Effects;
}
