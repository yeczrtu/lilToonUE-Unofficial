#pragma once

#include "CoreMinimal.h"
#include "RHIFeatureLevel.h"
#include "RHIShaderPlatform.h"
#include "lilToonTypes.h"
#include "lilToonShadowMapSettings.h"

class UlilToonRendererSettings;

/**
 * Plain-data copy of the renderer settings used by render-thread code.
 *
 * UDeveloperSettings is mutable editor/game-thread state.  It must not be
 * dereferenced by render passes while the editor can update it.  The scene
 * view extension captures this structure once per view family and queues it
 * to the render thread before the family's render commands.
 */
struct FlilToonRendererSettingsSnapshot
{
	ElilToonShadowAttenuationExportMode ShadowAttenuationExportMode = ElilToonShadowAttenuationExportMode::Disabled;
	ElilToonUserSceneTextureMode UserSceneTextureMode = ElilToonUserSceneTextureMode::Disabled;
	ElilToonUserSceneTextureColorMode UserSceneTextureColorMode = ElilToonUserSceneTextureColorMode::Raw;
	ElilToonCompositeLocation CompositeLocation = ElilToonCompositeLocation::ReferenceColor;
	/** Project setting with r.lilToon.EarlySceneDepth applied; Disabled on unsupported platforms. */
	ElilToonEarlySceneDepthMode EarlySceneDepthMode = ElilToonEarlySceneDepthMode::Disabled;
	ElilToonAAType AntiAliasing = ElilToonAAType::None;
	bool bTemporalDepthCompatibility = false;
	ElilToonScreenPercentageMode ScreenPercentageMode = ElilToonScreenPercentageMode::FollowMain;
	float ScreenPercentage = 100.0f;
	ElilToonScreenPercentageBasis ScreenPercentageBasis = ElilToonScreenPercentageBasis::PrimaryView;
	float CMAA2EdgeThresholdScale = 0.25f;
	ElilToonPreTonemapCompositeMode PreTonemapCompositeMode = ElilToonPreTonemapCompositeMode::AdaptiveOkLCh;
	float TonemapCompHighlightCompression = 0.0f;
	float TonemapCompMaxSceneIntensity = 64.0f;
	FVector2D TonemapCompShadowPreserveRange = FVector2D(0.0, 0.2);
	float TonemapCompAdaptationLuminance = 0.5f;
	float TonemapCompChromaProtection = 0.8f;
	float TonemapCompWhitePull = 0.5f;
	float TonemapCompDarkChromaTaper = 0.65f;
	float TonemapCompLookWhiteIntensity = 3.5f;
	float TonemapCompLookPunch = 0.5f;
	float TonemapCompLookVibrance = 0.2f;
	float TonemapCompLookExposureFollow = 1.0f;

	ElilToonRenderPipeline RenderPipeline = ElilToonRenderPipeline::BuiltIn;
	float ReferenceIlluminanceLux = 3.14f;
	int32 MaxAdditionalLights = 32;
	float MainDirectionalLightIntensityScale = 1.0f;
	// Input coefficient gain is separate from the post-evaluation per-side gains.
	float EnvironmentSHBoost = 1.0f;
	float EnvironmentDirectStrength = 1.0f;
	float EnvironmentIndirectStrength = 1.0f;
	float AdditionalLightIntensityScale = 1.0f;
	bool bUseMaterialMainLightFallback = true;

	bool bReceiveSceneShadows = true;
	bool bAllowRayTracingSceneShadows = true;
	ElilToonSceneShadowMode SceneShadowMode = ElilToonSceneShadowMode::Disabled;
	FlilToonShadowMapSettings ShadowMap;
	float SceneShadowStrength = 1.0f;
	float SceneShadowTraceDistance = 3000.0f;
	float ScreenSpaceDepthBias = 0.1f;
	int32 ScreenSpaceStepCount = 16;
	int32 RayTracingSamplesPerPixel = 4;
	float RayTracingNormalBias = 0.1f;
	float RayTracingSlopeBias = 0.5f;
	int32 RayTracingFilterPassCount = 2;
	float RayTracingResolutionScale = 1.0f;
	ElilToonSceneShadowFallbackMode RayTracingFallbackMode = ElilToonSceneShadowFallbackMode::Disabled;

	bool bCastSceneShadows = true;
	bool bCopySceneDepthTolilDepth = true;

	/** Project settings with r.lilToon.AO.Method, r.lilToon.AO.Quality and r.lilToon.AO.SceneOccluders applied. */
	ElilToonAmbientOcclusionMethod AmbientOcclusionMethod = ElilToonAmbientOcclusionMethod::VisibilityBitmask;
	ElilToonAmbientOcclusionQuality AmbientOcclusionQuality = ElilToonAmbientOcclusionQuality::Medium;
	bool bAmbientOcclusionSceneOccluders = true;
	/** r.lilToon.PostProcess.AmbientOcclusion. */
	bool bAmbientOcclusionAllowed = true;

	bool bEnableDebugViews = false;
	ElilToonDebugView DebugView = ElilToonDebugView::None;

	static FlilToonRendererSettingsSnapshot Capture(const UlilToonRendererSettings* Settings, EShaderPlatform ShaderPlatform);

	bool ShouldWriteDebugOutputs(ERHIFeatureLevel::Type FeatureLevel) const
	{
		const uint32 ViewValue = GetDebugViewValue();
		const bool bNeedsExpandedTargets =
			(ViewValue >= 1u && ViewValue <= 9u) ||
			(ViewValue >= 13u && ViewValue <= 25u) ||
			(ViewValue >= 28u && ViewValue <= 42u) ||
			(ViewValue >= 48u && ViewValue <= 52u);
		return FeatureLevel >= ERHIFeatureLevel::SM6 &&
			bNeedsExpandedTargets;
	}

	uint32 GetDebugViewValue() const
	{
		return bEnableDebugViews
			? static_cast<uint32>(DebugView) : static_cast<uint32>(ElilToonDebugView::None);
	}

	bool RequestsInlineRayTracingSceneShadow() const
	{
		return bAllowRayTracingSceneShadows && bReceiveSceneShadows &&
			SceneShadowStrength > 0.0f &&
			SceneShadowMode == ElilToonSceneShadowMode::InlineRayTracing;
	}

	bool RequestsRayTracedSoftSceneShadow() const
	{
		return bAllowRayTracingSceneShadows && bReceiveSceneShadows &&
			SceneShadowStrength > 0.0f &&
			SceneShadowMode == ElilToonSceneShadowMode::RayTracedSoft;
	}

	bool RequestsRayTracingSceneShadow() const
	{
		return RequestsInlineRayTracingSceneShadow() ||
			RequestsRayTracedSoftSceneShadow();
	}

	/**
	 * The ambient occlusion would trace rays. Whether a view family needs the ray tracing scene for it also depends on
	 * the lilToon Post Process Volumes of its views.
	 */
	bool RequestsRayTracedAmbientOcclusion() const
	{
		return bAmbientOcclusionAllowed &&
			AmbientOcclusionMethod == ElilToonAmbientOcclusionMethod::RayTraced;
	}
};

/** Used by editor view activation before the family snapshot is queued. */
bool IslilToonUserSceneTextureRequested_GameThread();

/** Capture the CDO on the game thread and enqueue a render-thread update. */
FlilToonRendererSettingsSnapshot QueuelilToonRendererSettingsSnapshotUpdate_GameThread(EShaderPlatform ShaderPlatform);

/** Access only from render-thread renderer callbacks. */
const FlilToonRendererSettingsSnapshot& GetlilToonRendererSettingsSnapshot_RenderThread();

/** Thread-safe policy bit for engine callbacks which may run outside the render thread. */
bool ShouldRequestlilToonInlineRayTracingSceneShadow_AnyThread();

/** Thread-safe policy bit for the high-quality ray-traced soft-shadow backend. */
bool ShouldRequestlilToonRayTracedSoftSceneShadow_AnyThread();

/** True when either ray-tracing scene-shadow backend needs the UE ray-tracing scene. */
bool ShouldRequestlilToonRayTracingSceneShadow_AnyThread();
