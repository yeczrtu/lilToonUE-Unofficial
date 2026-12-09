#pragma once

#include "CoreMinimal.h"
#include "RenderGraphResources.h"
#include "ShaderParameterStruct.h"

class FRDGBuilder;
class FViewInfo;
struct FlilToonViewResources;
struct FlilToonViewRenderContext;

namespace lilToon::ShadowMap
{
// Faces 0-3: cascades, 4-11: local lights, 12-19: characters. Cascades and characters share
// the directional atlas; keep in sync with LIL_SHADOW_CHARACTER_FACE in lilToonShadowMap.ush.
// With MainControls.x set the main light's scene shadow is the engine's (lilToonEngineShadow.h):
// its cascades (DirectionalAtlas is then the engine's atlas, read only) or its virtual shadow
// map, looked up where the material shades. Character tiles move to the local atlas.
// EngineLocalLights marks the local lights whose shadow is the engine's: a virtual shadow map,
// a spot light's region of the engine atlas the material binds, or the one engine cube map it
// binds. Only the other local lights get faces of their own.
constexpr int32 CharacterFaceBegin = 12;
constexpr int32 MaxCharacters = 8;
constexpr int32 MaxFaces = CharacterFaceBegin + MaxCharacters;
// Spot lights read from the one engine shadow depth atlas the material binds.
constexpr int32 MaxEngineSpots = 8;
static_assert(MaxFaces <= 32, "Face visibility masks are 32 bits.");
}

BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FlilToonShadowMapUniform, )
	SHADER_PARAMETER(uint32, DebugMode)
	SHADER_PARAMETER(FVector4f, Controls) // cascades, local lights, distance, blend fraction
	SHADER_PARAMETER(FVector4f, MainControls) // main source (0 own, 1 engine cascades, 2 engine virtual shadow map), cascade distance, cascade blend fraction, character tiles in the local atlas
	SHADER_PARAMETER(FVector4f, CharacterFar) // direction to the main light, how much of a character's bounding sphere the engine's shadow skips
	SHADER_PARAMETER(FVector4f, EngineVirtual) // the main light's virtual shadow map id, engine local lights, soft filter flag
	SHADER_PARAMETER_ARRAY(FVector4f, CharacterSpheres, [lilToon::ShadowMap::MaxCharacters]) // relative to Origin, radius
	SHADER_PARAMETER(FVector4f, Splits)
	SHADER_PARAMETER(FVector3f, OriginHigh)
	SHADER_PARAMETER(FVector3f, OriginLow)
	SHADER_PARAMETER(FVector3f, CameraForward)
	SHADER_PARAMETER(FVector4f, AtlasInvSize) // directional xy, local zw
	SHADER_PARAMETER(FVector4f, CharacterControls) // sampled tiles, region min Y, region width, region height (texels)
	SHADER_PARAMETER_ARRAY(FMatrix44f, Matrices, [lilToon::ShadowMap::MaxFaces])
	SHADER_PARAMETER_ARRAY(FVector4f, Tiles, [lilToon::ShadowMap::MaxFaces]) // normalized scale and offset including guard
	SHADER_PARAMETER_ARRAY(FVector4f, FaceControls, [lilToon::ShadowMap::MaxFaces]) // bias, soft, strength (characters: distance weight), lighting channel
	SHADER_PARAMETER_ARRAY(FVector4f, LocalIndices, [8]) // packed additional-light index -> local slot + 1
	SHADER_PARAMETER_ARRAY(FVector4f, LocalLights, [4]) // additional index, first face, face count, near
	SHADER_PARAMETER_ARRAY(FVector4f, LocalPositions, [4]) // relative to Origin; w = filter footprint
	SHADER_PARAMETER_ARRAY(FVector4f, EngineLocalLights, [32]) // per additional light: virtual shadow map id or spot slot, strength, lighting channels, kind (0 none, 1 virtual, 2 spot, 3 cube)
	SHADER_PARAMETER_ARRAY(FMatrix44f, EngineSpotMatrices, [lilToon::ShadowMap::MaxEngineSpots]) // relative to Origin -> the spot shadow's clip
	SHADER_PARAMETER_ARRAY(FVector4f, EngineSpotTiles, [lilToon::ShadowMap::MaxEngineSpots]) // the shadow's rectangle in atlas UV: scale, offset
	SHADER_PARAMETER_ARRAY(FVector4f, EngineSpotControls, [lilToon::ShadowMap::MaxEngineSpots]) // inverse max subject depth, receiver bias, atlas inv width, atlas inv height
	SHADER_PARAMETER_ARRAY(FMatrix44f, EngineCubeMatrices, [6]) // the engine's face view-projections, light-relative
	SHADER_PARAMETER(FVector4f, EngineCube) // light position relative to Origin, inverse radius
	SHADER_PARAMETER(FVector4f, EngineCubeControls) // depth bias, slope depth bias, max slope depth bias, inverse resolution
	SHADER_PARAMETER_SAMPLER(SamplerComparisonState, ComparisonSampler)
END_GLOBAL_SHADER_PARAMETER_STRUCT()

/** World-space matrices remain double precision until converted at the draw boundary. */
struct FlilToonShadowMapResources
{
	FRDGTextureRef DirectionalAtlas = nullptr;
	FRDGTextureRef LocalAtlas = nullptr;
	/** The main light's shadow is the engine's virtual shadow map; there is no directional atlas. */
	bool bEngineVirtual = false;
	bool bCharactersInLocalAtlas = false;
	/** The engine's shadow depth atlas holding the spot lights in EngineSpotMatrices, read only. */
	FRDGTextureRef EngineSpotAtlas = nullptr;
	/** The engine's cube map for the point or rect light marked as a cube, read only. */
	FRDGTextureRef EngineCube = nullptr;
	FlilToonShadowMapUniform Parameters = {};
};

void AddlilToonShadowMapPasses(FRDGBuilder& GraphBuilder, const FViewInfo& View,
	FlilToonViewResources& Resources, const FlilToonViewRenderContext& Context);
TUniformBufferRef<FlilToonShadowMapUniform> CreatelilToonShadowMapUniform(
	FRDGBuilder& GraphBuilder, const FlilToonShadowMapResources* Resources);
void AddlilToonStandardShadowMesh(class FMeshPassDrawListContext* DrawContext, const class FScene* Scene,
	const FViewInfo& View, const struct FMeshBatch& Mesh, const class FPrimitiveSceneProxy* Proxy, int32 StaticMeshId,
	float SlopeBias = 1.0f, float ConstantBias = 1.0f);
