#pragma once

#include "CoreMinimal.h"
#include "RenderGraphDefinitions.h"
#include "ShaderParameterMacros.h"
#include "lilToonFog.h"

class FLightSceneProxy;
class FViewInfo;

namespace lilToon::Core
{
constexpr int32 MaxCascades = 4;
/** Bits of a draw's light mask; the budget itself is r.lilToon.MaxLocalLights. */
constexpr int32 MaxLocalLights = 8;
}

/** Everything lilToonCore.usf reads about a view. Has a static slot, so draws do not bind it. */
BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FlilToonCoreViewParameters, )
	// Main light. Direction to the light; color in units of the reference illuminance.
	SHADER_PARAMETER(FVector4f, MainLightDirection)
	SHADER_PARAMETER(FVector4f, MainLightColor)
	SHADER_PARAMETER(float, InvReferenceIlluminance)
	// 0 none, 1 the engine's cascades, 2 the engine's virtual shadow map.
	SHADER_PARAMETER(uint32, ShadowSource)
	SHADER_PARAMETER(int32, VirtualShadowMapId)
	SHADER_PARAMETER(uint32, CascadeCount)
	SHADER_PARAMETER(FVector4f, CascadeEnds)
	SHADER_PARAMETER_ARRAY(FMatrix44f, CascadeMatrices, [lilToon::Core::MaxCascades])
	SHADER_PARAMETER_ARRAY(FVector4f, CascadeTiles, [lilToon::Core::MaxCascades])
	SHADER_PARAMETER_ARRAY(FVector4f, CascadeScales, [lilToon::Core::MaxCascades])
	SHADER_PARAMETER(FVector2f, CascadeAtlasInvSize)
	SHADER_PARAMETER(float, CascadeBias)
	SHADER_PARAMETER(uint32, ResetHistory)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, CascadeAtlas)
	SHADER_PARAMETER_SAMPLER(SamplerComparisonState, CascadeSampler)
	SHADER_PARAMETER_SAMPLER(SamplerState, LinearClampSampler)
	// Local lights.
	SHADER_PARAMETER_ARRAY(FVector4f, LocalPositionAndInvRadius, [lilToon::Core::MaxLocalLights])
	SHADER_PARAMETER_ARRAY(FVector4f, LocalColorAndFalloff, [lilToon::Core::MaxLocalLights])
	SHADER_PARAMETER_ARRAY(FVector4f, LocalDirectionAndConeScale, [lilToon::Core::MaxLocalLights])
	// x: cosine of the outer cone, y: virtual shadow map id or -1.
	SHADER_PARAMETER_ARRAY(FVector4f, LocalExtra, [lilToon::Core::MaxLocalLights])
	// Environment.
	SHADER_PARAMETER(uint32, SkyEnabled)
	SHADER_PARAMETER(uint32, VolumeEnabled)
	SHADER_PARAMETER(FMatrix44f, VolumeTranslatedWorldToClip)
	SHADER_PARAMETER(FVector4f, VolumeGridZParams)
	SHADER_PARAMETER(FVector4f, VolumeUVScaleAndMax)
	SHADER_PARAMETER_RDG_TEXTURE(Texture3D, Volume0)
	SHADER_PARAMETER_RDG_TEXTURE(Texture3D, Volume1)
	// Fog. 0 none, 1 height fog, 2 height fog behind the volumetric grid.
	SHADER_PARAMETER(uint32, FogEnabled)
	SHADER_PARAMETER_STRUCT(FlilToonSharedFogParameters, Shared)
	SHADER_PARAMETER(FMatrix44f, FogTranslatedWorldToClip)
	SHADER_PARAMETER(FVector4f, FogGridZParams)
	SHADER_PARAMETER(FVector4f, FogUVScaleAndMax)
	SHADER_PARAMETER(FVector4f, FogGridControls)
	SHADER_PARAMETER_RDG_TEXTURE(Texture3D, FogVolume)
	// Tone. LookScaleBias: UVW scale and bias, intensity limit, film curve input to scene color.
	SHADER_PARAMETER(FVector4f, LookScaleBias)
	SHADER_PARAMETER_RDG_TEXTURE(Texture3D, LookLUT)
	SHADER_PARAMETER_RDG_TEXTURE(Texture3D, FilmLUT)
	SHADER_PARAMETER_RDG_TEXTURE(Texture3D, FilmInverseLUT)
	SHADER_PARAMETER(float, FilmLUTSize)
	// The scene color a fake shadow falls on, copied from the pixel FakeShadowOrigin on.
	SHADER_PARAMETER(FIntPoint, FakeShadowOrigin)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D, FakeShadowScene)
END_GLOBAL_SHADER_PARAMETER_STRUCT()

namespace lilToon::Core
{
struct FLocalLights
{
	/** World-space bounding spheres of the lights in the view parameters, in their order. */
	TArray<FSphere, TFixedAllocator<MaxLocalLights>> Bounds;

	uint32 GetMask(const FBoxSphereBounds& Receiver) const;
};

/** Receivers: the bounds of the lilToon meshes in the view. Local lights that reach none are left out. */
FlilToonCoreViewParameters* CreateViewParameters(
	FRDGBuilder& GraphBuilder, const FViewInfo& View, TConstArrayView<FBoxSphereBounds> Receivers, FLocalLights& OutLocalLights);

/** Bound where a pass runs lilToon's vertex shader before the lights are known. */
TRDGUniformBufferRef<FlilToonCoreViewParameters> CreateEmptyViewUniformBuffer(FRDGBuilder& GraphBuilder);

/** Tables of the toon look at the view's film curve and exposure (lilToonCoreLook.cpp). */
struct FLook
{
	/** Authored display color to the film curve input that shows its look. */
	FRDGTextureRef Input = nullptr;
	/** Film curve input to the display color it shows, and back. */
	FRDGTextureRef Film = nullptr;
	FRDGTextureRef Inverse = nullptr;
	/** UVW scale and bias of Input and Inverse, intensity limit, film curve input to scene color. */
	FVector4f ScaleBias = FVector4f(ForceInitToZero);
};
FLook GetLook(FRDGBuilder& GraphBuilder, const FViewInfo& View);
}
