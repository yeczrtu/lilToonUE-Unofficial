#pragma once

#include "CoreMinimal.h"
#include "Engine/BlendableInterface.h"
#include "Engine/Scene.h"
#include "GameFramework/Volume.h"
#include "Interfaces/Interface_PostProcessVolume.h"
#include "lilToonTypes.h"
#include "lilToonPostProcessVolume.generated.h"

class FSceneView;

namespace lilToon::PostProcess
{
/** Valid range of the per-view Built-in/URP reference illuminance offset, in EV. */
inline constexpr float MinReferenceIlluminanceOffsetEV = -16.0f;
inline constexpr float MaxReferenceIlluminanceOffsetEV = 24.0f;

/** Valid ranges of the lilToon-only color grading. */
inline constexpr float MinColorGradingPostExposureEV = -16.0f;
inline constexpr float MaxColorGradingPostExposureEV = 16.0f;
inline constexpr float MinColorGradingContrast = 0.01f;
inline constexpr float MaxColorGradingContrast = 4.0f;
inline constexpr float MaxColorGradingSaturation = 4.0f;
inline constexpr float MaxColorGradingFilter = 16.0f;

/** Valid ranges of the para gradients. Points may lie outside the view, so a gradient can start or end off screen. */
inline constexpr float MinParaPoint = -8.0f;
inline constexpr float MaxParaPoint = 8.0f;
inline constexpr float MaxParaColor = 16.0f;

/** Valid ranges of the glow. */
inline constexpr float MaxGlowIntensity = 16.0f;
inline constexpr float MaxGlowThreshold = 16.0f;
inline constexpr float MinGlowSize = 0.1f;
inline constexpr float MaxGlowSize = 100.0f;
inline constexpr float MaxGlowTint = 16.0f;

/** Number of para gradients of a lilToon Post Process Volume. */
inline constexpr int32 NumParaSlots = 2;

/** Valid ranges of the light wrap and the color cast. Sizes use the glow's unit (percent of the view width). */
inline constexpr float MaxLightWrapIntensity = 16.0f;
inline constexpr float MinBackgroundBlurSize = 0.1f;
inline constexpr float MaxBackgroundBlurSize = 100.0f;

/** Valid ranges of the bokeh. Radii are in percent of the view width. */
inline constexpr float MaxBokehCameraScale = 4.0f;
inline constexpr float MaxBokehUniformSize = 5.0f;
/** Largest bokeh radius of a pixel, camera and uniform parts together. */
inline constexpr float MaxBokehRadius = 10.0f;

/** Valid ranges of the ambient occlusion. Radius and thickness are in centimeters. */
inline constexpr float MaxAmbientOcclusionIntensity = 4.0f;
inline constexpr float MinAmbientOcclusionRadius = 1.0f;
inline constexpr float MaxAmbientOcclusionRadius = 500.0f;
inline constexpr float MinAmbientOcclusionThickness = 0.5f;
inline constexpr float MaxAmbientOcclusionThickness = 100.0f;
inline constexpr float MinAmbientOcclusionSoftness = 0.01f;
inline constexpr float MaxAmbientOcclusionCavity = 2.5f;
}

/**
 * One para of a lilToon Post Process Volume: a gradient laid over the lilToon pixels only, as in anime compositing.
 * Each value takes effect only when its override flag is set. Both end colors with zero alpha leave the color unchanged.
 */
USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonParaSettings
{
	GENERATED_BODY()

	FlilToonParaSettings()
		: bOverride_Shape(false)
		, bOverride_Space(false)
		, bOverride_BlendMode(false)
		, bOverride_StartPoint(false)
		, bOverride_EndPoint(false)
		, bOverride_StartColor(false)
		, bOverride_EndColor(false)
	{
	}

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_Shape : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_Space : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_BlendMode : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_StartPoint : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_EndPoint : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_StartColor : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_EndColor : 1;

	/** Linear runs along the line from the start point to the end point. Radial is a circle around the start point that reaches the end color at the end point. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Para", meta = (EditCondition = "bOverride_Shape"))
	ElilToonParaShape Shape = ElilToonParaShape::Linear;

	/** What the points are relative to: the view, or the rectangle around every lilToon pixel on screen. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Para", meta = (EditCondition = "bOverride_Space"))
	ElilToonParaSpace Space = ElilToonParaSpace::Screen;

	/** How the gradient color is combined with the lilToon color. Multiply darkens (shadow para); Add and Screen brighten (light para). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Para", meta = (EditCondition = "bOverride_BlendMode"))
	ElilToonParaBlendMode BlendMode = ElilToonParaBlendMode::Multiply;

	/** Where the start color is, in the space: (0, 0) top left, (1, 1) bottom right. Values outside 0-1 lie outside the space. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Para", meta = (EditCondition = "bOverride_StartPoint", ClampMin = "-8.0", ClampMax = "8.0", UIMin = "0.0", UIMax = "1.0", Delta = "0.01"))
	FVector2D StartPoint = FVector2D(0.5, 0.0);

	/** Where the end color is, in the space. Radial: the distance from the start point is the radius. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Para", meta = (EditCondition = "bOverride_EndPoint", ClampMin = "-8.0", ClampMax = "8.0", UIMin = "0.0", UIMax = "1.0", Delta = "0.01"))
	FVector2D EndPoint = FVector2D(0.5, 1.0);

	/** Gradient color at the start point. Alpha is the opacity there: 0 leaves the color unchanged. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Para", meta = (EditCondition = "bOverride_StartColor"))
	FLinearColor StartColor = FLinearColor(1.0f, 1.0f, 1.0f, 0.0f);

	/** Gradient color at the end point. Alpha is the opacity there: 0 leaves the color unchanged. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Para", meta = (EditCondition = "bOverride_EndColor"))
	FLinearColor EndColor = FLinearColor(1.0f, 1.0f, 1.0f, 0.0f);
};

/**
 * lilToon settings a lilToon Post Process Volume can override for the views it affects.
 * Like FPostProcessSettings, each value takes effect only when its override flag is set,
 * so overlapping volumes can each change different settings.
 */
USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonPostProcessSettings
{
	GENERATED_BODY()

	FlilToonPostProcessSettings()
		: bOverride_ReferenceIlluminanceOffset(false)
		, bOverride_PostExposure(false)
		, bOverride_Contrast(false)
		, bOverride_ColorFilter(false)
		, bOverride_HueShift(false)
		, bOverride_Saturation(false)
		, bOverride_GlowIntensity(false)
		, bOverride_GlowThreshold(false)
		, bOverride_GlowSize(false)
		, bOverride_GlowCoreTint(false)
		, bOverride_GlowHaloTint(false)
		, bOverride_LightWrapIntensity(false)
		, bOverride_LightWrapSize(false)
		, bOverride_ColorCastAmount(false)
		, bOverride_ColorCastSize(false)
		, bOverride_DiffusionIntensity(false)
		, bOverride_DiffusionSize(false)
		, bOverride_DiffusionBlendMode(false)
		, bOverride_DiffusionSpill(false)
		, bOverride_BokehCameraScale(false)
		, bOverride_BokehUniformSize(false)
		, bOverride_AmbientOcclusionIntensity(false)
		, bOverride_AmbientOcclusionRadius(false)
		, bOverride_AmbientOcclusionThickness(false)
		, bOverride_AmbientOcclusionColor(false)
		, bOverride_AmbientOcclusionBounce(false)
		, bOverride_AmbientOcclusionThreshold(false)
		, bOverride_AmbientOcclusionSoftness(false)
		, bOverride_CavityValley(false)
		, bOverride_CavityRidge(false)
	{
	}

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_ReferenceIlluminanceOffset : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_PostExposure : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_Contrast : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_ColorFilter : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_HueShift : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_Saturation : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_GlowIntensity : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_GlowThreshold : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_GlowSize : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_GlowCoreTint : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_GlowHaloTint : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_LightWrapIntensity : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_LightWrapSize : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_ColorCastAmount : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_ColorCastSize : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_DiffusionIntensity : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_DiffusionSize : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_DiffusionBlendMode : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_DiffusionSpill : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_BokehCameraScale : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_BokehUniformSize : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_AmbientOcclusionIntensity : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_AmbientOcclusionRadius : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_AmbientOcclusionThickness : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_AmbientOcclusionColor : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_AmbientOcclusionBounce : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_AmbientOcclusionThreshold : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_AmbientOcclusionSoftness : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_CavityValley : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Overrides", meta = (PinHiddenByDefault, InlineEditConditionToggle))
	uint8 bOverride_CavityRidge : 1;

	/**
	 * Built-in/URP only. Shifts the project Reference Illuminance by this many EV:
	 * effective reference = ReferenceIlluminanceLux x 2^Offset. +1 doubles the illuminance that maps to a Unity
	 * light intensity of one, and Built-in/URP output is converted back by the same factor, as HDRP does with camera exposure.
	 * Materials rendered with the HDRP profile are unaffected. Imported Unity lights keep the project reference.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Lighting", meta = (EditCondition = "bOverride_ReferenceIlluminanceOffset", DisplayName = "Reference Illuminance Offset (EV)", ClampMin = "-16.0", ClampMax = "24.0", UIMin = "-8.0", UIMax = "20.0", Delta = "0.1"))
	float ReferenceIlluminanceOffset = 0.0f;

	/**
	 * lilToon pixels only, applied where the dedicated lilToon color is composited into the scene.
	 * Scales the lilToon color by 2^PostExposure before contrast. Other objects and UE's color grading are not changed.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Color Grading", meta = (EditCondition = "bOverride_PostExposure", DisplayName = "Post Exposure (EV)", ClampMin = "-16.0", ClampMax = "16.0", UIMin = "-4.0", UIMax = "4.0", Delta = "0.1"))
	float PostExposure = 0.0f;

	/**
	 * lilToon pixels only. Contrast around middle gray 0.18: of the display color with the Reference Color composite,
	 * of the exposed scene (before the tonemapper) with Scene Integrated. 1 keeps the color.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Color Grading", meta = (EditCondition = "bOverride_Contrast", ClampMin = "0.01", ClampMax = "4.0", UIMin = "0.0", UIMax = "2.0", Delta = "0.01"))
	float Contrast = 1.0f;

	/** lilToon pixels only. Multiplies the color after contrast. White keeps the color. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Color Grading", meta = (EditCondition = "bOverride_ColorFilter", HideAlphaChannel))
	FLinearColor ColorFilter = FLinearColor::White;

	/** lilToon pixels only. Rotates every color around the gray axis by this many degrees. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Color Grading", meta = (EditCondition = "bOverride_HueShift", ClampMin = "-180.0", ClampMax = "180.0", Delta = "1.0"))
	float HueShift = 0.0f;

	/** lilToon pixels only. 0 is gray, 1 keeps the color, 2 doubles the distance from gray (Rec. 709 luminance). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Color Grading", meta = (EditCondition = "bOverride_Saturation", ClampMin = "0.0", ClampMax = "4.0", UIMin = "0.0", UIMax = "2.0", Delta = "0.01"))
	float Saturation = 1.0f;

	/** lilToon pixels only. A gradient over the lilToon color, after the color grading. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Para", meta = (DisplayName = "Para 1"))
	FlilToonParaSettings Para1;

	/** lilToon pixels only. A second gradient, over Para 1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Para", meta = (DisplayName = "Para 2"))
	FlilToonParaSettings Para2;

	/**
	 * Glow of the bright lilToon pixels, spreading over the scene around them. Taken from the lilToon color after the
	 * color grading and para. 0 is off.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Glow", meta = (EditCondition = "bOverride_GlowIntensity", ClampMin = "0.0", ClampMax = "16.0", UIMin = "0.0", UIMax = "4.0", Delta = "0.01"))
	float GlowIntensity = 0.0f;

	/**
	 * Only the luminance above this value glows: of the display color with the Reference Color composite, of the exposed
	 * scene (before the tonemapper) with Scene Integrated. 0 makes all of the lilToon color glow.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Glow", meta = (EditCondition = "bOverride_GlowThreshold", ClampMin = "0.0", ClampMax = "16.0", UIMin = "0.0", UIMax = "2.0", Delta = "0.01"))
	float GlowThreshold = 0.8f;

	/** Size of the widest glow blur in percent of the view width, as UE's Bloom Size. The smaller blurs are fractions of it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Glow", meta = (EditCondition = "bOverride_GlowSize", ClampMin = "0.1", ClampMax = "100.0", UIMin = "0.5", UIMax = "32.0", Delta = "0.1"))
	float GlowSize = 8.0f;

	/** Color of the smallest glow blur, near the bright pixels. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Glow", meta = (EditCondition = "bOverride_GlowCoreTint", HideAlphaChannel))
	FLinearColor GlowCoreTint = FLinearColor::White;

	/** Color of the widest glow blur. The blurs in between change from the core tint to this color. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Glow", meta = (EditCondition = "bOverride_GlowHaloTint", HideAlphaChannel))
	FLinearColor GlowHaloTint = FLinearColor(1.0f, 0.45f, 0.2f, 1.0f);

	/**
	 * lilToon pixels only. Adds the blurred background behind and around the lilToon pixels to their edges, as if its
	 * light wrapped around them. 0 is off.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Light Wrap", meta = (EditCondition = "bOverride_LightWrapIntensity", ClampMin = "0.0", ClampMax = "16.0", UIMin = "0.0", UIMax = "4.0", Delta = "0.01"))
	float LightWrapIntensity = 0.0f;

	/** How far the background light wraps into the lilToon pixels: the background blur in percent of the view width, as Glow Size. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Light Wrap", meta = (EditCondition = "bOverride_LightWrapSize", ClampMin = "0.1", ClampMax = "100.0", UIMin = "0.5", UIMax = "32.0", Delta = "0.1"))
	float LightWrapSize = 4.0f;

	/**
	 * lilToon pixels only. Shifts the lilToon color toward the hue of the background around it, keeping its brightness,
	 * like a white balance toward the scene. 0 is off, 1 multiplies the color by the background's hue fully.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Color Cast", meta = (EditCondition = "bOverride_ColorCastAmount", ClampMin = "0.0", ClampMax = "1.0", Delta = "0.01"))
	float ColorCastAmount = 0.0f;

	/**
	 * Blur of the background whose hue is cast, in percent of the view width. Where no background is within reach, the
	 * average of the whole visible background is used.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Color Cast", meta = (EditCondition = "bOverride_ColorCastSize", ClampMin = "0.1", ClampMax = "100.0", UIMin = "1.0", UIMax = "100.0", Delta = "0.1"))
	float ColorCastSize = 40.0f;

	/**
	 * Diffusion: a blurred copy of the lilToon pixels laid over the image at this opacity, for a soft, hazy look.
	 * Anime compositing typically uses about 0.3. 0 is off.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Diffusion", meta = (EditCondition = "bOverride_DiffusionIntensity", ClampMin = "0.0", ClampMax = "1.0", Delta = "0.01"))
	float DiffusionIntensity = 0.0f;

	/** Blur of the copy in percent of the view width, as Glow Size. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Diffusion", meta = (EditCondition = "bOverride_DiffusionSize", ClampMin = "0.1", ClampMax = "100.0", UIMin = "0.5", UIMax = "32.0", Delta = "0.1"))
	float DiffusionSize = 4.0f;

	/** Screen brightens softly; Lighten (compare light) only raises pixels darker than the blurred copy. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Diffusion", meta = (EditCondition = "bOverride_DiffusionBlendMode"))
	ElilToonDiffusionBlendMode DiffusionBlendMode = ElilToonDiffusionBlendMode::Screen;

	/** How much of the diffusion reaches the background around the lilToon pixels. 0 keeps it on lilToon pixels only. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Diffusion", meta = (EditCondition = "bOverride_DiffusionSpill", ClampMin = "0.0", ClampMax = "1.0", Delta = "0.01"))
	float DiffusionSpill = 1.0f;

	/**
	 * Reference Color composite only: with Scene Integrated, UE's depth of field already blurs the lilToon pixels.
	 * Blurs the lilToon pixels by the camera's depth of field (focal distance, f-stop, sensor width) at their own depth.
	 * 1 blurs them about as much as UE blurs the scene at the same depth; 0 is off. No effect while the camera's depth of field is off.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Bokeh", meta = (EditCondition = "bOverride_BokehCameraScale", ClampMin = "0.0", ClampMax = "4.0", UIMin = "0.0", UIMax = "2.0", Delta = "0.01"))
	float BokehCameraScale = 0.0f;

	/**
	 * Reference Color composite only. Blurs all lilToon pixels by this radius, in percent of the view width, whatever
	 * their depth, as anime compositing blurs a whole cel. Adds to the camera's blur. 0 is off.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Bokeh", meta = (EditCondition = "bOverride_BokehUniformSize", ClampMin = "0.0", ClampMax = "5.0", UIMin = "0.0", UIMax = "2.5", Delta = "0.01"))
	float BokehUniformSize = 0.0f;

	/**
	 * lilToon pixels only. Darkens the lilToon color where nearby surfaces block the light around it: creases, contact
	 * between parts, and the ground under the feet. Multiplied into the lilToon color after its opaque surfaces
	 * (Unity render queue 2500 and below) are drawn; later surfaces such as fur and refraction are not darkened.
	 * 0 is off, 1 darkens by the occluded share of the surroundings, higher values darken more.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Ambient Occlusion", meta = (EditCondition = "bOverride_AmbientOcclusionIntensity", ClampMin = "0.0", ClampMax = "4.0", UIMin = "0.0", UIMax = "2.0", Delta = "0.01"))
	float AmbientOcclusionIntensity = 0.0f;

	/** How far from a lilToon pixel surfaces occlude it, in centimeters. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Ambient Occlusion", meta = (EditCondition = "bOverride_AmbientOcclusionRadius", ClampMin = "1.0", ClampMax = "500.0", UIMin = "1.0", UIMax = "100.0", Delta = "0.5", Units = "cm"))
	float AmbientOcclusionRadius = 15.0f;

	/**
	 * Assumed depth of every occluder behind its visible surface, in centimeters. Small values let light pass behind
	 * thin occluders such as hair strands and fingers; large values darken everything behind an occluder.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Ambient Occlusion", meta = (EditCondition = "bOverride_AmbientOcclusionThickness", ClampMin = "0.5", ClampMax = "100.0", UIMin = "0.5", UIMax = "25.0", Delta = "0.1", Units = "cm"))
	float AmbientOcclusionThickness = 5.0f;

	/** Color that fully occluded lilToon pixels are multiplied by. Black darkens; a dark tint keeps a hue in the occlusion. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Ambient Occlusion", meta = (EditCondition = "bOverride_AmbientOcclusionColor", HideAlphaChannel))
	FLinearColor AmbientOcclusionColor = FLinearColor::Black;

	/**
	 * How much light bouncing between bright surfaces fills the occlusion in. Above 0, bright lilToon colors are
	 * occluded less than dark ones, each color channel by itself, so skin and white cloth keep their saturation instead
	 * of turning gray. At 0 every color is darkened alike; at 1 the occlusion all but disappears on bright colors. The
	 * brightness is that of the lilToon color as drawn, lighting included.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Ambient Occlusion", meta = (EditCondition = "bOverride_AmbientOcclusionBounce", ClampMin = "0.0", ClampMax = "1.0", Delta = "0.01"))
	float AmbientOcclusionBounce = 0.5f;

	/**
	 * With a Softness below 1: the amount of occlusion that the step from unoccluded to fully occluded closes in on.
	 * Occlusion below it fades out and occlusion above it fills up as Softness goes down. No effect at Softness 1.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Ambient Occlusion", meta = (EditCondition = "bOverride_AmbientOcclusionThreshold", ClampMin = "0.0", ClampMax = "1.0", Delta = "0.01"))
	float AmbientOcclusionThreshold = 0.25f;

	/**
	 * 1 keeps the smooth gradient of the occlusion. Lower values narrow it towards a step at the Threshold, as wide as
	 * this share of the occlusion range: a band of the occlusion color with a soft or a hard edge, like a second shade.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Ambient Occlusion", meta = (EditCondition = "bOverride_AmbientOcclusionSoftness", ClampMin = "0.01", ClampMax = "1.0", Delta = "0.01"))
	float AmbientOcclusionSoftness = 1.0f;

	/**
	 * lilToon pixels only. Darkens the lilToon color in a thin line where a surface bends inwards: wrinkles, the gaps
	 * between fingers, where a collar meets the neck. It comes from the curvature of the surface between neighboring
	 * pixels, normal maps included, measured in world units: a sharp crease is drawn in full when it is seen close and
	 * fades with distance, and a smooth curve of about 2 cm of radius or more gets no line at any size on screen. The
	 * line is as wide as a pixel of the lilToon passes and has no noise. Independent of the Intensity above; 0 is off.
	 * Opaque and Cutout materials of Unity render queue 2500 and below get it, scaled by their Ambient Occlusion Receive.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Ambient Occlusion", meta = (DisplayName = "Cavity Valley", EditCondition = "bOverride_CavityValley", ClampMin = "0.0", ClampMax = "2.5", Delta = "0.01"))
	float CavityValley = 0.0f;

	/**
	 * Like Cavity Valley, for where a surface folds outwards: brightens edges and the crests of folds. Only folds get
	 * the line; a round part such as a strand of hair or a finger stays as it is, however thin. 0 is off.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Ambient Occlusion", meta = (DisplayName = "Cavity Ridge", EditCondition = "bOverride_CavityRidge", ClampMin = "0.0", ClampMax = "2.5", Delta = "0.01"))
	float CavityRidge = 0.0f;
};

/** Blended para gradient of a view. Colors are premultiplied by their opacity, so the defaults leave the color unchanged. */
struct FlilToonParaViewData
{
	ElilToonParaShape Shape = ElilToonParaShape::Linear;
	ElilToonParaSpace Space = ElilToonParaSpace::Screen;
	ElilToonParaBlendMode BlendMode = ElilToonParaBlendMode::Multiply;
	FVector2f StartPoint = FVector2f(0.5f, 0.0f);
	FVector2f EndPoint = FVector2f(0.5f, 1.0f);
	/** RGB premultiplied by A, the opacity. */
	FLinearColor StartColor = FLinearColor::Transparent;
	FLinearColor EndColor = FLinearColor::Transparent;
};

/**
 * Per-view lilToon data blended from lilToon Post Process Volumes.
 * Stored by value in FFinalPostProcessSettings::BlendableManager, so it must stay trivially copyable.
 */
struct FlilToonPostProcessViewData
{
	/** Blended Built-in/URP reference illuminance offset in EV. Zero keeps the project reference. */
	float ReferenceIlluminanceOffsetEV = 0.0f;

	/** Blended lilToon-only color grading. The defaults leave the color unchanged. */
	float ColorGradingPostExposureEV = 0.0f;
	float ColorGradingContrast = 1.0f;
	FLinearColor ColorGradingFilter = FLinearColor::White;
	float ColorGradingHueShiftDegrees = 0.0f;
	float ColorGradingSaturation = 1.0f;

	/** Blended para gradients, in order. */
	FlilToonParaViewData Para[lilToon::PostProcess::NumParaSlots];

	/** Blended glow. Zero intensity is off. */
	float GlowIntensity = 0.0f;
	float GlowThreshold = 0.8f;
	float GlowSize = 8.0f;
	FLinearColor GlowCoreTint = FLinearColor::White;
	FLinearColor GlowHaloTint = FLinearColor(1.0f, 0.45f, 0.2f, 1.0f);

	/** Blended light wrap and color cast. Zero intensity / amount is off. */
	float LightWrapIntensity = 0.0f;
	float LightWrapSize = 4.0f;
	float ColorCastAmount = 0.0f;
	float ColorCastSize = 40.0f;

	/** Blended diffusion. Zero intensity is off. */
	float DiffusionIntensity = 0.0f;
	float DiffusionSize = 4.0f;
	ElilToonDiffusionBlendMode DiffusionBlendMode = ElilToonDiffusionBlendMode::Screen;
	float DiffusionSpill = 1.0f;

	/** Blended bokeh. Both zero is off. */
	float BokehCameraScale = 0.0f;
	float BokehUniformSize = 0.0f;

	/** Blended ambient occlusion. Zero intensity is off. Radius and thickness in centimeters. */
	float AmbientOcclusionIntensity = 0.0f;
	float AmbientOcclusionRadius = 15.0f;
	float AmbientOcclusionThickness = 5.0f;
	FLinearColor AmbientOcclusionColor = FLinearColor::Black;
	float AmbientOcclusionBounce = 0.5f;
	float AmbientOcclusionThreshold = 0.25f;
	float AmbientOcclusionSoftness = 1.0f;
	/** Blended cavity. Both zero is off. */
	float CavityValley = 0.0f;
	float CavityRidge = 0.0f;

	static FName GetFName()
	{
		static const FName Name(TEXT("lilToonPostProcessViewData"));
		return Name;
	}

	void SetBaseValues()
	{
		*this = FlilToonPostProcessViewData();
	}
};

/**
 * Scene-dependent lilToon settings for every lilToon draw of a view.
 *
 * Evaluated at the view location with the same priority, blend radius, blend weight and unbound rules as
 * Post Process Volumes, and blended per setting like them. It does not change or replace any engine
 * post-process setting: the scene's exposure and color grading stay in UE's Post Process Volume and camera.
 * This volume's ambient occlusion, color grading, para, color cast and light wrap change lilToon pixels only, and its glow and
 * diffusion come from lilToon pixels only; with the Scene Integrated composite UE's grading and tonemapper still apply after them.
 */
UCLASS(BlueprintType, autoexpandcategories = ("lilToon Post Process", "Volume Blending"), hidecategories = (Advanced, Collision, Volume, Brush, Attachment), meta = (DisplayName = "lilToon Post Process Volume"))
class LILTOONRUNTIME_API AlilToonPostProcessVolume : public AVolume, public IInterface_PostProcessVolume, public IBlendableInterface
{
	GENERATED_BODY()
public:
	AlilToonPostProcessVolume(const FObjectInitializer& ObjectInitializer);

	/** lilToon settings this volume overrides. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "lilToon Post Process", meta = (ShowOnlyInnerProperties))
	FlilToonPostProcessSettings Settings;

#if WITH_EDITORONLY_DATA
	/** Project Reference Illuminance with this volume's offset (without the override, the project value). The rendered value is the blend of all volumes at the view location. */
	UPROPERTY(VisibleAnywhere, Transient, Category = "lilToon Post Process", meta = (DisplayName = "Effective Reference Illuminance (lux)"))
	float EffectiveReferenceIlluminanceLux;
#endif

	/** Order among overlapping lilToon Post Process Volumes: a higher priority is applied later and wins. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Volume Blending")
	float Priority;

	/** Distance outside the volume over which its settings fade out. Ignored when Unbound. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Volume Blending", meta = (ClampMin = "0.0", UIMin = "0.0", UIMax = "6000.0"))
	float BlendRadius;

	/** Strength of this volume's settings, from 0 (none) to 1 (full). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Interp, Category = "Volume Blending", meta = (UIMin = "0.0", UIMax = "1.0"))
	float BlendWeight;

	/** Whether this volume affects any view. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Volume Blending")
	uint32 bEnabled : 1;

	/** Affects every view in the world instead of only views inside the volume. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Volume Blending", meta = (DisplayName = "Infinite Extent (Unbound)"))
	uint32 bUnbound : 1;

	/** Stable identity that orders otherwise equal volumes the same way on every load. Generated automatically. */
	UPROPERTY(TextExportTransient, NonPIEDuplicateTransient, NonTransactional)
	FGuid VolumeGuid;

	/** Project Reference Illuminance with this volume's offset when it overrides it, without blending with other volumes. */
	UFUNCTION(BlueprintPure, Category = "lilToon|Post Process")
	float GetEffectiveReferenceIlluminanceLux() const;

	/** Blended lilToon post-process data of a view. Defaults when no lilToon Post Process Volume affects the view. */
	static FlilToonPostProcessViewData GetViewData(const FSceneView& View);

	//~ Begin IInterface_PostProcessVolume Interface
	virtual bool EncompassesPoint(FVector Point, float SphereRadius, float* OutDistanceToPoint) override;
	virtual FPostProcessVolumeProperties GetProperties() const override;
#if DEBUG_POST_PROCESS_VOLUME_ENABLE
	virtual FString GetDebugName() const override { return GetActorNameOrLabel(); }
#endif
	//~ End IInterface_PostProcessVolume Interface

	//~ Begin IBlendableInterface Interface
	virtual void OverrideBlendableSettings(FSceneView& View, float Weight) const override;
	//~ End IBlendableInterface Interface

	//~ Begin AActor Interface
	virtual void PostUnregisterAllComponents() override;
	virtual void OnConstruction(const FTransform& Transform) override;
#if WITH_EDITOR
	/** An unbound volume always stays loaded, so its spatial loading cannot be switched on. */
	virtual bool CanChangeIsSpatiallyLoadedFlag() const override { return !bUnbound && Super::CanChangeIsSpatiallyLoadedFlag(); }
#endif
protected:
	virtual void PostRegisterAllComponents() override;
	//~ End AActor Interface

public:
	//~ Begin UObject Interface
	virtual void PostInitProperties() override;
	virtual void PostLoad() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual bool CanEditChange(const FProperty* InProperty) const override;
#endif
	//~ End UObject Interface

private:
	bool IsVolumeEnabled() const;
	void UpdateEffectiveReferenceIlluminanceDisplay();
#if WITH_EDITOR
	/** Rejoins the world's sorted volume list after this volume moved in an editor world. */
	void HandleEditorActorMoved(AActor* MovedActor);

	/** This volume's subscription to the editor's actor-moved notification, while registered in an editor world. */
	FDelegateHandle EditorActorMovedHandle;
#endif

	/** Engine post-process settings handed to the world blender: no engine overrides, only this volume as a blendable. */
	FPostProcessSettings BlendableOnlySettings;
};
