#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "lilToonSecondaryMotion.h"
#include "lilToonTypes.h"
#include "lilToonShadowMapSettings.h"
#include "lilToonRendererSettings.generated.h"

UCLASS(config = Engine, defaultconfig, meta = (DisplayName = "lilToon Renderer"))
class LILTOONRUNTIME_API UlilToonRendererSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UlilToonRendererSettings();

	static void ApplyNativeDefaults(UlilToonRendererSettings& Settings);

	virtual void PostInitProperties() override;
	virtual void PostReloadConfig(FProperty* PropertyThatWasLoaded) override;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Rendering", meta = (DisplayName = "Composite Mode", ToolTip = "Scene Integrated inserts lilToon into the UE scene pipeline. Reference Color composites after UE tonemapping to preserve the authored lilToon look."))
	ElilToonCompositeLocation CompositeLocation;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Rendering", meta = (DisplayName = "Early Scene Depth", EditCondition = "CompositeLocation == ElilToonCompositeLocation::SceneIntegrated", ToolTip = "Lets opaque lilToon surfaces take part in Lumen screen traces, SSR, short-range AO and contact shadows, by writing their depth into UE scene depth around the base pass. UE skips the base pass and lighting of what the character hides. Only pixels that the composite covers completely are affected. r.lilToon.EarlySceneDepth overrides this setting."))
	ElilToonEarlySceneDepthMode EarlySceneDepthMode;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Tonemapper", meta = (DisplayName = "Mode", ToolTip = "Selects the scene-wide SDR tonemapper. UE Standard uses the original UE rendering path. Independent of lilToon rendering and tonemap compensation. Supported on Win64 desktop views."))
	ElilToonTonemapperMode TonemapperMode;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Rendering|User Scene Texture", meta = (DisplayName = "Output Mode", ToolTip = "Publishes lilToonColor for post process materials. Export Only also skips automatic scene color compositing and scene depth writeback. Requires a supported desktop post process view."))
	ElilToonUserSceneTextureMode UserSceneTextureMode;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Rendering|User Scene Texture", meta = (DisplayName = "Export Color", EditCondition = "UserSceneTextureMode != ElilToonUserSceneTextureMode::Disabled", ToolTip = "Raw preserves the resolved buffer. Display converts unpremultiplied RGB to SDR sRGB and premultiplies again. Both preserve alpha and reuse MSAA; exported textures do not include FXAA or CMAA2."))
	ElilToonUserSceneTextureColorMode UserSceneTextureColorMode;

	/** Main directional CSM attenuation, independent of material/component Receive Shadows. */
	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Rendering|User Scene Texture", meta = (ToolTip = "Publishes lilToonMainLightAttenuation (R: 1 lit, 0 shadowed). Requires ShadowMap mode. Single sample R8; MSAA depth uses sample zero."))
	ElilToonShadowAttenuationExportMode ShadowAttenuationExportMode;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Rendering")
	ElilToonAAType AntiAliasing;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Rendering|Temporal AA", meta = (DisplayName = "Use Auxiliary Depth (Compatibility)", EditCondition = "CompositeLocation == ElilToonCompositeLocation::SceneIntegrated", ToolTip = "Enable only if TAA/TSR or motion blur shows artifacts with overlapping coplanar surfaces, custom stencil/depth bias, or MSAA edges. Off reuses the rendered depth and allocates only single-sample velocity. On restores auxiliary depth/stencil and MSAA center-depth correction. r.lilToon.TemporalIntegration.AuxiliaryDepth overrides this setting."))
	bool bTemporalDepthCompatibility;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Rendering")
	ElilToonScreenPercentageMode ScreenPercentageMode;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Rendering", meta = (ClampMin = "1.0", ClampMax = "400.0", UIMin = "25.0", UIMax = "200.0", EditCondition = "ScreenPercentageMode == ElilToonScreenPercentageMode::Manual", ToolTip = "Dedicated lilToon screen percentage. 100 matches the selected basis resolution. r.lilToon.ScreenPercentage can override this at runtime."))
	float ScreenPercentage;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Rendering", meta = (EditCondition = "ScreenPercentageMode == ElilToonScreenPercentageMode::Manual", ToolTip = "PrimaryView applies the percentage on top of the main renderer resolution. SecondaryView applies it on top of the output/secondary view size."))
	ElilToonScreenPercentageBasis ScreenPercentageBasis;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Rendering", meta = (ClampMin = "0.25", ClampMax = "1.0", UIMin = "0.25", UIMax = "1.0", EditCondition = "AntiAliasing == ElilToonAAType::CMAA2", ToolTip = "Scales CMAA2 edge detection threshold. Lower values catch more thin toon outline stair steps while keeping the official CMAA2 shader path."))
	float CMAA2EdgeThresholdScale;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Color|Tonemap Compensation", meta = (DisplayName = "Tonemap Compensation Mode", EditCondition = "CompositeLocation == ElilToonCompositeLocation::SceneIntegrated", ToolTip = "Controls how display-referred lilToon color is prepared before UE tonemapping. Film ToneMap Inverse (Pure) applies UE's inverse directly. Film ToneMap Inverse (Blend) blends that inverse with the authored color in OkLab, by exposure. Adaptive OkLCh keeps the authored hue and adapts lightness and chroma to the view's film response. Toon Look puts appearance first: it keeps bright colors as authored, deepens darks with the view's own film curve and adds vibrance. Both show their target through an inverse of the film curve that is baked into a table."))
	ElilToonPreTonemapCompositeMode PreTonemapCompositeMode;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Color|Tonemap Compensation", meta = (ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0", EditCondition = "CompositeLocation == ElilToonCompositeLocation::SceneIntegrated && PreTonemapCompositeMode == ElilToonPreTonemapCompositeMode::AdaptiveOkLCh", ToolTip = "Widens the highlight roll-off toward the film curve white point. 0 clips hard at the maximum reachable display value, 1 starts rolling off early for smoother highlights."))
	float TonemapCompHighlightCompression;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Color|Tonemap Compensation", meta = (ClampMin = "1.0", ClampMax = "64.0", UIMin = "1.0", UIMax = "64.0", EditCondition = "CompositeLocation == ElilToonCompositeLocation::SceneIntegrated && (PreTonemapCompositeMode == ElilToonPreTonemapCompositeMode::AdaptiveOkLCh || PreTonemapCompositeMode == ElilToonPreTonemapCompositeMode::ToonLook)", ToolTip = "Upper bound of the scene-referred intensity produced by the inverse tone mapping (before exposure). Limits bloom blow-out from restored highlights, and in Toon Look from colors brighter than authored white."))
	float TonemapCompMaxSceneIntensity;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Color|Tonemap Compensation", meta = (EditCondition = "CompositeLocation == ElilToonCompositeLocation::SceneIntegrated && PreTonemapCompositeMode == ElilToonPreTonemapCompositeMode::AdaptiveOkLCh", ToolTip = "Oklab lightness range (X=start, Y=end) where lightness adaptation fades out to protect dark toon shading from lifting."))
	FVector2D TonemapCompShadowPreserveRange;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Color|Tonemap Compensation", meta = (DisplayName = "Adaptation Luminance (Beta L)", ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0", EditCondition = "CompositeLocation == ElilToonCompositeLocation::SceneIntegrated && (PreTonemapCompositeMode == ElilToonPreTonemapCompositeMode::AdaptiveOkLCh)", ToolTip = "Adaptive OkLCh: how much the toon lightness adapts after the exposure-edge gate opens. 0 keeps the authored Reference Color lightness fixed."))
	float TonemapCompAdaptationLuminance;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Color|Tonemap Compensation", meta = (DisplayName = "Chroma Protection (Beta C)", ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0", EditCondition = "CompositeLocation == ElilToonCompositeLocation::SceneIntegrated && (PreTonemapCompositeMode == ElilToonPreTonemapCompositeMode::AdaptiveOkLCh)", ToolTip = "Adaptive OkLCh: how much of the authored toon chroma is protected at exposure edges. 1 keeps the authored chroma design; lower values allow weak scene-response chroma participation."))
	float TonemapCompChromaProtection;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Color|Tonemap Compensation", meta = (DisplayName = "White Pull (Omega W)", ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0", EditCondition = "CompositeLocation == ElilToonCompositeLocation::SceneIntegrated && (PreTonemapCompositeMode == ElilToonPreTonemapCompositeMode::AdaptiveOkLCh)", ToolTip = "Adaptive OkLCh: how strongly bright exposure edges desaturate toward film white."))
	float TonemapCompWhitePull;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Color|Tonemap Compensation", meta = (DisplayName = "Dark Chroma Taper (Omega B)", ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0", EditCondition = "CompositeLocation == ElilToonCompositeLocation::SceneIntegrated && (PreTonemapCompositeMode == ElilToonPreTonemapCompositeMode::AdaptiveOkLCh)", ToolTip = "Reduces protected chroma in dark exposure edges so colors do not remain perceptually too saturated."))
	float TonemapCompDarkChromaTaper;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Color|Tonemap Compensation", meta = (DisplayName = "Look White Intensity", ClampMin = "1.0", ClampMax = "16.0", UIMin = "1.0", UIMax = "8.0", EditCondition = "CompositeLocation == ElilToonCompositeLocation::SceneIntegrated && PreTonemapCompositeMode == ElilToonPreTonemapCompositeMode::ToonLook", ToolTip = "Toon Look: scene intensity that authored white is written with. Higher shows a whiter white and feeds more bloom. With the default film curve 3.5 shows white at about 93% (sRGB 247), 2.0 at 86% and 10 at 100%."))
	float TonemapCompLookWhiteIntensity;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Color|Tonemap Compensation", meta = (DisplayName = "Look Punch", ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0", EditCondition = "CompositeLocation == ElilToonCompositeLocation::SceneIntegrated && PreTonemapCompositeMode == ElilToonPreTonemapCompositeMode::ToonLook", ToolTip = "Toon Look: how much dark and middle values follow the view's own film curve. Deepens darks and slightly lifts middle values, with richer shadow color. Bright values never follow the curve, so they do not turn dull. 0 keeps the authored tones."))
	float TonemapCompLookPunch;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Color|Tonemap Compensation", meta = (DisplayName = "Look Vibrance", ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0", EditCondition = "CompositeLocation == ElilToonCompositeLocation::SceneIntegrated && PreTonemapCompositeMode == ElilToonPreTonemapCompositeMode::ToonLook", ToolTip = "Toon Look: raises the saturation of moderately saturated colors. Neutral and fully saturated colors stay as they are, and no color is pushed past what the film curve can show."))
	float TonemapCompLookVibrance;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Color|Tonemap Compensation", meta = (DisplayName = "Look Exposure Follow", ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0", EditCondition = "CompositeLocation == ElilToonCompositeLocation::SceneIntegrated && PreTonemapCompositeMode == ElilToonPreTonemapCompositeMode::ToonLook", ToolTip = "Toon Look: how much lilToon follows the camera exposure relative to its reference. 1 brightens and darkens it with the scene, by the change the film curve gives a scene surface of the same brightness, so characters neither stay lit in a dark scene nor fall behind in a bright one. The hue is kept, and colors neither turn grey nor deepen much in a dark scene. 0 shows the same colors at every exposure."))
	float TonemapCompLookExposureFollow;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Importer|Unity Package")
	ElilToonSourceUnityColorSpace UnityPackageFallbackSourceColorSpace;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Importer|Unity Package")
	bool bUnityPackagePreferGammaFallbackWhenProjectSettingsMissing;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Importer|Unity Package", meta = (DisplayName = "Import Unity Animator Graphs", ToolTip = "Reads Unity BlendTrees and Controllers and generates editable BlendSpaces. Also matches each AnimationClip with the Animator Controllers that play it. Enable Create Unity Animator Animation Blueprints separately to generate animation state machines."))
	bool bUnityPackageImportAnimatorGraphs = true;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Importer|Unity Package", meta = (DisplayName = "Create Unity Animator Animation Blueprints", EditCondition = "bUnityPackageImportAnimatorGraphs", ToolTip = "Generates and compiles Animator Animation Blueprints, Copy Pose follower Blueprints and Controller playback assets. Disabled by default to reduce import time. Animation Sequences and standalone BlendSpaces are still imported when this is disabled. Generated Controllers require explicit activation."))
	bool bUnityPackageCreateAnimatorBlueprints = false;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Importer|Unity Package", meta = (DisplayName = "Create Humanoid Retarget Assets", ToolTip = "Generates a retarget-ready IK Rig with hand/foot IK and a generic 45-degree A-pose Animation Sequence for each supported Humanoid skeletal mesh. Create the IK Retargeter manually and import the first frame from the generated Animation Sequence."))
	bool bUnityPackageCreateHumanoidRetargetAssets;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Importer|Unity Package", meta = (DisplayName = "Create Humanoid Control Rig", ToolTip = "Generates an editable animation Control Rig with full-body FK, hand/foot IK and Sequencer baking for each supported Unity Humanoid mesh. Independent of retarget and animation import options."))
	bool bUnityPackageCreateHumanoidControlRig = true;

	/** Keeps its Control Rig name so that existing configs still apply; it now covers every converter. */
	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Importer|Unity Package", meta = (DisplayName = "Create Secondary Motion Setup", ToolTip = "Converts swaying setups (VRChat PhysBone, DynamicBone) with the Secondary Motion Converter into a post-process Animation Blueprint, assigned to the skeletal meshes they move. The source-independent secondary motion data asset is always created."))
	bool bUnityPackageCreateSecondaryMotionControlRig = true;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Importer|Unity Package", meta = (DisplayName = "Secondary Motion Converter", EditCondition = "bUnityPackageCreateSecondaryMotionControlRig", ToolTip = "Control Rig Dynamics: a ControlRigDynamics rig (UE 5.8, Experimental). KawaiiPhysics: KawaiiPhysics nodes, for projects that enable the KawaiiPhysics plugin; without it, only the data asset is created and a warning is reported."))
	ElilToonSecondaryMotionConverter UnityPackageSecondaryMotionConverter = ElilToonSecondaryMotionConverter::ControlRigDynamics;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Importer|Unity Package", meta = (DisplayName = "Create Query Collision", ToolTip = "Generates a physics asset for each skeletal mesh of the preview Blueprints and gives their components query-only collision that ignores every trace channel. Object-type traces then hit the character, such as the CineCamera focus eyedropper and actor placement. The bodies are coarse capsules and do not change the component bounds. Disabled by default: without it, characters have no collision, as in Unreal Engine's default skeletal mesh component."))
	bool bUnityPackageCreateQueryCollision = false;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Importer|Unity Package", meta = (DisplayName = "Unity Shader Search Directories", ToolTip = "Unity project folders (or any folders) searched for the .shader files a package references but does not bundle, such as shaders installed with packages. A project's Assets, Packages and Library/PackageCache folders are searched. Without the shader, a material is converted from its base texture and color only, because its saved properties may belong to an earlier shader."))
	TArray<FDirectoryPath> UnityPackageShaderSearchDirectories;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Importer|Unity Package", meta = (DisplayName = "Resolve References Across Imports", ToolTip = "Resolves references to Unity materials and textures that are not in the imported package, such as an outfit that uses its base avatar's materials. An asset an earlier import provides is used directly; otherwise a placeholder under Unity Reference Root is used and replaced when the package that contains the asset is imported. When disabled, only the imported package is searched."))
	bool bUnityPackageResolveReferencesAcrossImports = true;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Importer|Unity Package", meta = (DisplayName = "Unity Reference Root", ContentDir, LongPackageName, EditCondition = "bUnityPackageResolveReferencesAcrossImports", ToolTip = "Folder for the placeholders and redirectors of Unity references that resolve across imports. Each one is at <root>/<Unity GUID>/F<fileID>."))
	FDirectoryPath UnityPackageReferenceRoot;

	/** Default shader contract, independently overridable on each material. */
	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting|Pipeline")
	ElilToonRenderPipeline RenderPipeline;

	/** Illuminance that represents a linear Unity lighting input of one in Built-in and URP. */
	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting|Pipeline", meta = (ClampMin = "0.0001", UIMin = "0.1", UIMax = "100000.0", ToolTip = "Built-in/URP reference illuminance in lux. HDRP uses physical light values directly. Changing this also changes the conversion of newly imported Unity lights."))
	float ReferenceIlluminanceLux;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting", meta = (ClampMin = "0", ClampMax = "32", UIMin = "0", UIMax = "32"))
	int32 MaxAdditionalLights;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting", meta = (ClampMin = "0.0", UIMin = "0.0", UIMax = "4.0"))
	float MainDirectionalLightIntensityScale;

	/** Scales Lumen GI Volume or SkyLight SH coefficients before direction and profile evaluation. */
	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting|Environment", meta = (DisplayName = "Environment SH Boost", ClampMin = "0.0", UIMin = "0.0", UIMax = "16.0", ToolTip = "Scales the input Lumen GI Volume or SkyLight SH coefficients before light-direction calculation and pipeline normalization. 1 preserves the physical unit conversion; 0 disables the environment SH contribution. Does not scale direct scene lights, reflections, or explicit reference lighting."))
	float EnvironmentSHBoost;

	/** Environment SH is selected automatically from Lumen GI Volume or SkyLight. */
	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Lighting|Environment", meta = (DisplayName = "Bright-Side SH Strength", ClampMin = "0.0", UIMin = "0.0", UIMax = "2.0", ToolTip = "Scales the bright-side environment SH after pipeline evaluation, independently of the input Environment SH Boost. Does not scale direct scene lights."))
	float EnvironmentDirectStrength;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, AdvancedDisplay, Category = "Lighting|Environment", meta = (DisplayName = "Indirect-Side SH Strength", ClampMin = "0.0", UIMin = "0.0", UIMax = "2.0", ToolTip = "Scales the indirect-side environment SH after pipeline evaluation, including environment rim lighting, independently of the input Environment SH Boost."))
	float EnvironmentIndirectStrength;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting", meta = (ClampMin = "0.0", UIMin = "0.0", UIMax = "1.0"))
	float AdditionalLightIntensityScale;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting")
	bool bUseMaterialMainLightFallback;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting")
	bool bReceiveSceneShadows;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting|Scene Shadow", meta = (EditCondition = "bReceiveSceneShadows"))
	ElilToonSceneShadowMode SceneShadowMode;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting|Scene Shadow", meta = (ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0", EditCondition = "bReceiveSceneShadows"))
	float SceneShadowStrength;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting|Scene Shadow|Shadow Map", meta = (EditCondition = "SceneShadowMode == ElilToonSceneShadowMode::ShadowMap"))
	FlilToonShadowMapSettings ShadowMap;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting|Scene Shadow", meta = (ClampMin = "0.0", UIMin = "0.0", UIMax = "10000.0", Units = "cm", EditCondition = "bReceiveSceneShadows"))
	float SceneShadowTraceDistance;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting|Scene Shadow|Screen Space", meta = (ClampMin = "0.0", ClampMax = "100.0", UIMin = "0.0", UIMax = "10.0", Units = "cm", EditCondition = "bReceiveSceneShadows && (SceneShadowMode == ElilToonSceneShadowMode::ScreenSpace || (SceneShadowMode == ElilToonSceneShadowMode::RayTracedSoft && RayTracingFallbackMode == ElilToonSceneShadowFallbackMode::ScreenSpace))"))
	float ScreenSpaceDepthBias;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting|Scene Shadow|Screen Space", meta = (ClampMin = "1", ClampMax = "16", UIMin = "1", UIMax = "16", EditCondition = "bReceiveSceneShadows && (SceneShadowMode == ElilToonSceneShadowMode::ScreenSpace || (SceneShadowMode == ElilToonSceneShadowMode::RayTracedSoft && RayTracingFallbackMode == ElilToonSceneShadowFallbackMode::ScreenSpace))"))
	int32 ScreenSpaceStepCount;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting|Scene Shadow|Ray Tracing", meta = (ClampMin = "1", ClampMax = "16", UIMin = "1", UIMax = "16", EditCondition = "bReceiveSceneShadows && SceneShadowMode == ElilToonSceneShadowMode::RayTracedSoft"))
	int32 RayTracingSamplesPerPixel;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting|Scene Shadow|Ray Tracing", meta = (ClampMin = "0.0", ClampMax = "100.0", UIMin = "0.0", UIMax = "10.0", Units = "cm", EditCondition = "bReceiveSceneShadows && SceneShadowMode == ElilToonSceneShadowMode::RayTracedSoft"))
	float RayTracingNormalBias;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting|Scene Shadow|Ray Tracing", meta = (ClampMin = "0.0", ClampMax = "100.0", UIMin = "0.0", UIMax = "10.0", Units = "cm", EditCondition = "bReceiveSceneShadows && SceneShadowMode == ElilToonSceneShadowMode::RayTracedSoft"))
	float RayTracingSlopeBias;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting|Scene Shadow|Ray Tracing", meta = (ClampMin = "0", ClampMax = "4", UIMin = "0", UIMax = "4", EditCondition = "bReceiveSceneShadows && SceneShadowMode == ElilToonSceneShadowMode::RayTracedSoft"))
	int32 RayTracingFilterPassCount;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting|Scene Shadow|Ray Tracing", meta = (ClampMin = "0.25", ClampMax = "1.0", UIMin = "0.25", UIMax = "1.0", EditCondition = "bReceiveSceneShadows && SceneShadowMode == ElilToonSceneShadowMode::RayTracedSoft"))
	float RayTracingResolutionScale;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting|Scene Shadow|Ray Tracing", meta = (EditCondition = "bReceiveSceneShadows && SceneShadowMode == ElilToonSceneShadowMode::RayTracedSoft"))
	ElilToonSceneShadowFallbackMode RayTracingFallbackMode;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting")
	bool bCastSceneShadows;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting|Ambient Occlusion", meta = (DisplayName = "Method", ToolTip = "How the ambient occlusion of lilToon Post Process Volumes finds what occludes a lilToon pixel. The volumes set its intensity, radius, thickness and color. r.lilToon.AO.Method overrides this setting."))
	ElilToonAmbientOcclusionMethod AmbientOcclusionMethod;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting|Ambient Occlusion", meta = (DisplayName = "Quality", ToolTip = "Number of directions and depth samples, or of rays, of the ambient occlusion of lilToon Post Process Volumes. r.lilToon.AO.Quality overrides this setting."))
	ElilToonAmbientOcclusionQuality AmbientOcclusionQuality;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Lighting|Ambient Occlusion", meta = (DisplayName = "Scene Occluders", ToolTip = "UE objects such as floors and walls occlude lilToon pixels too. Off limits the occluders to lilToon surfaces. UE objects never receive this ambient occlusion. Needs Copy Scene Depth To lil Depth. r.lilToon.AO.SceneOccluders overrides this setting."))
	bool bAmbientOcclusionSceneOccluders;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Depth")
	bool bCopySceneDepthTolilDepth;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Editor Preview", meta = (DisplayName = "Use UE Standard Materials in Editor Previews", ToolTip = "Reduces Blueprint and other editor preview rendering cost by using UE Standard fallback materials. Does not affect level viewports, PIE, game previews, or games. Dedicated-only effects and dynamic material overrides are not displayed. Changes apply to open previews without restarting the editor."))
	bool bUseUEStandardMaterialsInEditorPreviews;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Debug")
	bool bEnableDebugViews;

	UPROPERTY(config, EditAnywhere, BlueprintReadOnly, Category = "Debug", meta = (EditCondition = "bEnableDebugViews"))
	ElilToonDebugView DebugView;

	virtual FName GetCategoryName() const override;

#if WITH_EDITOR
	virtual FText GetSectionText() const override;
	virtual FText GetSectionDescription() const override;
#endif

private:
	void NormalizeValues();
};
