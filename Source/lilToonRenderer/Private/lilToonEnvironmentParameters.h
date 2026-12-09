#pragma once

#include "ShaderParameterStruct.h"

BEGIN_SHADER_PARAMETER_STRUCT(FlilToonFogVolumeShaderParameters, )
	SHADER_PARAMETER(float, Enabled)
	SHADER_PARAMETER(FMatrix44f, TranslatedWorldToClip)
	SHADER_PARAMETER(FVector3f, GridZParams)
	SHADER_PARAMETER(float, InvGridSizeZ)
	SHADER_PARAMETER(FVector2f, ScreenToResourceUV)
	SHADER_PARAMETER(FVector2f, UVMax)
	SHADER_PARAMETER(FIntVector, TextureSize)
	SHADER_PARAMETER(FIntPoint, AtlasOrigin)
	SHADER_PARAMETER(uint32, TilesPerRow)
	SHADER_PARAMETER(float, MaxDistance)
	SHADER_PARAMETER(float, StartDistance)
	SHADER_PARAMETER(float, OneOverPreExposure)
END_SHADER_PARAMETER_STRUCT()

// The descriptors belong to the current render graph. A stereo eye may read
// the primary eye's volume, but positions always arrive in the receiver eye's
// translated world space.
BEGIN_SHADER_PARAMETER_STRUCT(FlilToonEnvironmentEyeShaderParameters, )
	// 1 = current-frame volume, 0 = non-Lumen view, -1 = requested but unavailable.
	SHADER_PARAMETER(float, VolumeEnabled)
	SHADER_PARAMETER(FMatrix44f, TranslatedWorldToVolumeClip)
	SHADER_PARAMETER(FVector3f, TranslatedWorldOffset)
	SHADER_PARAMETER(FVector3f, GridZParams)
	SHADER_PARAMETER(FIntVector, GridSize)
	SHADER_PARAMETER(FVector2f, ScreenToResourceUV)
	SHADER_PARAMETER(FVector2f, ScreenToResourceMaxUV)
	SHADER_PARAMETER(FIntVector, HistoryTextureSize)
	SHADER_PARAMETER(FIntPoint, VolumeAtlasOrigin)
	SHADER_PARAMETER(uint32, VolumeTilesPerRow)
	SHADER_PARAMETER_STRUCT(FlilToonFogVolumeShaderParameters, Fog)
END_SHADER_PARAMETER_STRUCT()

BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FlilToonEnvironmentShaderParameters, )
	SHADER_PARAMETER_STRUCT(FlilToonEnvironmentEyeShaderParameters, Eye)
	SHADER_PARAMETER_STRUCT(FlilToonEnvironmentEyeShaderParameters, EyeISR)
	// Non-stereo fog uses UE's original volume. Stereo fog continues to share
	// the atlas with Sky SH, GI and reference shadow depth.
	SHADER_PARAMETER(uint32, DirectFogEnabled)
	SHADER_PARAMETER_RDG_TEXTURE(Texture3D, DirectFogVolume)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, Atlas)
	SHADER_PARAMETER(FVector2f, AtlasInvSize)
	SHADER_PARAMETER(FIntVector4, ReferenceAtlasRect)
	// The view's film LUT (lilToonFilmLUT.h), one Size x Size tile per slice. Mesh
	// shaders have no SRV slot left for a separate volume. Size 0: not present.
	SHADER_PARAMETER(FIntPoint, FilmLUTAtlasOrigin)
	SHADER_PARAMETER(uint32, FilmLUTTilesPerRow)
	SHADER_PARAMETER(int32, FilmLUTSize)
	// The Toon Look table (lilToonLookLUT.h): one Size^3 table per exposure region, stacked
	// along Z and laid out like the film LUT. Present only while that tonemap compensation
	// mode is selected. Size 0: not present.
	SHADER_PARAMETER(FIntPoint, LookLUTAtlasOrigin)
	// The view's white level: the atlas texel of authored white in the view's region
	// (GetlilToonViewLookRegion). One texel for the whole view, so it is located once here
	// rather than with an integer division in every pixel.
	SHADER_PARAMETER(FIntPoint, LookLUTViewWhiteTexel)
	SHADER_PARAMETER(uint32, LookLUTTilesPerRow)
	SHADER_PARAMETER(int32, LookLUTSize)
	SHADER_PARAMETER_SAMPLER(SamplerState, HistorySampler)
END_GLOBAL_SHADER_PARAMETER_STRUCT()
