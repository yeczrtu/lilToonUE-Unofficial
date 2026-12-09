#pragma once

#include "CoreMinimal.h"
#include "RenderGraphFwd.h"
#include "ScreenPass.h"
#include "ShaderParameterMacros.h"

class FViewInfo;
struct FlilToonTonemapCompensationInputs;

// lilToon-only color grading of the composite: Color' = M * (Scale * pow(Color, Contrast)).
// Set by lilToonCompositePass.cpp; LIL_COLOR_GRADING of lilToonPostProcessColor.ush.
BEGIN_SHADER_PARAMETER_STRUCT(FlilToonColorGradingParameters, )
	SHADER_PARAMETER(FVector4f, ColorGradingMatrixR)
	SHADER_PARAMETER(FVector4f, ColorGradingMatrixG)
	SHADER_PARAMETER(FVector4f, ColorGradingMatrixB)
	SHADER_PARAMETER(float, ColorGradingScale)
	SHADER_PARAMETER(float, ColorGradingContrast)
END_SHADER_PARAMETER_STRUCT()

// Para gradients of the lilToon Post Process Volume; LIL_PARA of lilToonPostProcessColor.ush.
BEGIN_SHADER_PARAMETER_STRUCT(FlilToonParaParameters, )
	SHADER_PARAMETER_ARRAY(FVector4f, ParaPoints, [2])
	SHADER_PARAMETER_ARRAY(FVector4f, ParaStartColors, [2])
	SHADER_PARAMETER_ARRAY(FVector4f, ParaEndColors, [2])
	SHADER_PARAMETER(FUintVector4, ParaModes)
	SHADER_PARAMETER(FVector4f, ParaLilViewRect)
	SHADER_PARAMETER(FVector2f, ParaLilTextureSize)
	SHADER_PARAMETER(float, ParaExposureScale)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, ParaBounds)
END_SHADER_PARAMETER_STRUCT()

// Glow added over the composite; LIL_GLOW of lilToonComposite.usf.
BEGIN_SHADER_PARAMETER_STRUCT(FlilToonGlowCompositeParameters, )
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, GlowTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, GlowSampler)
	SHADER_PARAMETER(FScreenTransform, SvPositionToGlowUV)
	SHADER_PARAMETER(float, GlowOutputScale)
END_SHADER_PARAMETER_STRUCT()

// Color cast and light wrap; LIL_BACKGROUND of lilToonPostProcessColor.ush.
BEGIN_SHADER_PARAMETER_STRUCT(FlilToonBackgroundParameters, )
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, BackgroundWrapTexture)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, BackgroundCastTexture)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, BackgroundViewTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, BackgroundSampler)
	SHADER_PARAMETER(FScreenTransform, LilUVToBackgroundUV)
	SHADER_PARAMETER(float, LightWrapIntensity)
	SHADER_PARAMETER(float, ColorCastAmount)
	SHADER_PARAMETER(float, BackgroundExposureScale)
END_SHADER_PARAMETER_STRUCT()

// Diffusion laid over the composite; LIL_DIFFUSION of lilToonComposite.usf.
BEGIN_SHADER_PARAMETER_STRUCT(FlilToonDiffusionCompositeParameters, )
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, DiffusionTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, DiffusionSampler)
	SHADER_PARAMETER(FScreenTransform, SvPositionToDiffusionUV)
	SHADER_PARAMETER(float, DiffusionIntensity)
	SHADER_PARAMETER(float, DiffusionSpill)
	SHADER_PARAMETER(uint32, DiffusionBlendMode)
	SHADER_PARAMETER(float, DiffusionExposureScale)
END_SHADER_PARAMETER_STRUCT()

struct FlilToonPostProcessEffectsInputs
{
	// Resolved dedicated lilToon color (premultiplied, A = coverage) and its viewport.
	FRDGTextureRef lilColor = nullptr;
	FIntRect lilViewRect;
	// The composite's input scene color (the scene before the lilToon pixels) and whether it is encoded for an SDR
	// display (Reference Color after the tonemapper).
	FScreenPassTexture SceneColor;
	bool bSceneColorSRGB = false;
	// Render target viewport of the composite.
	FScreenPassTextureViewport OutputViewport;
	// Converts composite values to exposed ones: 1 for Reference Color, GlobalExposure / PreExposure for Scene Integrated.
	float ExposureScale = 1.0f;
	// The composite's tonemap compensation: the glow source takes the lilToon color into the composite's domain the
	// same way (lilToonTonemapCompensation.ush, LilTonemapComp_ResolveCompositeColor).
	const FlilToonTonemapCompensationInputs* Compensation = nullptr;
	// The composite's color grading, which the glow source applies too.
	const FlilToonColorGradingParameters* ColorGrading = nullptr;
	bool bColorGrading = false;
};

struct FlilToonPostProcessEffects
{
	bool bPara = false;
	bool bGlow = false;
	// Color cast or light wrap.
	bool bBackground = false;
	bool bDiffusion = false;
};

/**
 * Para, color cast, light wrap, diffusion and glow of the lilToon Post Process Volume for one composite. Sets their
 * composite parameters and adds the passes they need before the composite: the lilToon Bounds of paras, the background
 * source, downsamples and blurs of the color cast and light wrap, and the lilToon source, downsamples and blurs of the
 * diffusion and the glow.
 * Adds nothing and returns false for each effect no volume sets (or whose console variable is 0).
 */
FlilToonPostProcessEffects AddlilToonPostProcessEffectPasses(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonPostProcessEffectsInputs& Inputs,
	FlilToonParaParameters& OutPara,
	FlilToonBackgroundParameters& OutBackground,
	FlilToonDiffusionCompositeParameters& OutDiffusion,
	FlilToonGlowCompositeParameters& OutGlow);
