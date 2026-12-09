#pragma once

#include "CoreMinimal.h"
#include "lilToonTypes.generated.h"

/** Controls publication independently of the existing composite location. */
UENUM(BlueprintType)
enum class ElilToonShadowAttenuationExportMode : uint8
{
	Disabled = 0,
	lilToonOnly = 1,
	FullScreen = 2
};

UENUM(BlueprintType)
enum class ElilToonUserSceneTextureMode : uint8
{
	Disabled = 0 UMETA(DisplayName = "Normal Rendering"),
	CompositeAndExport = 1 UMETA(DisplayName = "Normal Rendering and Export"),
	ExportOnly = 2 UMETA(DisplayName = "Export Only")
};

UENUM(BlueprintType)
enum class ElilToonUserSceneTextureColorMode : uint8
{
	Raw = 0 UMETA(DisplayName = "Raw"),
	DisplaySRGB = 1 UMETA(DisplayName = "Display (SDR sRGB)")
};

UENUM(BlueprintType)
enum class ElilToonBlendMode : uint8
{
	Opaque = 0,
	Cutout = 1,
	Transparent = 2,
	Refraction = 3,
	RefractionBlur = 4,
	Gem = 5,
	Fur = 6,
	FurCutout = 7
};

/**
 * Semantic role of a lilToon material. Surface preserves the normal lilToon
 * pass set. FakeShadowOnly and FurOnly represent the corresponding upstream
 * shaders, which omit the normal surface pass.
 */
UENUM(BlueprintType)
enum class ElilToonMaterialRole : uint8
{
	Surface = 0,
	FakeShadowOnly = 1,
	FurOnly = 2
};

UENUM(BlueprintType)
enum class ElilToonShaderProfile : uint8
{
	Full = 0,
	Lite = 1
};

/** Source pass/keyword contract for the two upstream Gem shaders. */
UENUM(BlueprintType)
enum class ElilToonGemShaderVariant : uint8
{
	Full = 0,
	Multi = 1
};

UENUM(BlueprintType)
enum class ElilToonTransparentPassMode : uint8
{
	Normal = 0,
	OnePass = 1,
	TwoPass = 2
};

UENUM(BlueprintType)
enum class ElilToonTransparentPreOutType : uint8
{
	Normal = 0,
	Flat = 1,
	Mono = 2
};

UENUM(BlueprintType)
enum class ElilToonCullMode : uint8
{
	Off = 0,
	Front = 1,
	Back = 2
};

UENUM(BlueprintType)
enum class ElilToonZTest : uint8
{
	Always = 0,
	Less = 1,
	LessEqual = 2,
	Equal = 3,
	GreaterEqual = 4,
	Greater = 5,
	// Append values to preserve serialized material assets.
	Never = 6,
	NotEqual = 7
};

UENUM(BlueprintType)
enum class ElilToonStencilCompare : uint8
{
	Disabled = 0,
	Never = 1,
	Less = 2,
	Equal = 3,
	LessEqual = 4,
	Greater = 5,
	NotEqual = 6,
	GreaterEqual = 7,
	Always = 8
};

UENUM(BlueprintType)
enum class ElilToonStencilOperation : uint8
{
	Keep = 0,
	Zero = 1,
	Replace = 2,
	IncrementSaturate = 3,
	DecrementSaturate = 4,
	Invert = 5,
	IncrementWrap = 6,
	DecrementWrap = 7
};

UENUM(BlueprintType)
enum class ElilToonRenderBlendFactor : uint8
{
	Zero = 0,
	One = 1,
	DstColor = 2 UMETA(DisplayName = "Dst Color"),
	SrcColor = 3 UMETA(DisplayName = "Src Color"),
	OneMinusDstColor = 4 UMETA(DisplayName = "One Minus Dst Color"),
	SrcAlpha = 5 UMETA(DisplayName = "Src Alpha"),
	OneMinusSrcColor = 6 UMETA(DisplayName = "One Minus Src Color"),
	DstAlpha = 7 UMETA(DisplayName = "Dst Alpha"),
	OneMinusDstAlpha = 8 UMETA(DisplayName = "One Minus Dst Alpha"),
	SrcAlphaSaturate = 9 UMETA(DisplayName = "Src Alpha Saturate"),
	OneMinusSrcAlpha = 10 UMETA(DisplayName = "One Minus Src Alpha")
};

UENUM(BlueprintType)
enum class ElilToonRenderBlendOperation : uint8
{
	Add = 0,
	Subtract = 1,
	ReverseSubtract = 2 UMETA(DisplayName = "Reverse Subtract"),
	Min = 3,
	Max = 4
};

UENUM(BlueprintType)
enum class ElilToonRenderPath : uint8
{
	DedicatedReference = 0 UMETA(DisplayName = "Dedicated Reference Color"),
	UEStandardFallback = 1 UMETA(DisplayName = "UE Standard Fallback")
};

UENUM(BlueprintType)
enum class ElilToonCompositeLocation : uint8
{
	SceneIntegrated = 0 UMETA(DisplayName = "Scene Integrated", ToolTip = "Composites before UE raster translucency on single-sample scene targets. Unsupported targets retain the BeforeDOF path."),
	ReferenceColor = 1 UMETA(DisplayName = "Reference Color", ToolTip = "Runs at EPostProcessingPass::Tonemap / BL_SceneColorAfterTonemapping.")
};

/** Shape of a para gradient of the lilToon Post Process Volume. */
UENUM(BlueprintType)
enum class ElilToonParaShape : uint8
{
	Linear = 0 UMETA(ToolTip = "Changes from the start color at the start point to the end color at the end point, along the line through both."),
	Radial = 1 UMETA(ToolTip = "Changes from the start color at the start point to the end color at the distance of the end point.")
};

/** What the start and end points of a para gradient are relative to. */
UENUM(BlueprintType)
enum class ElilToonParaSpace : uint8
{
	Screen = 0 UMETA(ToolTip = "The view: (0, 0) is its top left corner and (1, 1) its bottom right corner."),
	lilToonBounds = 1 UMETA(DisplayName = "lilToon Bounds", ToolTip = "The rectangle around every lilToon pixel on screen, found on the GPU each frame. It changes when the visible lilToon area changes.")
};

/** How a para gradient is combined with the lilToon color. */
UENUM(BlueprintType)
enum class ElilToonParaBlendMode : uint8
{
	Multiply = 0 UMETA(ToolTip = "Multiplies the color: darkens, for shadow para."),
	Add = 1 UMETA(ToolTip = "Adds the color: brightens, for light para."),
	Screen = 2 UMETA(ToolTip = "Screens the color: brightens towards white without exceeding it."),
	Overlay = 3 UMETA(ToolTip = "Overlays the color: multiplies dark colors and screens bright ones.")
};

/** How the blurred lilToon copy of a diffusion is laid over the image. */
UENUM(BlueprintType)
enum class ElilToonDiffusionBlendMode : uint8
{
	Screen = 0 UMETA(ToolTip = "Screen: brightens everything softly, without exceeding white."),
	Lighten = 1 UMETA(ToolTip = "Lighten (compare light): raises only the pixels darker than the blurred copy, so bright colors bleed into darker ones.")
};

/**
 * How the ambient occlusion of the lilToon Post Process Volume finds what occludes a lilToon pixel.
 * The values are also the r.lilToon.AO.Method console-variable IDs; keep them stable.
 */
UENUM(BlueprintType)
enum class ElilToonAmbientOcclusionMethod : uint8
{
	VisibilityBitmask = 0 UMETA(DisplayName = "Visibility Bitmask", ToolTip = "Screen space, from the lilToon depth. Every depth sample is an occluder of the volume's thickness, so light passes behind thin occluders such as hair strands and fingers."),
	RayTraced = 1 UMETA(DisplayName = "Ray Traced", ToolTip = "Hardware ray tracing against the scene's ray tracing geometry. Occluders that are hidden or off screen count, and cutout materials occlude by their alpha shape. The volume's thickness is not used. Needs hardware ray tracing with material any-hit shaders and deferred shading; a view that cannot trace uses Visibility Bitmask.")
};

inline constexpr ElilToonAmbientOcclusionMethod NormalizelilToonAmbientOcclusionMethod(int32 Method)
{
	switch (Method)
	{
	case static_cast<int32>(ElilToonAmbientOcclusionMethod::VisibilityBitmask):
	case static_cast<int32>(ElilToonAmbientOcclusionMethod::RayTraced):
		return static_cast<ElilToonAmbientOcclusionMethod>(Method);
	default:
		return ElilToonAmbientOcclusionMethod::VisibilityBitmask;
	}
}

/**
 * Sample count of the ambient occlusion of the lilToon Post Process Volume.
 * The values are also the r.lilToon.AO.Quality console-variable IDs; keep them stable.
 */
UENUM(BlueprintType)
enum class ElilToonAmbientOcclusionQuality : uint8
{
	Low = 0 UMETA(ToolTip = "Visibility Bitmask: 2 directions of 4 depth samples per side for each lilToon pixel. Ray Traced: 1 ray. Coarser gradients."),
	Medium = 1 UMETA(ToolTip = "Visibility Bitmask: 4 directions of 6 depth samples per side for each lilToon pixel. Ray Traced: 2 rays."),
	High = 2 UMETA(ToolTip = "Visibility Bitmask: 8 directions of 8 depth samples per side for each lilToon pixel. Ray Traced: 4 rays. Smoothest gradients.")
};

inline constexpr ElilToonAmbientOcclusionQuality NormalizelilToonAmbientOcclusionQuality(int32 Quality)
{
	switch (Quality)
	{
	case static_cast<int32>(ElilToonAmbientOcclusionQuality::Low):
	case static_cast<int32>(ElilToonAmbientOcclusionQuality::Medium):
	case static_cast<int32>(ElilToonAmbientOcclusionQuality::High):
		return static_cast<ElilToonAmbientOcclusionQuality>(Quality);
	default:
		return ElilToonAmbientOcclusionQuality::Medium;
	}
}

/**
 * Scene Integrated only: whether opaque lilToon surfaces enter UE scene depth around the base
 * pass, so Lumen screen traces and other screen-space effects see them.
 * The values are also the r.lilToon.EarlySceneDepth console-variable IDs; keep them stable.
 */
UENUM(BlueprintType)
enum class ElilToonEarlySceneDepthMode : uint8
{
	Disabled = 0 UMETA(DisplayName = "Disabled", ToolTip = "The character is missing from Lumen screen traces, SSR, short-range AO and contact shadows. Reflections show it at the wrong place."),
	Restore = 1 UMETA(DisplayName = "Enabled", ToolTip = "The character takes part in Lumen screen traces, SSR, short-range AO and contact shadows. lilToon output is unchanged. Uses one texture of the scene resolution (4 bytes per pixel, about 8 MiB at 1920x1080)."),
	NoRestore = 2 UMETA(DisplayName = "Enabled (No Extra Memory)", ToolTip = "The same, without the extra texture. Refraction, ScreenSpace scene shadows, other effects that read scene depth, and stencil writers hidden behind another opaque surface can render slightly differently.")
};

inline constexpr ElilToonEarlySceneDepthMode NormalizelilToonEarlySceneDepthMode(int32 Mode)
{
	switch (Mode)
	{
	case static_cast<int32>(ElilToonEarlySceneDepthMode::Disabled):
	case static_cast<int32>(ElilToonEarlySceneDepthMode::Restore):
	case static_cast<int32>(ElilToonEarlySceneDepthMode::NoRestore):
		return static_cast<ElilToonEarlySceneDepthMode>(Mode);
	default:
		return ElilToonEarlySceneDepthMode::Restore;
	}
}

/** Scene-wide tonemapping, independent of the dedicated lilToon composite. */
UENUM(BlueprintType)
enum class ElilToonTonemapperMode : uint8
{
	UEStandard = 0 UMETA(DisplayName = "UE Standard"),
	PBRNeutral = 1 UMETA(DisplayName = "Khronos PBR Neutral"),
	AgX = 2,
	GT7 = 3,
	AllenWP = 4
};

// These values are also the public console-variable IDs; keep them stable.
inline constexpr ElilToonTonemapperMode NormalizelilToonTonemapperMode(int32 Mode)
{
	switch (Mode)
	{
	case static_cast<int32>(ElilToonTonemapperMode::UEStandard):
	case static_cast<int32>(ElilToonTonemapperMode::PBRNeutral):
	case static_cast<int32>(ElilToonTonemapperMode::AgX):
	case static_cast<int32>(ElilToonTonemapperMode::GT7):
	case static_cast<int32>(ElilToonTonemapperMode::AllenWP):
		return static_cast<ElilToonTonemapperMode>(Mode);
	default:
		return ElilToonTonemapperMode::UEStandard;
	}
}

UENUM(BlueprintType)
enum class ElilToonAAType : uint8
{
	None = 0,
	FXAA = 1,
	MSAA2x = 2 UMETA(DisplayName = "MSAA 2x"),
	MSAA4x = 3 UMETA(DisplayName = "MSAA 4x"),
	MSAA8x = 4 UMETA(DisplayName = "MSAA 8x"),
	CMAA2 = 7 UMETA(DisplayName = "CMAA2")
};

UENUM(BlueprintType)
enum class ElilToonScreenPercentageMode : uint8
{
	FollowMain = 0,
	Manual = 1
};

UENUM(BlueprintType)
enum class ElilToonScreenPercentageBasis : uint8
{
	PrimaryView = 0,
	SecondaryView = 1
};

UENUM(BlueprintType)
enum class ElilToonPreTonemapCompositeMode : uint8
{
	KeepAsIs = 0 UMETA(DisplayName = "Keep As Is"),
	FilmToneMapInverse = 1 UMETA(DisplayName = "Film ToneMap Inverse (Blend)"),
	AdaptiveOkLCh = 2 UMETA(DisplayName = "Adaptive OkLCh"),
	FilmToneMapInversePure = 3 UMETA(DisplayName = "Film ToneMap Inverse (Pure)"),
	ToonLook = 4 UMETA(DisplayName = "Toon Look (Look First)")
};

// Unrecognized values use the default mode.
inline constexpr ElilToonPreTonemapCompositeMode NormalizelilToonPreTonemapCompositeMode(int32 Mode)
{
	switch (Mode)
	{
	case static_cast<int32>(ElilToonPreTonemapCompositeMode::KeepAsIs):
	case static_cast<int32>(ElilToonPreTonemapCompositeMode::FilmToneMapInverse):
	case static_cast<int32>(ElilToonPreTonemapCompositeMode::AdaptiveOkLCh):
	case static_cast<int32>(ElilToonPreTonemapCompositeMode::FilmToneMapInversePure):
	case static_cast<int32>(ElilToonPreTonemapCompositeMode::ToonLook):
		return static_cast<ElilToonPreTonemapCompositeMode>(Mode);
	default:
		return ElilToonPreTonemapCompositeMode::AdaptiveOkLCh;
	}
}

// How one pass folds its Built-in ForwardAdd lights: Unity's One One Add, or
// BlendOp Max (lilToon's default), applied per light. Disabled is UE-only and
// also skips the SRP additional-light loop of that pass.
UENUM(BlueprintType)
enum class ElilToonAdditionalLightBlendMode : uint8
{
	Add = 0,
	Lighten = 1 UMETA(DisplayName = "Lighten (Max)"),
	Disabled = 2
};

UENUM(BlueprintType)
enum class ElilToonBlendOperation : uint8
{
	Normal = 0,
	Add = 1,
	Screen = 2,
	Multiply = 3
};

UENUM(BlueprintType)
enum class ElilToonLayerAlphaMode : uint8
{
	None = 0,
	Replace = 1,
	Multiply = 2,
	Add = 3,
	Subtract = 4
};

UENUM(BlueprintType)
enum class ElilToonShadowColorType : uint8
{
	Texture = 0,
	LUT = 1
};

UENUM(BlueprintType)
enum class ElilToonShadowMaskType : uint8
{
	Strength = 0,
	Flat = 1,
	SDF = 2
};

UENUM(BlueprintType)
enum class ElilToonSceneShadowMode : uint8
{
	Disabled = 0,
	ScreenSpace = 1 UMETA(DisplayName = "Screen Space"),
	InlineRayTracing = 2 UMETA(DisplayName = "Inline Ray Tracing"),
	RayTracedSoft = 3 UMETA(DisplayName = "Ray Traced Soft"),
	ShadowMap = 4 UMETA(DisplayName = "Shadow Map (CSM / Spot / Point)")
};

UENUM(BlueprintType)
enum class ElilToonSceneShadowFallbackMode : uint8
{
	Disabled = 0,
	ScreenSpace = 1 UMETA(DisplayName = "Screen Space")
};

UENUM(BlueprintType)
enum class ElilToonUVMode : uint8
{
	UV0 = 0,
	UV1 = 1,
	UV2 = 2,
	UV3 = 3,
	MatCap = 4
};

UENUM(BlueprintType)
enum class ElilToonOutlineVertexColorMode : uint8
{
	None = 0 UMETA(DisplayName = "None"),
	RedWidth = 1 UMETA(DisplayName = "R: Width"),
	AlphaWidthRgbDirection = 2 UMETA(DisplayName = "A: Width / RGB: Direction")
};

UENUM(BlueprintType)
enum class ElilToonAudioLinkUVMode : uint8
{
	Fixed = 0,
	Rim = 1,
	UV = 2,
	Mask = 3,
	MaskSpectrum = 4 UMETA(DisplayName = "Mask Spectrum"),
	Position = 5
};

UENUM(BlueprintType)
enum class ElilToonAudioLinkVertexUVMode : uint8
{
	Fixed = 0,
	Position = 1,
	UV = 2,
	Mask = 3
};

UENUM(BlueprintType)
enum class ElilToonIDMaskSource : uint8
{
	UV0 = 0,
	UV1 = 1,
	UV2 = 2,
	UV3 = 3,
	VertexID = 4 UMETA(DisplayName = "Vertex ID"),
	UV4 = 5,
	UV5 = 6,
	UV6 = 7,
	UV7 = 8
};

// Unity stores _IDMaskIndexN in a float; 2^24 is the largest range that keeps every ID exact.
inline constexpr int32 lilToonIDMaskIndexMax = 16777216;

UENUM(BlueprintType)
enum class ElilToonDissolveMode : uint8
{
	None = 0,
	Alpha = 1,
	UV = 2,
	Position = 3
};

UENUM(BlueprintType)
enum class ElilToonDissolveShape : uint8
{
	Point = 0,
	Line = 1
};

UENUM(BlueprintType)
enum class ElilToonUDIMDiscardMode : uint8
{
	Vertex = 0,
	Pixel = 1
};

UENUM(BlueprintType)
enum class ElilToonDistanceFadeMode : uint8
{
	Distance = 0,
	ViewDepth = 1
};

UENUM(BlueprintType)
enum class ElilToonTransparentSortMode : uint8
{
	ByComponentBounds = 0,
	ByMeshSection = 1,
	ByTriangleApprox = 2,
	ManualPriority = 3
};

UENUM(BlueprintType)
enum class ElilToonDebugView : uint8
{
	None = 0,
	BaseColor = 1,
	Normal = 4,
	MainLight = 5,
	AdditionalLights = 6,
	MatCapUV = 7,
	Rim = 8,
	Emission = 9,
	Depth = 11,
	CompositeMask = 12,
	Reflection = 13,
	Specular = 14,
	Glitter = 15,
	Dissolve = 16,
	DistanceFade = 17,
	Anisotropy = 18,
	SceneShadow = 19,
	MainTexture = 20,
	MaterialBaseColor = 21,
	MainLightColor = 22,
	SHAmbient = 23 UMETA(DisplayName = "SH / Ambient"),
	MainDirectLightColor = 24,
	MainDirectSHLightColor = 25 UMETA(DisplayName = "Main Direct SH Light Color"),
	FinalLinearColor = 26 UMETA(DisplayName = "Final Linear Color"),
	FinalDisplayColor = 27 UMETA(DisplayName = "Final Display Color"),
	LitColor = 28 UMETA(DisplayName = "Lit Color"),
	ShadowColor = 29 UMETA(DisplayName = "Shadow Color"),
	ShadowRawColor = 30 UMETA(DisplayName = "Shadow Raw Color"),
	ShadowMix = 31 UMETA(DisplayName = "Shadow Mix"),
	MainNoL = 32 UMETA(DisplayName = "Main NdotL"),
	MainTextureRaw = 33 UMETA(DisplayName = "Main Texture Raw"),
	SourceColorSpace = 34 UMETA(DisplayName = "Source Color Space"),
	ShadowBeforeFixColor = 35 UMETA(DisplayName = "Shadow Before Fix Color"),
	LightLimits = 36 UMETA(DisplayName = "Light Limits"),
	MaterialShaderBaseColor = 37 UMETA(DisplayName = "Material Shader Base Color"),
	GemRefraction = 38 UMETA(DisplayName = "Gem Refraction"),
	GemEnvironment = 39 UMETA(DisplayName = "Gem Environment"),
	GemParticle = 40 UMETA(DisplayName = "Gem Particle"),
	UnityLightAttenuation = 41 UMETA(DisplayName = "UNITY_LIGHT_ATTENUATION"),
	SceneShadowReceive = 42 UMETA(DisplayName = "Scene Shadow Receive"),
	TonemapCompInput = 43 UMETA(DisplayName = "Tonemap: Exposed Buffer Input"),
	TonemapCompPrepared = 44 UMETA(DisplayName = "Tonemap: Prepared Scene Buffer"),
	TonemapCompRoundTrip = 45 UMETA(DisplayName = "Tonemap: Predicted Display"),
	TonemapCompError = 46 UMETA(DisplayName = "Tonemap: Tone Curve dEOK"),
	TonemapCompHueRotation = 47 UMETA(DisplayName = "Tonemap: Tone Curve Hue Shift"),
	SceneShadowRequestedBackend = 48 UMETA(DisplayName = "Scene Shadow: Requested Backend"),
	SceneShadowActiveBackend = 49 UMETA(DisplayName = "Scene Shadow: Active Backend"),
	SceneShadowRawVisibility = 50 UMETA(DisplayName = "Scene Shadow: Raw Visibility"),
	SceneShadowFilteredVisibility = 51 UMETA(DisplayName = "Scene Shadow: Filtered Visibility"),
	SceneShadowHitDistance = 52 UMETA(DisplayName = "Scene Shadow: Hit Distance"),
	EnvironmentSource = 53 UMETA(DisplayName = "Environment: Lighting Source"),
	EnvironmentReflectionSource = 54 UMETA(DisplayName = "Environment: Reflection Source"),
	EnvironmentSkyReflectionScale = 55 UMETA(DisplayName = "Environment: Sky Reflection Scale")
};

UENUM(BlueprintType)
enum class ElilToonSourceUnityColorSpace : uint8
{
	Gamma = 0,
	Linear = 1
};

/** Unity pipeline whose lilToon shader lighting contract is evaluated. */
UENUM(BlueprintType)
enum class ElilToonRenderPipeline : uint8
{
    BuiltIn = 0 UMETA(DisplayName = "Built-in"),
    URP = 1,
    HDRP = 2
};

UENUM(BlueprintType)
enum class ElilToonMaterialRenderPipeline : uint8
{
    ProjectDefault = 0,
    BuiltIn = 1 UMETA(DisplayName = "Built-in"),
    URP = 2,
    HDRP = 3
};
