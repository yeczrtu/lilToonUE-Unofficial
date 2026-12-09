#pragma once

#include "lilToonRenderResources.h"
#include "lilToonTypes.h"
#include "ShaderParameterStruct.h"

struct FPostProcessMaterialInputs;
struct FScreenPassTexture;
class FSceneView;
class FRDGBuilder;

// Tonemap compensation parameters for the composite pass.
// Bound with SHADER_PARAMETER_STRUCT_INCLUDE so the HLSL
// global names match the member names (lilToonTonemapCompensation.ush).
BEGIN_SHADER_PARAMETER_STRUCT(FLilTonemapCompParameters, )
	SHADER_PARAMETER(uint32, TonemapCompMode)
	SHADER_PARAMETER(uint32, bTonemapCompPreTonemapOutput)
	SHADER_PARAMETER(float, TonemapCompHighlightCompression)
	SHADER_PARAMETER(float, TonemapCompMaxSceneIntensity)
	SHADER_PARAMETER(FVector2f, TonemapCompShadowPreserveRange)
	SHADER_PARAMETER(float, TonemapCompAdaptationLuminance)
	SHADER_PARAMETER(float, TonemapCompChromaProtection)
	SHADER_PARAMETER(float, TonemapCompWhitePull)
	SHADER_PARAMETER(float, TonemapCompDarkChromaTaper)
	SHADER_PARAMETER(float, TonemapCompPreExposure)
	SHADER_PARAMETER(float, TonemapCompGlobalExposure)
	SHADER_PARAMETER(float, TonemapCompBlueCorrection)
	SHADER_PARAMETER(float, TonemapCompExpandGamut)
	SHADER_PARAMETER(float, TonemapCompToneCurveAmount)
	SHADER_PARAMETER(float, TonemapCompViewShadingExposure)
END_SHADER_PARAMETER_STRUCT()

// CPU-side resolved tonemap compensation inputs (settings + CVar overrides +
// view exposure).
struct FlilToonTonemapCompensationInputs
{
	uint32 Mode = static_cast<uint32>(ElilToonPreTonemapCompositeMode::AdaptiveOkLCh);
	uint32 bPreTonemapOutput = 0;
	float HighlightCompression = 0.0f;
	float MaxSceneIntensity = 64.0f;
	FVector2f ShadowPreserveRange = FVector2f(0.0f, 0.2f);
	float AdaptationLuminance = 1.0f;
	float ChromaProtection = 1.0f;
	float WhitePull = 1.0f;
	float DarkChromaTaper = 0.65f;
	float PreExposure = 1.0f;
	float GlobalExposure = 1.0f;
	float BlueCorrection = 0.6f;
	float ExpandGamut = 1.0f;
	float ToneCurveAmount = 1.0f;
	// H of the view's render pipeline (lilToonPipelineOutput.ush, Get_lilToon_PipelineShadingExposure):
	// HDRP's camera exposure, 2^-reference offset for Built-in/URP. 1 outside Scene Integrated.
	float ViewShadingExposure = 1.0f;
	// Toon Look. These shape the baked tables (lilToonLookLUT.cpp).
	float LookWhiteIntensity = 3.5f;
	float LookPunch = 0.5f;
	float LookVibrance = 0.2f;
	float LookExposureFollow = 1.0f;
};

// Includes the renderer enable CVar. Render thread only.
bool IslilToonPreTranslucencyCompositeActive();

bool IslilToonSceneIntegratedCompositeLocation(ElilToonCompositeLocation CompositeLocation);

FlilToonTonemapCompensationInputs GatherlilToonTonemapCompensationInputs(
	const FSceneView& View,
	ElilToonCompositeLocation CompositeLocation);

void SetlilToonTonemapCompParameters(
	FLilTonemapCompParameters& OutParameters,
	const FlilToonTonemapCompensationInputs& Inputs);

// Converts a value in the composite's domain to an exposed one: 1 for Reference Color; GlobalExposure / PreExposure
// for Scene Integrated, whose composite takes the lilToon color to the film curve input scaled by PreExposure /
// GlobalExposure. The lilToon color target itself holds display-referred colors in both modes.
float GetlilToonExposureScale(const FlilToonTonemapCompensationInputs& Inputs);

// Effective AA mode used when resolving the lilToon color target in composite
// style passes (matches the composite pass shader parameter logic).
uint32 GetlilToonCompositeResolveAAMode(const FSceneView& View);

FScreenPassTexture AddlilToonCompositePass(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	const FPostProcessMaterialInputs& Inputs,
	ElilToonCompositeLocation CompositeLocation,
	const FlilToonViewResources* ViewResources);
