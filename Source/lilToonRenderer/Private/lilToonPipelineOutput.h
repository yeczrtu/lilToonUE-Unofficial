#pragma once

#include "CoreMinimal.h"
#include "RHIResources.h"
#include "ShaderParameterStruct.h"
#include "lilToonCompositePass.h"

class FSceneView;

// HeightFogCommon.ush reads its fog constants through FogStruct, which the adapter
// points at this struct; its GetFogStructData() copies each of these members into
// FogStructData, so every one must exist under that name. Textures are left out: the
// adapter compiles out the cubemap and volume reads, and samples the volume from the
// shared environment atlas so the full shader stays within 64 SRVs.
BEGIN_SHADER_PARAMETER_STRUCT(FlilToonPipelineFogEyeParameters, )
	SHADER_PARAMETER(FVector4f, ExponentialFogParameters)
	SHADER_PARAMETER(FVector4f, ExponentialFogParameters2)
	SHADER_PARAMETER(FVector4f, ExponentialFogColorParameter)
	SHADER_PARAMETER(FVector4f, ExponentialFogParameters3)
	SHADER_PARAMETER(FVector4f, SkyAtmosphereAmbientContributionColorScale)
	SHADER_PARAMETER(FVector4f, InscatteringLightDirection)
	SHADER_PARAMETER(FVector4f, DirectionalInscatteringColor)
	SHADER_PARAMETER(FVector2f, SinCosInscatteringColorCubemapRotation)
	SHADER_PARAMETER(FVector3f, FogInscatteringTextureParameters)
	SHADER_PARAMETER(float, EndDistance)
	SHADER_PARAMETER(float, ApplyVolumetricFog)
	SHADER_PARAMETER(float, VolumetricFogStartDistance)
	SHADER_PARAMETER(float, VolumetricFogNearFadeInDistanceInv)
	SHADER_PARAMETER(FVector3f, VolumetricFogAlbedo)
	SHADER_PARAMETER(float, VolumetricFogPhaseG)
	SHADER_PARAMETER(float, SkyLightCaptureAffectsHeightFogStrength)
	SHADER_PARAMETER(float, SkyLightCaptureAffectsHeightFogRoughness)
	SHADER_PARAMETER(float, SkyLightCaptureAffectsHeightFogMipCount)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FlilToonPipelineSharedFogParameters, )
	SHADER_PARAMETER_STRUCT(FlilToonPipelineFogEyeParameters, Fog)
	SHADER_PARAMETER_STRUCT(FlilToonPipelineFogEyeParameters, FogISR)
END_SHADER_PARAMETER_STRUCT()

// Shared scalar-only view data; adding this buffer consumes no texture/SRV slot.
BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FlilToonPipelineOutputParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FLilTonemapCompParameters, Compensation)
	SHADER_PARAMETER_STRUCT(FlilToonPipelineSharedFogParameters, Shared)
	// Built-in/URP counterpart of HDRP's camera exposure: 2^-offset of the view's reference illuminance.
	SHADER_PARAMETER(float, BuiltInShadingExposure)
END_GLOBAL_SHADER_PARAMETER_STRUCT()

/** Camera exposure, independent of where the dedicated target is composited. */
float GetlilToonCameraExposureScale(const FSceneView& View);

/**
 * Built-in/URP reference illuminance offset of a view in EV: the lilToon Post Process Volume blend plus
 * r.lilToon.Pipeline.ReferenceIlluminanceOffset, clamped to the supported range. Render thread.
 */
float GetlilToonReferenceIlluminanceOffsetEV(const FSceneView& View);

/** SceneIntegrated: pre-exposed scene-linear. ReferenceColor: linear reference. */
FUniformBufferRHIRef CreatelilToonPipelineOutputUniformBuffer(const FSceneView& View);
