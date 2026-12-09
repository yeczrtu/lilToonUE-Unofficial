#include "lilToonRendererSettingsSnapshot.h"
#include "lilToonAmbientOcclusion.h"
#include "lilToonPlatformSupport.h"
#include "RHI.h"
#include "HAL/IConsoleManager.h"

#include "RenderingThread.h"
#include "lilToonRendererSettings.h"

namespace
{
TAutoConsoleVariable<int32> CVarTemporalAuxiliaryDepth(
	TEXT("r.lilToon.TemporalIntegration.AuxiliaryDepth"), -1,
	TEXT("TAA/TSR and motion blur auxiliary depth compatibility. -1: project settings; 0: velocity only; 1: auxiliary depth/stencil and MSAA center depth. No automatic fallback."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<int32> CVarEarlySceneDepth(
	TEXT("r.lilToon.EarlySceneDepth"), -1,
	TEXT("Scene Integrated: write opaque lilToon depth into UE scene depth around the base pass, for Lumen screen traces and other screen-space effects.\n")
	TEXT(" -1: project settings; 0: disabled; 1: enabled, restoring the original depth before lilToon renders (one extra R32F texture);\n")
	TEXT("  2: enabled without the restore (no extra memory; lilToon reads the early depth)."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<int32> CVarShadowAttenuationMode(
	TEXT("r.lilToon.UserSceneTexture.ShadowAttenuationMode"), -1,
	TEXT("-1: project settings; 0: disabled; 1: lilToon depth-writing surfaces; 2: full screen. ShadowMap only."), ECVF_RenderThreadSafe);
ElilToonShadowAttenuationExportMode ResolveAttenuationMode(const UlilToonRendererSettings& Settings)
{
	const int32 Override = CVarShadowAttenuationMode.GetValueOnGameThread();
	const int32 Value = Override < 0 ? static_cast<int32>(Settings.ShadowAttenuationExportMode) : Override;
	return Value >= 0 && Value <= 2 ? static_cast<ElilToonShadowAttenuationExportMode>(Value) : ElilToonShadowAttenuationExportMode::Disabled;
}
TAutoConsoleVariable<int32> CVarUserSceneTextureMode(
	TEXT("r.lilToon.UserSceneTexture.Mode"), -1,
	TEXT("-1: project settings; 0: normal rendering; 1: composite and export; 2: export only."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<int32> CVarUserSceneTextureColorMode(
	TEXT("r.lilToon.UserSceneTexture.ColorMode"), -1,
	TEXT("-1: project settings; 0: raw; 1: premultiplied SDR sRGB. Exports reuse MSAA, without FXAA/CMAA2."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<int32> CVarAmbientOcclusionMethod(
	TEXT("r.lilToon.AO.Method"), -1,
	TEXT("How the ambient occlusion of lilToon Post Process Volumes finds occluders. -1: project settings; 0: visibility bitmask (screen space); 1: ray traced."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<int32> CVarAmbientOcclusionQuality(
	TEXT("r.lilToon.AO.Quality"), -1,
	TEXT("Sample count of the ambient occlusion of lilToon Post Process Volumes. -1: project settings; 0: low; 1: medium; 2: high."), ECVF_RenderThreadSafe);
TAutoConsoleVariable<int32> CVarAmbientOcclusionSceneOccluders(
	TEXT("r.lilToon.AO.SceneOccluders"), -1,
	TEXT("Whether UE objects occlude lilToon pixels in the ambient occlusion of lilToon Post Process Volumes. -1: project settings; 0: lilToon surfaces only; 1: UE objects too."), ECVF_RenderThreadSafe);

ElilToonUserSceneTextureMode ResolveExportMode(const UlilToonRendererSettings& Settings)
{
	const int32 Override = CVarUserSceneTextureMode.GetValueOnGameThread();
	const int32 Value = Override < 0 ? static_cast<int32>(Settings.UserSceneTextureMode) : Override;
	return Value >= 0 && Value <= 2 ? static_cast<ElilToonUserSceneTextureMode>(Value) : ElilToonUserSceneTextureMode::Disabled;
}

FlilToonRendererSettingsSnapshot GRenderThreadSettings;
TAtomic<bool> GRequestInlineRayTracingSceneShadow = false;
TAtomic<bool> GRequestRayTracedSoftSceneShadow = false;

float ClampFinite(const float Value, const float MinValue, const float MaxValue, const float Fallback)
{
	return FMath::IsFinite(Value) ? FMath::Clamp(Value, MinValue, MaxValue) : Fallback;
}

float ClampNonNegativeFinite(const float Value, const float Fallback)
{
	return FMath::IsFinite(Value) ? FMath::Max(Value, 0.0f) : Fallback;
}

ElilToonSceneShadowMode NormalizeSceneShadowMode(const ElilToonSceneShadowMode Mode)
{
	switch (Mode)
	{
	case ElilToonSceneShadowMode::Disabled:
	case ElilToonSceneShadowMode::ScreenSpace:
	case ElilToonSceneShadowMode::InlineRayTracing:
	case ElilToonSceneShadowMode::ShadowMap:
	case ElilToonSceneShadowMode::RayTracedSoft:
		return Mode;
	default:
		return ElilToonSceneShadowMode::Disabled;
	}
}

ElilToonSceneShadowFallbackMode NormalizeFallbackMode(const ElilToonSceneShadowFallbackMode Mode)
{
	switch (Mode)
	{
	case ElilToonSceneShadowFallbackMode::Disabled:
	case ElilToonSceneShadowFallbackMode::ScreenSpace:
		return Mode;
	default:
		return ElilToonSceneShadowFallbackMode::Disabled;
	}
}
}

FlilToonRendererSettingsSnapshot FlilToonRendererSettingsSnapshot::Capture(
	const UlilToonRendererSettings* Settings, const EShaderPlatform ShaderPlatform)
{
	FlilToonRendererSettingsSnapshot Result;
	if (!Settings)
	{
		return Result;
	}

	Result.ShadowAttenuationExportMode = ResolveAttenuationMode(*Settings);
	Result.UserSceneTextureMode = ResolveExportMode(*Settings);
	const int32 ColorOverride = CVarUserSceneTextureColorMode.GetValueOnGameThread();
	const int32 ColorValue = ColorOverride < 0 ? static_cast<int32>(Settings->UserSceneTextureColorMode) : ColorOverride;
	Result.UserSceneTextureColorMode = ColorValue == 1 ? ElilToonUserSceneTextureColorMode::DisplaySRGB : ElilToonUserSceneTextureColorMode::Raw;
	Result.CompositeLocation = Settings->CompositeLocation;
	const int32 EarlySceneDepthOverride = CVarEarlySceneDepth.GetValueOnGameThread();
	Result.EarlySceneDepthMode = !lilToon::Platform::AllowsEarlySceneDepth(ShaderPlatform)
		? ElilToonEarlySceneDepthMode::Disabled
		: EarlySceneDepthOverride >= 0 && EarlySceneDepthOverride <= 2
			? static_cast<ElilToonEarlySceneDepthMode>(EarlySceneDepthOverride)
			: Settings->EarlySceneDepthMode;
	Result.AntiAliasing = Settings->AntiAliasing;
	const int32 TemporalDepthOverride = CVarTemporalAuxiliaryDepth.GetValueOnGameThread();
	Result.bTemporalDepthCompatibility = TemporalDepthOverride == 0 || TemporalDepthOverride == 1
		? TemporalDepthOverride == 1 : Settings->bTemporalDepthCompatibility;
	if (lilToon::Platform::IsAndroid(ShaderPlatform))
	{
		Result.AntiAliasing = ElilToonAAType::FXAA;
	}
	Result.bAllowRayTracingSceneShadows = lilToon::Platform::AllowsRayTracing(ShaderPlatform);
	Result.ScreenPercentageMode = Settings->ScreenPercentageMode;
	Result.ScreenPercentage = Settings->ScreenPercentage;
	Result.ScreenPercentageBasis = Settings->ScreenPercentageBasis;
	Result.CMAA2EdgeThresholdScale = Settings->CMAA2EdgeThresholdScale;
	Result.PreTonemapCompositeMode = Settings->PreTonemapCompositeMode;
	Result.TonemapCompHighlightCompression = Settings->TonemapCompHighlightCompression;
	Result.TonemapCompMaxSceneIntensity = Settings->TonemapCompMaxSceneIntensity;
	Result.TonemapCompShadowPreserveRange = Settings->TonemapCompShadowPreserveRange;
	Result.TonemapCompAdaptationLuminance = Settings->TonemapCompAdaptationLuminance;
	Result.TonemapCompChromaProtection = Settings->TonemapCompChromaProtection;
	Result.TonemapCompWhitePull = Settings->TonemapCompWhitePull;
	Result.TonemapCompDarkChromaTaper = Settings->TonemapCompDarkChromaTaper;
	Result.TonemapCompLookWhiteIntensity = Settings->TonemapCompLookWhiteIntensity;
	Result.TonemapCompLookPunch = Settings->TonemapCompLookPunch;
	Result.TonemapCompLookVibrance = Settings->TonemapCompLookVibrance;
	Result.TonemapCompLookExposureFollow = Settings->TonemapCompLookExposureFollow;

	Result.MaxAdditionalLights = Settings->MaxAdditionalLights;
	Result.RenderPipeline = static_cast<uint8>(Settings->RenderPipeline) <= 2u ? Settings->RenderPipeline : ElilToonRenderPipeline::BuiltIn;
	Result.ReferenceIlluminanceLux = FMath::IsFinite(Settings->ReferenceIlluminanceLux) && Settings->ReferenceIlluminanceLux > 0.0f ? FMath::Max(Settings->ReferenceIlluminanceLux, 0.0001f) : 3.14f;
	Result.MainDirectionalLightIntensityScale = Settings->MainDirectionalLightIntensityScale;
	// Input SH gain must precede direction evaluation and HDRP indirect-color
	// normalization. Keep the independent post-evaluation controls unchanged.
	Result.EnvironmentSHBoost = ClampNonNegativeFinite(Settings->EnvironmentSHBoost, 1.0f);
	Result.EnvironmentDirectStrength = ClampNonNegativeFinite(Settings->EnvironmentDirectStrength, 1.0f);
	Result.EnvironmentIndirectStrength = ClampNonNegativeFinite(Settings->EnvironmentIndirectStrength, 1.0f);
	Result.AdditionalLightIntensityScale = Settings->AdditionalLightIntensityScale;
	Result.bUseMaterialMainLightFallback = Settings->bUseMaterialMainLightFallback;

	Result.bReceiveSceneShadows = Settings->bReceiveSceneShadows;
	Result.SceneShadowMode = NormalizeSceneShadowMode(Settings->SceneShadowMode);
	Result.ShadowMap = Settings->ShadowMap;
	Result.ShadowMap.Sanitize();
	Result.SceneShadowStrength = ClampFinite(Settings->SceneShadowStrength, 0.0f, 1.0f, 1.0f);
	Result.SceneShadowTraceDistance = ClampNonNegativeFinite(Settings->SceneShadowTraceDistance, 3000.0f);
	Result.ScreenSpaceDepthBias = ClampFinite(Settings->ScreenSpaceDepthBias, 0.0f, 100.0f, 0.1f);
	Result.ScreenSpaceStepCount = FMath::Clamp(Settings->ScreenSpaceStepCount, 1, 16);
	Result.RayTracingSamplesPerPixel = FMath::Clamp(Settings->RayTracingSamplesPerPixel, 1, 16);
	Result.RayTracingNormalBias = ClampFinite(Settings->RayTracingNormalBias, 0.0f, 100.0f, 0.1f);
	Result.RayTracingSlopeBias = ClampFinite(Settings->RayTracingSlopeBias, 0.0f, 100.0f, 0.5f);
	Result.RayTracingFilterPassCount = FMath::Clamp(Settings->RayTracingFilterPassCount, 0, 4);
	Result.RayTracingResolutionScale = ClampFinite(Settings->RayTracingResolutionScale, 0.25f, 1.0f, 1.0f);
	Result.RayTracingFallbackMode = NormalizeFallbackMode(Settings->RayTracingFallbackMode);
	Result.bCastSceneShadows = Settings->bCastSceneShadows;
	Result.bCopySceneDepthTolilDepth = Settings->bCopySceneDepthTolilDepth;
	const int32 AmbientOcclusionMethodOverride = CVarAmbientOcclusionMethod.GetValueOnGameThread();
	Result.AmbientOcclusionMethod = NormalizelilToonAmbientOcclusionMethod(
		AmbientOcclusionMethodOverride >= 0 ? AmbientOcclusionMethodOverride : static_cast<int32>(Settings->AmbientOcclusionMethod));
	const int32 AmbientOcclusionQualityOverride = CVarAmbientOcclusionQuality.GetValueOnGameThread();
	Result.AmbientOcclusionQuality = NormalizelilToonAmbientOcclusionQuality(
		AmbientOcclusionQualityOverride >= 0 ? AmbientOcclusionQualityOverride : static_cast<int32>(Settings->AmbientOcclusionQuality));
	const int32 AmbientOcclusionSceneOccludersOverride = CVarAmbientOcclusionSceneOccluders.GetValueOnGameThread();
	Result.bAmbientOcclusionSceneOccluders = AmbientOcclusionSceneOccludersOverride == 0 || AmbientOcclusionSceneOccludersOverride == 1
		? AmbientOcclusionSceneOccludersOverride == 1 : Settings->bAmbientOcclusionSceneOccluders;
	Result.bAmbientOcclusionAllowed = IslilToonAmbientOcclusionAllowed();
	Result.bEnableDebugViews = Settings->bEnableDebugViews;
	Result.DebugView = Settings->DebugView;
	return Result;
}

bool IslilToonUserSceneTextureRequested_GameThread()
{
	const auto& Settings = *GetDefault<UlilToonRendererSettings>();
	return ResolveExportMode(Settings) != ElilToonUserSceneTextureMode::Disabled ||
		(Settings.SceneShadowMode == ElilToonSceneShadowMode::ShadowMap &&
		 ResolveAttenuationMode(Settings) != ElilToonShadowAttenuationExportMode::Disabled);
}

FlilToonRendererSettingsSnapshot QueuelilToonRendererSettingsSnapshotUpdate_GameThread(const EShaderPlatform ShaderPlatform)
{
	check(IsInGameThread());
	const FlilToonRendererSettingsSnapshot Snapshot =
		FlilToonRendererSettingsSnapshot::Capture(GetDefault<UlilToonRendererSettings>(), ShaderPlatform);
	GRequestInlineRayTracingSceneShadow.Store(
		Snapshot.RequestsInlineRayTracingSceneShadow());
	GRequestRayTracedSoftSceneShadow.Store(
		Snapshot.RequestsRayTracedSoftSceneShadow());
	ENQUEUE_RENDER_COMMAND(UpdatelilToonRendererSettingsSnapshot)(
		[Snapshot](FRHICommandListImmediate&)
		{
			GRenderThreadSettings = Snapshot;
		});
	return Snapshot;
}

bool ShouldRequestlilToonInlineRayTracingSceneShadow_AnyThread()
{
	return GRequestInlineRayTracingSceneShadow.Load();
}

bool ShouldRequestlilToonRayTracedSoftSceneShadow_AnyThread()
{
	return GRequestRayTracedSoftSceneShadow.Load();
}

bool ShouldRequestlilToonRayTracingSceneShadow_AnyThread()
{
	return ShouldRequestlilToonInlineRayTracingSceneShadow_AnyThread() ||
		ShouldRequestlilToonRayTracedSoftSceneShadow_AnyThread();
}

const FlilToonRendererSettingsSnapshot& GetlilToonRendererSettingsSnapshot_RenderThread()
{
	check(IsInRenderingThread() || IsInParallelRenderingThread());
	return GRenderThreadSettings;
}
