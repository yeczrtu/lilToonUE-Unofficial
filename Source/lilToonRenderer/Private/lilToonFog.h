#pragma once

#include "ShaderParameterMacros.h"

// HeightFogCommon.ush reads its constants through FogStruct, which lilToonCoreCommon.ush points at this struct.
// GetFogStructData() copies each of these members, so every one must exist under that name. Textures are left
// out: the cubemap read is compiled out and the volume comes from the view's own parameters.
BEGIN_SHADER_PARAMETER_STRUCT(FlilToonFogParameters, )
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

BEGIN_SHADER_PARAMETER_STRUCT(FlilToonSharedFogParameters, )
	SHADER_PARAMETER_STRUCT(FlilToonFogParameters, Fog)
	SHADER_PARAMETER_STRUCT(FlilToonFogParameters, FogISR)
END_SHADER_PARAMETER_STRUCT()
