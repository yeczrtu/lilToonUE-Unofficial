#include "lilToonRendererSettings.h"

#include "lilToonRayTracing.h"
#include "UObject/UnrealType.h"

#if WITH_EDITOR
#include "lilToonSkeletalMeshComponent.h"
#include "ComponentReregisterContext.h"
#include "Engine/World.h"
#include "UObject/UObjectIterator.h"
#endif

namespace
{
constexpr float DefaultScreenSpaceDepthBias = 0.1f;
constexpr int32 DefaultScreenSpaceStepCount = 16;
constexpr int32 DefaultRayTracingSamplesPerPixel = 4;
constexpr float DefaultRayTracingNormalBias = 0.1f;
constexpr float DefaultRayTracingSlopeBias = 0.5f;
constexpr int32 DefaultRayTracingFilterPassCount = 2;
constexpr float DefaultRayTracingResolutionScale = 1.0f;
constexpr float DefaultEnvironmentStrength = 1.0f;

float NormalizeReferenceIlluminance(const float Value)
{
	return FMath::IsFinite(Value) && Value > 0.0f ? FMath::Max(Value, 0.0001f) : 3.14f;
}

float NormalizeEnvironmentStrength(const float Value)
{
	return FMath::IsFinite(Value) ? FMath::Max(Value, 0.0f) : DefaultEnvironmentStrength;
}

float ClampFinite(const float Value, const float MinValue, const float MaxValue, const float Fallback)
{
	return FMath::IsFinite(Value) ? FMath::Clamp(Value, MinValue, MaxValue) : Fallback;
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

ElilToonCompositeLocation ValidateCompositeLocation(const ElilToonCompositeLocation Location)
{
	switch (Location)
	{
	case ElilToonCompositeLocation::SceneIntegrated:
	case ElilToonCompositeLocation::ReferenceColor:
		return Location;
	default:
		return ElilToonCompositeLocation::ReferenceColor;
	}
}

void PublishSceneShadowCasterPolicy(const UlilToonRendererSettings& Settings)
{
	if (Settings.HasAnyFlags(RF_ClassDefaultObject) && IsInGameThread())
	{
		lilToon::RayTracing::SetSceneShadowCasterPolicy_GameThread(
			Settings.bCastSceneShadows,
			Settings.SceneShadowMode == ElilToonSceneShadowMode::RayTracedSoft);
	}
}

#if WITH_EDITOR
void RefreshEditorPreviewComponents(const UlilToonRendererSettings& Settings)
{
	if (!Settings.HasAnyFlags(RF_ClassDefaultObject) || !IsInGameThread() ||
		!GIsRunning || !UObjectInitialized() || IsEngineExitRequested())
	{
		return;
	}

	TArray<UActorComponent*> Components;
	for (TObjectIterator<UlilToonSkeletalMeshComponent> It; It; ++It)
	{
		const UWorld* World = It->GetWorld();
		// Use the authored path here so disabling the option also finds
		// components that are currently using the preview fallback.
		if (!It->IsTemplate() && It->IsRegistered() && World &&
			World->WorldType == EWorldType::EditorPreview &&
			It->GetRenderPath() == ElilToonRenderPath::DedicatedReference)
		{
			Components.Add(*It);
		}
	}

	// Registration restores source materials and rebuilds preview MIDs,
	// lighting, PSOs and scene proxies without changing the authored path.
	FMultiComponentReregisterContext ReregisterContext(Components);
}
#endif
}

UlilToonRendererSettings::UlilToonRendererSettings()
{
	ApplyNativeDefaults(*this);
}

void UlilToonRendererSettings::PostInitProperties()
{
	Super::PostInitProperties();
	NormalizeValues();
	PublishSceneShadowCasterPolicy(*this);
}

void UlilToonRendererSettings::PostReloadConfig(FProperty* PropertyThatWasLoaded)
{
	Super::PostReloadConfig(PropertyThatWasLoaded);
	NormalizeValues();
	PublishSceneShadowCasterPolicy(*this);
#if WITH_EDITOR
	if (!PropertyThatWasLoaded || PropertyThatWasLoaded->GetFName() ==
		GET_MEMBER_NAME_CHECKED(UlilToonRendererSettings, bUseUEStandardMaterialsInEditorPreviews))
	{
		RefreshEditorPreviewComponents(*this);
	}
#endif
}

#if WITH_EDITOR
void UlilToonRendererSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	NormalizeValues();
	PublishSceneShadowCasterPolicy(*this);
	if (PropertyChangedEvent.GetPropertyName().IsNone() || PropertyChangedEvent.GetPropertyName() ==
		GET_MEMBER_NAME_CHECKED(UlilToonRendererSettings, bUseUEStandardMaterialsInEditorPreviews))
	{
		RefreshEditorPreviewComponents(*this);
	}
	// UDeveloperSettings broadcasts its change notification from the base
	// implementation. Publish only the normalized value and matching caster
	// policy to observers.
	Super::PostEditChangeProperty(PropertyChangedEvent);
}
#endif

void UlilToonRendererSettings::NormalizeValues()
{
	if (static_cast<uint8>(RenderPipeline) > 2u) RenderPipeline = ElilToonRenderPipeline::BuiltIn;
	ReferenceIlluminanceLux = NormalizeReferenceIlluminance(ReferenceIlluminanceLux);
	EnvironmentSHBoost = NormalizeEnvironmentStrength(EnvironmentSHBoost);
	EnvironmentDirectStrength = NormalizeEnvironmentStrength(EnvironmentDirectStrength);
	EnvironmentIndirectStrength = NormalizeEnvironmentStrength(EnvironmentIndirectStrength);
	if (static_cast<uint8>(ShadowAttenuationExportMode) > 2u) ShadowAttenuationExportMode = ElilToonShadowAttenuationExportMode::Disabled;
	CompositeLocation = ValidateCompositeLocation(CompositeLocation);
	EarlySceneDepthMode = NormalizelilToonEarlySceneDepthMode(static_cast<int32>(EarlySceneDepthMode));
	TonemapperMode = NormalizelilToonTonemapperMode(static_cast<int32>(TonemapperMode));
	if (static_cast<uint8>(UserSceneTextureMode) > 2u) UserSceneTextureMode = ElilToonUserSceneTextureMode::Disabled;
	if (static_cast<uint8>(UserSceneTextureColorMode) > 1u) UserSceneTextureColorMode = ElilToonUserSceneTextureColorMode::Raw;
	PreTonemapCompositeMode = NormalizelilToonPreTonemapCompositeMode(static_cast<int32>(PreTonemapCompositeMode));
	SceneShadowMode = NormalizeSceneShadowMode(SceneShadowMode);
	ScreenSpaceDepthBias = ClampFinite(ScreenSpaceDepthBias, 0.0f, 100.0f, DefaultScreenSpaceDepthBias);
	ScreenSpaceStepCount = FMath::Clamp(ScreenSpaceStepCount, 1, 16);
	RayTracingSamplesPerPixel = FMath::Clamp(RayTracingSamplesPerPixel, 1, 16);
	RayTracingNormalBias = ClampFinite(RayTracingNormalBias, 0.0f, 100.0f, DefaultRayTracingNormalBias);
	RayTracingSlopeBias = ClampFinite(RayTracingSlopeBias, 0.0f, 100.0f, DefaultRayTracingSlopeBias);
	RayTracingFilterPassCount = FMath::Clamp(RayTracingFilterPassCount, 0, 4);
	RayTracingResolutionScale = ClampFinite(RayTracingResolutionScale, 0.25f, 1.0f, DefaultRayTracingResolutionScale);
	RayTracingFallbackMode = NormalizeFallbackMode(RayTracingFallbackMode);
	AmbientOcclusionMethod = NormalizelilToonAmbientOcclusionMethod(static_cast<int32>(AmbientOcclusionMethod));
	AmbientOcclusionQuality = NormalizelilToonAmbientOcclusionQuality(static_cast<int32>(AmbientOcclusionQuality));
}

void UlilToonRendererSettings::ApplyNativeDefaults(UlilToonRendererSettings& Settings)
{
	Settings.bTemporalDepthCompatibility = false;
	Settings.ShadowAttenuationExportMode = ElilToonShadowAttenuationExportMode::Disabled;
	Settings.UserSceneTextureMode = ElilToonUserSceneTextureMode::Disabled;
	Settings.UserSceneTextureColorMode = ElilToonUserSceneTextureColorMode::Raw;
	Settings.bUseUEStandardMaterialsInEditorPreviews = false;
	Settings.CompositeLocation = ElilToonCompositeLocation::ReferenceColor;
	Settings.EarlySceneDepthMode = ElilToonEarlySceneDepthMode::Restore;
	Settings.TonemapperMode = ElilToonTonemapperMode::UEStandard;
	Settings.AntiAliasing = ElilToonAAType::None;
	Settings.ScreenPercentageMode = ElilToonScreenPercentageMode::FollowMain;
	Settings.ScreenPercentage = 100.0f;
	Settings.ScreenPercentageBasis = ElilToonScreenPercentageBasis::PrimaryView;
	Settings.CMAA2EdgeThresholdScale = 0.25f;
	Settings.PreTonemapCompositeMode = ElilToonPreTonemapCompositeMode::AdaptiveOkLCh;
	Settings.TonemapCompHighlightCompression = 0.0f;
	Settings.TonemapCompMaxSceneIntensity = 64.0f;
	Settings.TonemapCompShadowPreserveRange = FVector2D(0.0, 0.2);
	Settings.TonemapCompAdaptationLuminance = 0.5f;
	Settings.TonemapCompChromaProtection = 0.8f;
	Settings.TonemapCompWhitePull = 0.5f;
	Settings.TonemapCompDarkChromaTaper = 0.65f;
	Settings.TonemapCompLookWhiteIntensity = 3.5f;
	Settings.TonemapCompLookPunch = 0.5f;
	Settings.TonemapCompLookVibrance = 0.2f;
	Settings.TonemapCompLookExposureFollow = 1.0f;
	Settings.UnityPackageFallbackSourceColorSpace = ElilToonSourceUnityColorSpace::Linear;
	Settings.bUnityPackagePreferGammaFallbackWhenProjectSettingsMissing = false;
	Settings.bUnityPackageCreateAnimatorBlueprints = false;
	Settings.bUnityPackageCreateHumanoidRetargetAssets = false;
	Settings.bUnityPackageCreateHumanoidControlRig = true;
	Settings.bUnityPackageCreateSecondaryMotionControlRig = true;
	Settings.UnityPackageSecondaryMotionConverter = ElilToonSecondaryMotionConverter::ControlRigDynamics;
	Settings.UnityPackageShaderSearchDirectories.Reset();
	Settings.bUnityPackageResolveReferencesAcrossImports = true;
	Settings.UnityPackageReferenceRoot.Path = TEXT("/Game/lilToonUnityRefs");
	Settings.RenderPipeline = ElilToonRenderPipeline::BuiltIn;
	Settings.ReferenceIlluminanceLux = 3.14f;
	Settings.MaxAdditionalLights = 32;
	Settings.MainDirectionalLightIntensityScale = 1.0f;
	Settings.EnvironmentSHBoost = DefaultEnvironmentStrength;
	Settings.EnvironmentDirectStrength = DefaultEnvironmentStrength;
	Settings.EnvironmentIndirectStrength = DefaultEnvironmentStrength;
	Settings.AdditionalLightIntensityScale = 1.0f;
	Settings.bUseMaterialMainLightFallback = true;
	Settings.bReceiveSceneShadows = true;
	Settings.SceneShadowMode = ElilToonSceneShadowMode::Disabled;
	Settings.SceneShadowStrength = 1.0f;
	Settings.ShadowMap = FlilToonShadowMapSettings();
	Settings.SceneShadowTraceDistance = 3000.0f;
	Settings.ScreenSpaceDepthBias = DefaultScreenSpaceDepthBias;
	Settings.ScreenSpaceStepCount = DefaultScreenSpaceStepCount;
	Settings.RayTracingSamplesPerPixel = DefaultRayTracingSamplesPerPixel;
	Settings.RayTracingNormalBias = DefaultRayTracingNormalBias;
	Settings.RayTracingSlopeBias = DefaultRayTracingSlopeBias;
	Settings.RayTracingFilterPassCount = DefaultRayTracingFilterPassCount;
	Settings.RayTracingResolutionScale = DefaultRayTracingResolutionScale;
	Settings.RayTracingFallbackMode = ElilToonSceneShadowFallbackMode::Disabled;
	Settings.bCastSceneShadows = true;
	Settings.AmbientOcclusionMethod = ElilToonAmbientOcclusionMethod::VisibilityBitmask;
	Settings.AmbientOcclusionQuality = ElilToonAmbientOcclusionQuality::Medium;
	Settings.bAmbientOcclusionSceneOccluders = true;
	Settings.bCopySceneDepthTolilDepth = true;
	Settings.bEnableDebugViews = false;
	Settings.DebugView = ElilToonDebugView::None;
}

FName UlilToonRendererSettings::GetCategoryName() const
{
	return TEXT("Plugins");
}

#if WITH_EDITOR
FText UlilToonRendererSettings::GetSectionText() const
{
	return NSLOCTEXT("lilToonUE", "lilToonRendererSettingsSection", "lilToon Renderer");
}

FText UlilToonRendererSettings::GetSectionDescription() const
{
	return NSLOCTEXT("lilToonUE", "lilToonRendererSettingsDescription", "Controls lilToonUE rendering, SceneColor compositing, and scene-wide tonemapping.");
}
#endif

