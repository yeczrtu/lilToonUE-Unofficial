#include "lilToonCompositePass.h"
#include "lilToonPipelineOutput.h"
#include "lilToonPlatformSupport.h"

#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "PixelShaderUtils.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "RenderGraphUtils.h"
#include "SceneRendering.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "ShaderParameterStruct.h"
#include "SystemTextures.h"
#include "lilToonCMAA2Pass.h"
#include "lilToonFilmLUT.h"
#include "lilToonLookLUT.h"
#include "lilToonPostProcessBokeh.h"
#include "lilToonPostProcessEffects.h"
#include "lilToonPostProcessVolume.h"
#include "lilToonRendererSettingsSnapshot.h"
#include "lilToonTonemapperViewExtension.h"

IMPLEMENT_GLOBAL_SHADER_PARAMETER_STRUCT(FlilToonPipelineOutputParameters, "lilToonPipelineOutput");

namespace
{
TAutoConsoleVariable<int32> CVarEnablelilToonRenderer(
	TEXT("r.lilToon.Enable"),
	1,
	TEXT("Enables the lilToonUE renderer composite hook."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<float> CVarlilToonReferenceIlluminanceOffset(
	TEXT("r.lilToon.Pipeline.ReferenceIlluminanceOffset"),
	0.0f,
	TEXT("Adds this many EV to the Built-in/URP reference illuminance offset of every view, on top of\n")
	TEXT("lilToon Post Process Volumes. 0 keeps the volume result. HDRP materials are unaffected."),
	ECVF_RenderThreadSafe);

// Tonemap compensation CVars. Negative values fall back to project settings.
TAutoConsoleVariable<int32> CVarlilToonTonemapCompMode(
	TEXT("r.lilToon.TonemapComp.Mode"),
	-1,
	TEXT("Overrides the lilToon pre-tonemap compensation mode.\n")
	TEXT(" Negative: Use project settings.\n")
	TEXT("  0: Keep As Is, 1: Film ToneMap Inverse (Blend), 2: Adaptive OkLCh,\n")
	TEXT("  3: Film ToneMap Inverse (Pure), 4: Toon Look.\n")
	TEXT(" Invalid nonnegative values use Adaptive OkLCh (2)."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<float> CVarlilToonTonemapCompHighlightCompression(
	TEXT("r.lilToon.TonemapComp.HighlightCompression"),
	-1.0f,
	TEXT("Overrides the highlight soft clip width (0..1). Negative uses project settings."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<float> CVarlilToonTonemapCompMaxSceneIntensity(
	TEXT("r.lilToon.TonemapComp.MaxSceneIntensity"),
	-1.0f,
	TEXT("Overrides the scene-referred intensity clamp (1..64). Negative uses project settings."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<float> CVarlilToonTonemapCompAdaptationLuminance(
	TEXT("r.lilToon.TonemapComp.AdaptationLuminance"),
	-1.0f,
	TEXT("Overrides the Adaptive OkLCh lightness adaptation amount (0..1). Negative uses project settings."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<float> CVarlilToonTonemapCompChromaProtection(
	TEXT("r.lilToon.TonemapComp.ChromaProtection"),
	-1.0f,
	TEXT("Overrides the Adaptive OkLCh chroma protection amount (0..1). Negative uses project settings."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<float> CVarlilToonTonemapCompWhitePull(
	TEXT("r.lilToon.TonemapComp.WhitePull"),
	-1.0f,
	TEXT("Overrides the Adaptive OkLCh highlight white pull amount (0..1). Negative uses project settings."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<float> CVarlilToonTonemapCompDarkChromaTaper(
	TEXT("r.lilToon.TonemapComp.DarkChromaTaper"),
	-1.0f,
	TEXT("Overrides dark-exposure chroma taper amount (0..1). Negative uses project settings."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<float> CVarlilToonTonemapCompLookWhiteIntensity(
	TEXT("r.lilToon.TonemapComp.LookWhiteIntensity"),
	-1.0f,
	TEXT("Overrides the Toon Look scene intensity of authored white (1..16). Negative uses project settings."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<float> CVarlilToonTonemapCompLookPunch(
	TEXT("r.lilToon.TonemapComp.LookPunch"),
	-1.0f,
	TEXT("Overrides the Toon Look punch amount (0..1). Negative uses project settings."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<float> CVarlilToonTonemapCompLookVibrance(
	TEXT("r.lilToon.TonemapComp.LookVibrance"),
	-1.0f,
	TEXT("Overrides the Toon Look vibrance amount (0..1). Negative uses project settings."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<float> CVarlilToonTonemapCompLookExposureFollow(
	TEXT("r.lilToon.TonemapComp.LookExposureFollow"),
	-1.0f,
	TEXT("Overrides the Toon Look exposure follow amount (0..1). Negative uses project settings."),
	ECVF_RenderThreadSafe);

TAutoConsoleVariable<int32> CVarlilToonColorGrading(
	TEXT("r.lilToon.PostProcess.ColorGrading"),
	1,
	TEXT("Applies the color grading of lilToon Post Process Volumes to lilToon pixels.\n")
	TEXT(" 0: Off (the composite runs without grading, as if no volume overrode it).\n")
	TEXT(" 1: On (default)."),
	ECVF_RenderThreadSafe);

bool IsNeutrallilToonColorGrading(const FlilToonPostProcessViewData& Data)
{
	constexpr float Tolerance = 1.0e-6f;
	return FMath::IsNearlyZero(Data.ColorGradingPostExposureEV, Tolerance) &&
		FMath::IsNearlyEqual(Data.ColorGradingContrast, 1.0f, Tolerance) &&
		FMath::IsNearlyEqual(Data.ColorGradingFilter.R, 1.0f, Tolerance) &&
		FMath::IsNearlyEqual(Data.ColorGradingFilter.G, 1.0f, Tolerance) &&
		FMath::IsNearlyEqual(Data.ColorGradingFilter.B, 1.0f, Tolerance) &&
		FMath::IsNearlyZero(Data.ColorGradingHueShiftDegrees, Tolerance) &&
		FMath::IsNearlyEqual(Data.ColorGradingSaturation, 1.0f, Tolerance);
}

// Saturation, hue rotation and color filter as one matrix acting on a column color: M = Saturation * Hue * Filter.
void MakelilToonColorGradingMatrix(const FlilToonPostProcessViewData& Data, float (&OutMatrix)[3][3])
{
	// Saturation: lerp between the Rec. 709 luminance of the linear sRGB working color and the color.
	const float Luma[3] = {0.2126f, 0.7152f, 0.0722f};
	const float S = Data.ColorGradingSaturation;
	float Saturation[3][3];
	for (int32 Row = 0; Row < 3; ++Row)
	{
		for (int32 Column = 0; Column < 3; ++Column)
		{
			Saturation[Row][Column] = (1.0f - S) * Luma[Column] + (Row == Column ? S : 0.0f);
		}
	}

	// Hue: rotation around the gray axis k = (1,1,1)/sqrt(3) (Rodrigues): cos I + sin [k]x + (1 - cos) k k^T.
	// Grays stay gray.
	float Sin = 0.0f;
	float Cos = 1.0f;
	FMath::SinCos(&Sin, &Cos, FMath::DegreesToRadians(Data.ColorGradingHueShiftDegrees));
	const float Outer = (1.0f - Cos) / 3.0f;
	const float Cross = Sin * UE_INV_SQRT_3;
	const float Hue[3][3] = {
		{Cos + Outer, Outer - Cross, Outer + Cross},
		{Outer + Cross, Cos + Outer, Outer - Cross},
		{Outer - Cross, Outer + Cross, Cos + Outer}};

	const float Filter[3] = {Data.ColorGradingFilter.R, Data.ColorGradingFilter.G, Data.ColorGradingFilter.B};
	for (int32 Row = 0; Row < 3; ++Row)
	{
		for (int32 Column = 0; Column < 3; ++Column)
		{
			float Sum = 0.0f;
			for (int32 Inner = 0; Inner < 3; ++Inner)
			{
				Sum += Saturation[Row][Inner] * Hue[Inner][Column];
			}
			OutMatrix[Row][Column] = Sum * Filter[Column];
		}
	}
}

// Returns whether the view grades its lilToon pixels (LIL_COLOR_GRADING of lilToonComposite.usf).
bool SetlilToonColorGradingParameters(
	FlilToonColorGradingParameters& OutParameters,
	const FSceneView& View,
	const FlilToonTonemapCompensationInputs& Compensation)
{
	OutParameters.ColorGradingMatrixR = FVector4f(1, 0, 0, 0);
	OutParameters.ColorGradingMatrixG = FVector4f(0, 1, 0, 0);
	OutParameters.ColorGradingMatrixB = FVector4f(0, 0, 1, 0);
	OutParameters.ColorGradingScale = 1.0f;
	OutParameters.ColorGradingContrast = 1.0f;
	const FlilToonPostProcessViewData Data = AlilToonPostProcessVolume::GetViewData(View);
	if (CVarlilToonColorGrading.GetValueOnRenderThread() == 0 || IsNeutrallilToonColorGrading(Data))
	{
		return false;
	}

	float Matrix[3][3];
	MakelilToonColorGradingMatrix(Data, Matrix);
	OutParameters.ColorGradingMatrixR = FVector4f(Matrix[0][0], Matrix[0][1], Matrix[0][2], 0.0f);
	OutParameters.ColorGradingMatrixG = FVector4f(Matrix[1][0], Matrix[1][1], Matrix[1][2], 0.0f);
	OutParameters.ColorGradingMatrixB = FVector4f(Matrix[2][0], Matrix[2][1], Matrix[2][2], 0.0f);

	// Contrast k around middle gray P after the exposure E: P * (E * C / P)^k = P^(1 - k) * E^k * C^k.
	// Reference Color composites display-referred values. A Scene Integrated buffer value is the film curve
	// input u scaled by PreExposure / GlobalExposure, so its middle gray is scaled the same way.
	constexpr float MiddleGray = 0.18f;
	const float Pivot = Compensation.bPreTonemapOutput != 0u
		? MiddleGray * Compensation.PreExposure / FMath::Max(Compensation.GlobalExposure, 1.0e-8f)
		: MiddleGray;
	const float Contrast = Data.ColorGradingContrast;
	const float Exposure = FMath::Exp2(Data.ColorGradingPostExposureEV);
	OutParameters.ColorGradingContrast = Contrast;
	OutParameters.ColorGradingScale = FMath::Pow(Pivot, 1.0f - Contrast) * FMath::Pow(Exposure, Contrast);
	return true;
}

class FlilToonCompositePS final : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FlilToonCompositePS);
	SHADER_USE_PARAMETER_STRUCT(FlilToonCompositePS, FGlobalShader);

	// A permutation rather than a uniform branch: the off permutation compiles to the composite without
	// grading. A prototype that kept a larger grading path behind a branch was slower even with grading off.
	class FColorGradingDim : SHADER_PERMUTATION_BOOL("LIL_COLOR_GRADING");
	// Para and glow are permutations for the same reason: a view without them uses the composite without them.
	class FParaDim : SHADER_PERMUTATION_BOOL("LIL_PARA");
	class FGlowDim : SHADER_PERMUTATION_BOOL("LIL_GLOW");
	// Color cast and light wrap share one dimension: both read the background passes.
	class FBackgroundDim : SHADER_PERMUTATION_BOOL("LIL_BACKGROUND");
	class FDiffusionDim : SHADER_PERMUTATION_BOOL("LIL_DIFFUSION");
	// Scene Integrated cancels UE's tone curve here; each view compiles only its method's set
	// (GetlilToonCompositeCancelSet): 0 the linear scale, 1 the table methods, 2 the engine's film inverse.
	class FCancelDim : SHADER_PERMUTATION_INT("LIL_TONEMAP_COMP_CANCEL", 3);
	using FPermutationDomain = TShaderPermutationDomain<FColorGradingDim, FParaDim, FGlowDim, FBackgroundDim, FDiffusionDim, FCancelDim>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Input)
		SHADER_PARAMETER(FScreenTransform, SvPositionToInputTextureUV)
		SHADER_PARAMETER(FScreenTransform, SvPositionToLilTextureUV)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, InputSampler)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilColorTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilDepthTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilNormalTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilLightingDebugTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilFeatureDebug0Texture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilFeatureDebug1Texture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilFeatureDebug2Texture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilBaseColorDebugTexture)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, lilStencilMaskTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, lilColorSampler)
		SHADER_PARAMETER(uint32, DebugView)
		SHADER_PARAMETER(uint32, AAMode)
		SHADER_PARAMETER(uint32, ReferenceTarget)
		SHADER_PARAMETER(uint32, bPostTonemapSRGBOutput)
		SHADER_PARAMETER_STRUCT_INCLUDE(FLilTonemapCompParameters, TonemapComp)
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonFilmLUTParameters, FilmLUT)
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonFilmInverseLUTParameters, FilmInverseLUT)
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonLookWhiteParameters, LookWhite)
		SHADER_PARAMETER(float, FilmSlope)
		SHADER_PARAMETER(float, FilmToe)
		SHADER_PARAMETER(float, FilmShoulder)
		SHADER_PARAMETER(float, FilmBlackClip)
		SHADER_PARAMETER(float, FilmWhiteClip)
		SHADER_PARAMETER(FVector2f, lilColorTexelSize)
		SHADER_PARAMETER(uint32, bHaslilViewResources)
		SHADER_PARAMETER(uint32, bHaslilDepth)
		SHADER_PARAMETER(uint32, bHaslilNormal)
		SHADER_PARAMETER(uint32, bHaslilLightingDebug)
		SHADER_PARAMETER(uint32, bHaslilFeatureDebug0)
		SHADER_PARAMETER(uint32, bHaslilFeatureDebug1)
		SHADER_PARAMETER(uint32, bHaslilFeatureDebug2)
		SHADER_PARAMETER(uint32, bHaslilBaseColorDebug)
		SHADER_PARAMETER(uint32, bHaslilStencilMask)
		// Last, so the parameters before them keep their constant buffer offsets.
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonColorGradingParameters, ColorGrading)
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonParaParameters, Para)
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonGlowCompositeParameters, Glow)
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonBackgroundParameters, Background)
		SHADER_PARAMETER_STRUCT_INCLUDE(FlilToonDiffusionCompositeParameters, Diffusion)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return lilToon::Platform::SupportsDedicatedRendering(Parameters.Platform);
	}
};

IMPLEMENT_GLOBAL_SHADER(FlilToonCompositePS, "/Plugin/lilToonUE/Private/lilToonComposite.usf", "MainPS", SF_Pixel);

int32 GetlilToonCompositeCancelSet(const FlilToonTonemapCompensationInputs& Inputs)
{
	if (Inputs.bPreTonemapOutput == 0u)
	{
		return 0;
	}
	switch (static_cast<ElilToonPreTonemapCompositeMode>(Inputs.Mode))
	{
	case ElilToonPreTonemapCompositeMode::AdaptiveOkLCh:
	case ElilToonPreTonemapCompositeMode::ToonLook:
		return 1;
	case ElilToonPreTonemapCompositeMode::FilmToneMapInverse:
	case ElilToonPreTonemapCompositeMode::FilmToneMapInversePure:
		return 2;
	default:
		return 0;
	}
}

uint32 GetDebugViewValue()
{
	return GetlilToonRendererSettingsSnapshot_RenderThread().GetDebugViewValue();
}

uint32 GetAAModeValue()
{
	return static_cast<uint32>(GetlilToonRendererSettingsSnapshot_RenderThread().AntiAliasing);
}

bool IsReferenceColorCompositeLocation(ElilToonCompositeLocation CompositeLocation)
{
	return CompositeLocation == ElilToonCompositeLocation::ReferenceColor;
}

bool IsSceneIntegratedCompositeLocation(ElilToonCompositeLocation CompositeLocation)
{
	return CompositeLocation == ElilToonCompositeLocation::SceneIntegrated;
}

// Reference Color composites after tonemapping, where scene color is normally
// encoded for an SDR display. Families whose tonemapper writes linear values
// (Movie Render Queue, HDR scene captures, a Float RGBA back buffer) encode
// themselves, so the composite stays linear there.
uint32 GetPostTonemapSRGBOutputValue(const FSceneView& View, ElilToonCompositeLocation CompositeLocation)
{
	return IsReferenceColorCompositeLocation(CompositeLocation) && View.Family &&
		!IslilToonPostTonemapOutputLinear(*View.Family) ? 1u : 0u;
}

uint32 GetlilToonTonemapCompModeValue()
{
	const FlilToonRendererSettingsSnapshot& Settings = GetlilToonRendererSettingsSnapshot_RenderThread();
	const int32 ModeOverride = CVarlilToonTonemapCompMode.GetValueOnRenderThread();
	const int32 Mode = ModeOverride >= 0 ? ModeOverride : static_cast<int32>(Settings.PreTonemapCompositeMode);
	return static_cast<uint32>(NormalizelilToonPreTonemapCompositeMode(Mode));
}

float ResolvelilToonTonemapCompFloat(const TAutoConsoleVariable<float>& CVar, float SettingsValue, float MinValue, float MaxValue)
{
	const float Override = CVar.GetValueOnRenderThread();
	return FMath::Clamp(Override >= 0.0f ? Override : SettingsValue, MinValue, MaxValue);
}

float GetViewPreExposureScale(const FSceneView& View)
{
	if (!View.bIsViewInfo)
	{
		return 1.0f;
	}

	const FViewInfo& ViewInfo = static_cast<const FViewInfo&>(View);
	return FMath::Clamp(ViewInfo.PreExposure, 1.0e-8f, 1.0e8f);
}

// Camera exposure for the cases UE resolves deterministically: a fixed EV100
// and manual exposure without a compensation curve. UE's helpers for these are
// private to the Renderer module, so this follows the photometric definitions
// behind the settings:
// - EV100 of a physical camera (ISO 2720): log2(N^2 / t * 100 / S) for the
//   f-number N, exposure time t and ISO speed S. UE stores the shutter speed 1 / t.
// - Saturation-based exposure (ISO 12232; Lagarde and de Rousiers 2014, "Moving
//   Frostbite to Physically Based Rendering", 3.3): the luminance that saturates
//   the sensor is Lmax = 78 / (S * q) * 2^EV100, which at S = 100 is
//   0.78 / q * 2^EV100 for the lens attenuation q (r.EyeAdaptation.LensAttenuation).
//   Unless r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange is 1, UE
//   uses 1 for the factor before 2^EV100.
// - The pre-tonemap exposure is 2^bias / Lmax.
float GetlilToonSaturationLuminanceFactor()
{
	static const auto* CVarExtendLuminanceRange =
		IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange"));
	if (!CVarExtendLuminanceRange || CVarExtendLuminanceRange->GetValueOnRenderThread() != 1)
	{
		return 1.0f;
	}
	static const auto* CVarLensAttenuation =
		IConsoleManager::Get().FindTConsoleVariableDataFloat(TEXT("r.EyeAdaptation.LensAttenuation"));
	// q defaults to 0.78 (factor 1) and is kept away from zero.
	const float LensAttenuation = CVarLensAttenuation ? CVarLensAttenuation->GetValueOnRenderThread() : 0.78f;
	return 0.78f / FMath::Max(LensAttenuation, 0.01f);
}

float GetlilToonSaturationLuminance(float EV100)
{
	return GetlilToonSaturationLuminanceFactor() * FMath::Exp2(EV100);
}

float GetlilToonPhysicalCameraEV100(const FPostProcessSettings& Settings)
{
	// N^2 / t * 100 / S, with 1 / t as stored.
	return FMath::Log2(FMath::Square(Settings.DepthOfFieldFstop) * Settings.CameraShutterSpeed * 100.0f /
		FMath::Max(Settings.CameraISO, 1.0f));
}

float GetManualPreTonemapExposureScale(const FViewInfo& ViewInfo)
{
	const FPostProcessSettings& Settings = ViewInfo.FinalPostProcessSettings;
	// Without "Apply Physical Camera Exposure" the camera is at EV100 0.
	const float EV100 = Settings.AutoExposureApplyPhysicalCameraExposure ? GetlilToonPhysicalCameraEV100(Settings) : 0.0f;
	return FMath::Exp2(Settings.AutoExposureBias) / FMath::Max(GetlilToonSaturationLuminance(EV100), UE_SMALL_NUMBER);
}

float GetFixedPreTonemapExposureScale(const FViewInfo& ViewInfo)
{
	// The viewport's fixed EV100 has no bias.
	return 1.0f / FMath::Max(GetlilToonSaturationLuminance(ViewInfo.Family->ExposureSettings.FixedEV100), UE_SMALL_NUMBER);
}

float GetPreTonemapExposureScale(const FSceneView& View, ElilToonCompositeLocation CompositeLocation)
{
	return IsSceneIntegratedCompositeLocation(CompositeLocation)
		? GetlilToonCameraExposureScale(View) : 1.0f;
}
}

float GetlilToonCameraExposureScale(const FSceneView& View)
{
	if (!View.bIsViewInfo)
	{
		return 1.0f;
	}

	const FViewInfo& ViewInfo = static_cast<const FViewInfo&>(View);
	float GlobalExposure = View.GetLastEyeAdaptationExposure();
	if (ViewInfo.Family)
	{
		// A view without an eye-adaptation view state (a SceneCapture without
		// bCaptureEveryFrame/bAlwaysPersistRenderingState) runs no eye-adaptation
		// pass, and its tonemapper reads UE's default eye-adaptation buffer (1.0).
		// UE then ignores manual bias, physical camera and fixed EV100 for it, so
		// these formulas would disagree with the exposure actually applied.
		if (ViewInfo.Family->EngineShowFlags.EyeAdaptation && !ViewInfo.HasEyeAdaptationViewState())
		{
			GlobalExposure = 1.0f;
		}
		// UE gives the viewport fixed-EV override priority over the eye-adaptation
		// show flag. A manual compensation curve is evaluated by eye adaptation,
		// so retain its actual readback instead of rebuilding a bias-only exposure.
		else if (ViewInfo.Family->ExposureSettings.bFixed)
		{
			GlobalExposure = GetFixedPreTonemapExposureScale(ViewInfo);
		}
		else if (!ViewInfo.Family->EngineShowFlags.EyeAdaptation)
		{
			GlobalExposure = 1.0f;
		}
		else if (ViewInfo.FinalPostProcessSettings.AutoExposureMethod == AEM_Manual &&
			ViewInfo.FinalPostProcessSettings.AutoExposureBiasCurve == nullptr)
		{
			GlobalExposure = GetManualPreTonemapExposureScale(ViewInfo);
		}
	}
	if (!FMath::IsFinite(GlobalExposure) || GlobalExposure <= 0.0f)
	{
		// PreExposure is a storage scale and can be disabled or overridden. It
		// must never substitute for the physical camera's exposure multiplier.
		GlobalExposure = 1.0f;
	}

	return FMath::Clamp(GlobalExposure, 1.0e-8f, 1.0e8f);
}

float GetlilToonReferenceIlluminanceOffsetEV(const FSceneView& View)
{
	const float Offset = AlilToonPostProcessVolume::GetViewData(View).ReferenceIlluminanceOffsetEV +
		CVarlilToonReferenceIlluminanceOffset.GetValueOnRenderThread();
	return FMath::IsFinite(Offset)
		? FMath::Clamp(Offset, lilToon::PostProcess::MinReferenceIlluminanceOffsetEV, lilToon::PostProcess::MaxReferenceIlluminanceOffsetEV)
		: 0.0f;
}

bool IslilToonSceneIntegratedCompositeLocation(ElilToonCompositeLocation CompositeLocation)
{
	return IsSceneIntegratedCompositeLocation(CompositeLocation);
}

FlilToonTonemapCompensationInputs GatherlilToonTonemapCompensationInputs(
	const FSceneView& View,
	ElilToonCompositeLocation CompositeLocation)
{
	FlilToonTonemapCompensationInputs Out;
	const FlilToonRendererSettingsSnapshot& Settings = GetlilToonRendererSettingsSnapshot_RenderThread();
	const bool bSceneIntegrated = IsSceneIntegratedCompositeLocation(CompositeLocation);

	Out.bPreTonemapOutput = bSceneIntegrated ? 1u : 0u;
	Out.Mode = bSceneIntegrated
		? GetlilToonTonemapCompModeValue()
		: static_cast<uint32>(ElilToonPreTonemapCompositeMode::KeepAsIs);

	Out.HighlightCompression = ResolvelilToonTonemapCompFloat(
		CVarlilToonTonemapCompHighlightCompression, Settings.TonemapCompHighlightCompression, 0.0f, 1.0f);
	Out.MaxSceneIntensity = ResolvelilToonTonemapCompFloat(
		CVarlilToonTonemapCompMaxSceneIntensity, Settings.TonemapCompMaxSceneIntensity, 1.0f, 64.0f);
	Out.AdaptationLuminance = ResolvelilToonTonemapCompFloat(
		CVarlilToonTonemapCompAdaptationLuminance, Settings.TonemapCompAdaptationLuminance, 0.0f, 1.0f);
	Out.ChromaProtection = ResolvelilToonTonemapCompFloat(
		CVarlilToonTonemapCompChromaProtection, Settings.TonemapCompChromaProtection, 0.0f, 1.0f);
	Out.WhitePull = ResolvelilToonTonemapCompFloat(
		CVarlilToonTonemapCompWhitePull, Settings.TonemapCompWhitePull, 0.0f, 1.0f);
	Out.DarkChromaTaper = ResolvelilToonTonemapCompFloat(
		CVarlilToonTonemapCompDarkChromaTaper, Settings.TonemapCompDarkChromaTaper, 0.0f, 1.0f);
	Out.LookWhiteIntensity = ResolvelilToonTonemapCompFloat(
		CVarlilToonTonemapCompLookWhiteIntensity, Settings.TonemapCompLookWhiteIntensity, 1.0f, 16.0f);
	Out.LookPunch = ResolvelilToonTonemapCompFloat(
		CVarlilToonTonemapCompLookPunch, Settings.TonemapCompLookPunch, 0.0f, 1.0f);
	Out.LookVibrance = ResolvelilToonTonemapCompFloat(
		CVarlilToonTonemapCompLookVibrance, Settings.TonemapCompLookVibrance, 0.0f, 1.0f);
	Out.LookExposureFollow = ResolvelilToonTonemapCompFloat(
		CVarlilToonTonemapCompLookExposureFollow, Settings.TonemapCompLookExposureFollow, 0.0f, 1.0f);

	const FVector2D ShadowPreserve = Settings.TonemapCompShadowPreserveRange;
	Out.ShadowPreserveRange = FVector2f(
		FMath::Clamp(static_cast<float>(ShadowPreserve.X), 0.0f, 1.0f),
		FMath::Clamp(static_cast<float>(ShadowPreserve.Y), 0.0f, 1.0f));

	Out.PreExposure = bSceneIntegrated ? GetViewPreExposureScale(View) : 1.0f;
	Out.GlobalExposure = GetPreTonemapExposureScale(View, CompositeLocation);
	Out.BlueCorrection = FMath::Clamp(View.FinalPostProcessSettings.BlueCorrection, 0.0f, 1.0f);
	Out.ExpandGamut = FMath::Max(View.FinalPostProcessSettings.ExpandGamut, 0.0f);
	Out.ToneCurveAmount = FMath::Clamp(View.FinalPostProcessSettings.ToneCurveAmount, 0.0f, 1.0f);
	// The render pipeline is a project setting, so the view's H is the one its materials shade with
	// (a material with another pipeline scales its output to it, lilToonPipelineOutput.ush).
	Out.ViewShadingExposure = !bSceneIntegrated ? 1.0f
		: Settings.RenderPipeline == ElilToonRenderPipeline::HDRP ? GetlilToonCameraExposureScale(View)
		: FMath::Exp2(-GetlilToonReferenceIlluminanceOffsetEV(View));
	return Out;
}

float GetlilToonExposureScale(const FlilToonTonemapCompensationInputs& Inputs)
{
	return Inputs.bPreTonemapOutput != 0u
		? Inputs.GlobalExposure / FMath::Max(Inputs.PreExposure, 1.0e-8f)
		: 1.0f;
}

void SetlilToonTonemapCompParameters(
	FLilTonemapCompParameters& OutParameters,
	const FlilToonTonemapCompensationInputs& Inputs)
{
	OutParameters.TonemapCompMode = Inputs.Mode;
	OutParameters.bTonemapCompPreTonemapOutput = Inputs.bPreTonemapOutput;
	OutParameters.TonemapCompHighlightCompression = Inputs.HighlightCompression;
	OutParameters.TonemapCompMaxSceneIntensity = Inputs.MaxSceneIntensity;
	OutParameters.TonemapCompShadowPreserveRange = Inputs.ShadowPreserveRange;
	OutParameters.TonemapCompAdaptationLuminance = Inputs.AdaptationLuminance;
	OutParameters.TonemapCompChromaProtection = Inputs.ChromaProtection;
	OutParameters.TonemapCompWhitePull = Inputs.WhitePull;
	OutParameters.TonemapCompDarkChromaTaper = Inputs.DarkChromaTaper;
	OutParameters.TonemapCompPreExposure = Inputs.PreExposure;
	OutParameters.TonemapCompGlobalExposure = Inputs.GlobalExposure;
	OutParameters.TonemapCompBlueCorrection = Inputs.BlueCorrection;
	OutParameters.TonemapCompExpandGamut = Inputs.ExpandGamut;
	OutParameters.TonemapCompToneCurveAmount = Inputs.ToneCurveAmount;
	OutParameters.TonemapCompViewShadingExposure = Inputs.ViewShadingExposure;
}

namespace
{
// Fills the members that HeightFogCommon.ush's GetExponentialHeightFog() reads (see
// FlilToonPipelineFogEyeParameters). The view already holds the fog constants the
// renderer computed for this frame; each value goes to the slot HeightFogCommon.ush
// documents for it. Members of permutations the adapter compiles out (fog inscattering
// cubemap, sky light capture) stay zero.
void SetlilToonPipelineFogParameters(const FViewInfo& View, FlilToonPipelineFogEyeParameters& Parameters)
{
	FMemory::Memzero(Parameters);

	// Density, height falloff, start and cutoff distances of both fog terms.
	Parameters.ExponentialFogParameters = View.ExponentialFogParameters;
	Parameters.ExponentialFogParameters2 = View.ExponentialFogParameters2;
	Parameters.ExponentialFogParameters3 = View.ExponentialFogParameters3;
	// Z says whether the inscattering color comes from a cubemap. The adapter samples none
	// (PERMUTATION_SUPPORT_FOG_INSCATTERING_TEXTURE is 0), so the flat color and the
	// directional inscattering, which the shader skips while Z is set, are used.
	Parameters.ExponentialFogParameters3.Z = 0.0f;
	Parameters.EndDistance = View.FogEndDistance;

	// W is the floor of the fog transmittance: 1 minus the fog's maximum opacity.
	const float MinimumTransmittance = 1.0f - View.FogMaxOpacity;
	Parameters.ExponentialFogColorParameter = FVector4f(View.ExponentialFogColor, MinimumTransmittance);
	Parameters.SkyAtmosphereAmbientContributionColorScale = View.SkyAtmosphereAmbientContributionColorScale;

	// Directional inscattering. A negative W turns it off; otherwise W is the distance it
	// starts from, which cannot be behind the camera.
	const float DirectionalStartDistance = View.bUseDirectionalInscattering
		? FMath::Max(View.DirectionalInscatteringStartDistance, 0.0f)
		: -1.0f;
	Parameters.InscatteringLightDirection = FVector4f(FVector3f(View.InscatteringLightDirection), DirectionalStartDistance);
	// The shader raises the cosine to this power. pow(0, e) is undefined for e <= 0, so keep
	// it positive, at a value that is still a normal half-precision number.
	constexpr float MinimumLobeExponent = 1.0e-4f;
	const float LobeExponent = FMath::Max(View.DirectionalInscatteringExponent, MinimumLobeExponent);
	Parameters.DirectionalInscatteringColor = FVector4f(FVector3f(View.DirectionalInscatteringColor), LobeExponent);

	// With r.SupportExpFogMatchesVolumetricFog the height fog takes its albedo and
	// Henyey-Greenstein phase from the volumetric fog settings. The volume itself is
	// composited from the environment buffer, which carries its own start distance.
	Parameters.VolumetricFogAlbedo = View.VolumetricFogAlbedo;
	Parameters.VolumetricFogPhaseG = View.VolumetricFogPhaseG;
}
}

FUniformBufferRHIRef CreatelilToonPipelineOutputUniformBuffer(const FSceneView& View)
{
	FlilToonPipelineOutputParameters Parameters;
	const FViewInfo& ViewInfo = static_cast<const FViewInfo&>(View);
	SetlilToonPipelineFogParameters(ViewInfo, Parameters.Shared.Fog);
	if (ViewInfo.IsInstancedStereo() && IStereoRendering::IsAPrimaryView(ViewInfo) && ViewInfo.GetInstancedView())
	{
		SetlilToonPipelineFogParameters(*ViewInfo.GetInstancedView(), Parameters.Shared.FogISR);
	}
	else
	{
		Parameters.Shared.FogISR = Parameters.Shared.Fog;
	}
	SetlilToonTonemapCompParameters(Parameters.Compensation,
		GatherlilToonTonemapCompensationInputs(View,
			GetlilToonRendererSettingsSnapshot_RenderThread().CompositeLocation));
	// exp2(0) is exactly one, so views without an offset keep the previous H = 1 contract.
	Parameters.BuiltInShadingExposure = FMath::Exp2(-GetlilToonReferenceIlluminanceOffsetEV(View));
	return TUniformBufferRef<FlilToonPipelineOutputParameters>::CreateUniformBufferImmediate(
		Parameters, UniformBuffer_SingleFrame);
}

uint32 GetlilToonCompositeResolveAAMode(const FSceneView& View)
{
	const uint32 RequestedAAMode = GetAAModeValue();
	const bool bRequestedCMAA2 = RequestedAAMode == static_cast<uint32>(ElilToonAAType::CMAA2);
	const bool bRequestedRasterMSAA =
		RequestedAAMode == static_cast<uint32>(ElilToonAAType::MSAA2x) ||
		RequestedAAMode == static_cast<uint32>(ElilToonAAType::MSAA4x) ||
		RequestedAAMode == static_cast<uint32>(ElilToonAAType::MSAA8x);
	const bool bSupportsCMAA2 = View.GetFeatureLevel() >= ERHIFeatureLevel::SM6;
	const bool bSupportsRasterMSAA = View.GetFeatureLevel() >= ERHIFeatureLevel::SM5;
	if ((bRequestedCMAA2 && bSupportsCMAA2) || (bRequestedRasterMSAA && bSupportsRasterMSAA))
	{
		// The lilToon color target is already resolved by a dedicated pass.
		return static_cast<uint32>(ElilToonAAType::None);
	}
	if (bRequestedCMAA2 || bRequestedRasterMSAA)
	{
		return static_cast<uint32>(ElilToonAAType::FXAA);
	}
	return RequestedAAMode;
}

bool IslilToonPreTranslucencyCompositeActive()
{
	const auto Location = GetlilToonRendererSettingsSnapshot_RenderThread().CompositeLocation;
	return CVarEnablelilToonRenderer.GetValueOnRenderThread() != 0 &&
		IslilToonSceneIntegratedCompositeLocation(Location);
}

FScreenPassTexture AddlilToonCompositePass(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	const FPostProcessMaterialInputs& Inputs,
	ElilToonCompositeLocation CompositeLocation,
	const FlilToonViewResources* ViewResources)
{
	if (CVarEnablelilToonRenderer.GetValueOnRenderThread() == 0)
	{
		return Inputs.ReturnUntouchedSceneColorForPostProcessing(GraphBuilder);
	}

	const FScreenPassTexture SceneColor = FScreenPassTexture::CopyFromSlice(GraphBuilder, Inputs.GetInput(EPostProcessMaterialInput::SceneColor));
	if (!SceneColor.IsValid())
	{
		return Inputs.ReturnUntouchedSceneColorForPostProcessing(GraphBuilder);
	}

	const uint32 DebugView = GetDebugViewValue();
	const uint32 RequestedAAMode = GetAAModeValue();
	const bool bRequestedCMAA2 = RequestedAAMode == static_cast<uint32>(ElilToonAAType::CMAA2);
	const bool bRequestedRasterMSAA =
		RequestedAAMode == static_cast<uint32>(ElilToonAAType::MSAA2x) ||
		RequestedAAMode == static_cast<uint32>(ElilToonAAType::MSAA4x) ||
		RequestedAAMode == static_cast<uint32>(ElilToonAAType::MSAA8x);
	const bool bSupportsCMAA2 = View.GetFeatureLevel() >= ERHIFeatureLevel::SM6;
	const bool bSupportsRasterMSAA = View.GetFeatureLevel() >= ERHIFeatureLevel::SM5;
	const uint32 AAMode = ((bRequestedCMAA2 && !bSupportsCMAA2) || (bRequestedRasterMSAA && !bSupportsRasterMSAA))
		? static_cast<uint32>(ElilToonAAType::FXAA)
		: RequestedAAMode;
	const bool bUseRasterMSAA =
		bRequestedRasterMSAA &&
		bSupportsRasterMSAA;
	const bool bUseCMAA2 =
		bRequestedCMAA2 &&
		bSupportsCMAA2 &&
		DebugView == static_cast<uint32>(ElilToonDebugView::None);

	// CMAA2 reads neighbours across the texture border and treats that border as the image
	// edge, so composite into a texture of exactly this view's size. In a split-screen family
	// the texels past ViewRect belong to other views and this view never writes them.
	FScreenPassRenderTarget Output = bUseCMAA2
		? FScreenPassRenderTarget::CreateFromInput(GraphBuilder, SceneColor.Texture, SceneColor.ViewRect.Size(),
			View.GetOverwriteLoadAction(), TEXT("lilToonCompositePreCMAA2"))
		: Inputs.OverrideOutput;
	if (!Output.IsValid())
	{
		Output = FScreenPassRenderTarget::CreateFromInput(GraphBuilder, SceneColor, View.GetOverwriteLoadAction(), TEXT("lilToonComposite"));
	}

	FlilToonCompositePS::FParameters* PassParameters = GraphBuilder.AllocParameters<FlilToonCompositePS::FParameters>();
	const FScreenPassTextureViewport InputViewport(SceneColor);
	const FScreenPassTextureViewport OutputViewport(Output);
	FRDGTextureRef lilColorTexture = ViewResources && ViewResources->lilColor ? ViewResources->lilColor : SceneColor.Texture;
	const bool bHaslilViewRect =
		ViewResources &&
		ViewResources->lilColor &&
		ViewResources->lilViewRect.Width() > 0 &&
		ViewResources->lilViewRect.Height() > 0;
	// Reference Color only (Scene Integrated gets UE's depth of field): the bokeh blurs the lilToon color first, so the
	// composite and every other lilToon post process read the blurred color. Not for debug views or the Unity reference.
	if (bHaslilViewRect && DebugView == static_cast<uint32>(ElilToonDebugView::None) && !ViewResources->bReferenceTarget &&
		!IslilToonSceneIntegratedCompositeLocation(CompositeLocation))
	{
		if (FRDGTextureRef Bokeh = AddlilToonBokehPasses(
			GraphBuilder, static_cast<const FViewInfo&>(View), *ViewResources, lilColorTexture, ViewResources->lilViewRect))
		{
			lilColorTexture = Bokeh;
		}
	}
	const FScreenPassTextureViewport lilViewport(
		lilColorTexture,
		bHaslilViewRect ? ViewResources->lilViewRect : InputViewport.Rect);

	PassParameters->Input = GetScreenPassTextureViewportParameters(InputViewport);
	PassParameters->View = View.ViewUniformBuffer;
	PassParameters->SvPositionToInputTextureUV =
		FScreenTransform::ChangeTextureBasisFromTo(OutputViewport, FScreenTransform::ETextureBasis::TexelPosition, FScreenTransform::ETextureBasis::ViewportUV) *
		FScreenTransform::ChangeTextureBasisFromTo(InputViewport, FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
	PassParameters->SvPositionToLilTextureUV =
		FScreenTransform::ChangeTextureBasisFromTo(OutputViewport, FScreenTransform::ETextureBasis::TexelPosition, FScreenTransform::ETextureBasis::ViewportUV) *
		FScreenTransform::ChangeTextureBasisFromTo(lilViewport, FScreenTransform::ETextureBasis::ViewportUV, FScreenTransform::ETextureBasis::TextureUV);
	PassParameters->InputTexture = SceneColor.Texture;
	PassParameters->InputSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	PassParameters->lilColorTexture = lilColorTexture;
	PassParameters->lilDepthTexture = ViewResources && ViewResources->lilDepth ? ViewResources->lilDepth : SceneColor.Texture;
	PassParameters->lilNormalTexture = ViewResources && ViewResources->lilNormal ? ViewResources->lilNormal : SceneColor.Texture;
	PassParameters->lilLightingDebugTexture =
		ViewResources && ViewResources->lilLightingDebug ? ViewResources->lilLightingDebug : SceneColor.Texture;
	PassParameters->lilFeatureDebug0Texture =
		ViewResources && ViewResources->lilFeatureDebug0 ? ViewResources->lilFeatureDebug0 : SceneColor.Texture;
	PassParameters->lilFeatureDebug1Texture =
		ViewResources && ViewResources->lilFeatureDebug1 ? ViewResources->lilFeatureDebug1 : SceneColor.Texture;
	PassParameters->lilFeatureDebug2Texture =
		ViewResources && ViewResources->lilFeatureDebug2 ? ViewResources->lilFeatureDebug2 : SceneColor.Texture;
	PassParameters->lilBaseColorDebugTexture =
		ViewResources && ViewResources->lilBaseColorDebug ? ViewResources->lilBaseColorDebug : SceneColor.Texture;
	PassParameters->lilStencilMaskTexture =
		ViewResources && ViewResources->lilStencilMask ? ViewResources->lilStencilMask : SceneColor.Texture;
	PassParameters->lilColorSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
	PassParameters->DebugView = DebugView;
	PassParameters->AAMode = bUseCMAA2 || bUseRasterMSAA ? static_cast<uint32>(ElilToonAAType::None) : AAMode;
	PassParameters->ReferenceTarget = ViewResources && ViewResources->bReferenceTarget ? 1u : 0u;
	PassParameters->bPostTonemapSRGBOutput = GetPostTonemapSRGBOutputValue(View, CompositeLocation);
	PassParameters->FilmSlope = View.FinalPostProcessSettings.FilmSlope;
	PassParameters->FilmToe = View.FinalPostProcessSettings.FilmToe;
	PassParameters->FilmShoulder = View.FinalPostProcessSettings.FilmShoulder;
	PassParameters->FilmBlackClip = View.FinalPostProcessSettings.FilmBlackClip;
	PassParameters->FilmWhiteClip = View.FinalPostProcessSettings.FilmWhiteClip;
	const FlilToonTonemapCompensationInputs CompensationInputs = GatherlilToonTonemapCompensationInputs(View, CompositeLocation);
	SetlilToonTonemapCompParameters(PassParameters->TonemapComp, CompensationInputs);
	const bool bColorGrading =
		SetlilToonColorGradingParameters(PassParameters->ColorGrading, View, CompensationInputs);
	// Para, color cast, light wrap, diffusion and glow, like the grading, change only what the composite shows of the dedicated
	// lilToon color: not debug views and not the Unity reference target.
	FlilToonPostProcessEffectsInputs EffectInputs;
	if (DebugView == static_cast<uint32>(ElilToonDebugView::None) && bHaslilViewRect && !ViewResources->bReferenceTarget)
	{
		EffectInputs.lilColor = lilColorTexture;
		EffectInputs.lilViewRect = lilViewport.Rect;
	}
	EffectInputs.SceneColor = SceneColor;
	EffectInputs.bSceneColorSRGB = CompensationInputs.bPreTonemapOutput == 0u && PassParameters->bPostTonemapSRGBOutput != 0u;
	EffectInputs.OutputViewport = OutputViewport;
	EffectInputs.ExposureScale = GetlilToonExposureScale(CompensationInputs);
	EffectInputs.Compensation = &CompensationInputs;
	EffectInputs.ColorGrading = &PassParameters->ColorGrading;
	EffectInputs.bColorGrading = bColorGrading;
	const FlilToonPostProcessEffects Effects = AddlilToonPostProcessEffectPasses(
		GraphBuilder, static_cast<const FViewInfo&>(View), EffectInputs, PassParameters->Para, PassParameters->Background, PassParameters->Diffusion, PassParameters->Glow);
	lilToon::Renderer::Private::SetlilToonFilmLUTParameters(
		GraphBuilder, static_cast<const FViewInfo&>(View), PassParameters->FilmLUT, true);
	// Scene Integrated cancels the film curve here, once, on the blended lilToon color. The
	// tonemap debug views are display colors and go through the same inverse.
	const bool bInvertDebugColor = CompensationInputs.bPreTonemapOutput != 0u &&
		DebugView >= static_cast<uint32>(ElilToonDebugView::TonemapCompInput) &&
		DebugView <= static_cast<uint32>(ElilToonDebugView::TonemapCompHueRotation);
	lilToon::Renderer::Private::SetlilToonFilmInverseLUTParameters(
		GraphBuilder, static_cast<const FViewInfo&>(View), bInvertDebugColor, PassParameters->FilmInverseLUT);
	lilToon::Renderer::Private::SetlilToonLookWhiteParameters(
		GraphBuilder, static_cast<const FViewInfo&>(View), PassParameters->LookWhite);
	const FIntPoint lilColorExtent = ViewResources && ViewResources->lilColor
		? ViewResources->lilColor->Desc.Extent
		: SceneColor.Texture->Desc.Extent;
	PassParameters->lilColorTexelSize = FVector2f(
		lilColorExtent.X > 0 ? 1.0f / static_cast<float>(lilColorExtent.X) : 1.0f,
		lilColorExtent.Y > 0 ? 1.0f / static_cast<float>(lilColorExtent.Y) : 1.0f);
	PassParameters->bHaslilViewResources = ViewResources && ViewResources->lilColor ? 1u : 0u;
	PassParameters->bHaslilDepth = ViewResources && ViewResources->lilDepth ? 1u : 0u;
	PassParameters->bHaslilNormal = ViewResources && ViewResources->lilNormal ? 1u : 0u;
	PassParameters->bHaslilLightingDebug = ViewResources && ViewResources->lilLightingDebug ? 1u : 0u;
	PassParameters->bHaslilFeatureDebug0 = ViewResources && ViewResources->lilFeatureDebug0 ? 1u : 0u;
	PassParameters->bHaslilFeatureDebug1 = ViewResources && ViewResources->lilFeatureDebug1 ? 1u : 0u;
	PassParameters->bHaslilFeatureDebug2 = ViewResources && ViewResources->lilFeatureDebug2 ? 1u : 0u;
	PassParameters->bHaslilBaseColorDebug = ViewResources && ViewResources->lilBaseColorDebug ? 1u : 0u;
	PassParameters->bHaslilStencilMask = ViewResources && ViewResources->lilStencilMask ? 1u : 0u;
	PassParameters->RenderTargets[0] = Output.GetRenderTargetBinding();

	FlilToonCompositePS::FPermutationDomain Permutation;
	Permutation.Set<FlilToonCompositePS::FColorGradingDim>(bColorGrading);
	Permutation.Set<FlilToonCompositePS::FParaDim>(Effects.bPara);
	Permutation.Set<FlilToonCompositePS::FGlowDim>(Effects.bGlow);
	Permutation.Set<FlilToonCompositePS::FBackgroundDim>(Effects.bBackground);
	Permutation.Set<FlilToonCompositePS::FDiffusionDim>(Effects.bDiffusion);
	Permutation.Set<FlilToonCompositePS::FCancelDim>(GetlilToonCompositeCancelSet(CompensationInputs));
	TShaderMapRef<FlilToonCompositePS> PixelShader(GetGlobalShaderMap(View.GetFeatureLevel()), Permutation);
	FPixelShaderUtils::AddFullscreenPass(
		GraphBuilder,
		GetGlobalShaderMap(View.GetFeatureLevel()),
		RDG_EVENT_NAME("lilToonComposite %dx%d", Output.ViewRect.Width(), Output.ViewRect.Height()),
		PixelShader,
		PassParameters,
		Output.ViewRect);

	FScreenPassTexture CompositeOutput(Output);
	if (bUseCMAA2)
	{
		return AddlilToonCMAA2Pass(GraphBuilder, View, CompositeOutput, FScreenPassTextureViewport(SceneColor), Inputs.OverrideOutput);
	}

	return CompositeOutput;
}
