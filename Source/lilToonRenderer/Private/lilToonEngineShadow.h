#pragma once

#include "CoreMinimal.h"
#include "Misc/EngineVersionComparison.h"
#include "RenderGraphFwd.h"
#include "RenderUtils.h"
#include "ShaderCore.h"
#include "ShaderParameterMacros.h"
#include "VirtualShadowMapDefinitions.h"

class FLightSceneProxy;
class FProjectedShadowInfo;
class FRDGBuilder;
class FViewInfo;

/**
 * Shadow data the engine already rendered for the main directional light of one view.
 * It is read from what the renderer prepares for forward-lit surfaces
 * (FViewInfo::ForwardLightingResources), which is complete before the lilToon passes run.
 */
enum class ElilToonEngineDirectionalShadow : uint8
{
	None,
	/** Conventional cascades in one shadow depth atlas. */
	Cascades,
	/** A virtual shadow map clipmap, alone or next to cascades. */
	VirtualShadowMap,
};

ElilToonEngineDirectionalShadow QuerylilToonEngineDirectionalShadow(
	const FViewInfo& View, const FLightSceneProxy* MainLight);

/**
 * ShadowMap backend: what this view takes from the engine in place of lilToon's own cascades.
 * None keeps lilToon's own. Every source is read where the material shades: the cascades
 * from the engine's atlas, a clipmap through the engine's virtual shadow map lookup.
 */
ElilToonEngineDirectionalShadow SelectlilToonEngineDirectionalShadow(const FViewInfo& View, const FLightSceneProxy* MainLight);

/** The engine's cascades expressed the way lilToonShadowMap.ush addresses a shadow face. */
struct FlilToonEngineCascades
{
	static constexpr int32 MaxCascades = 4;
	FRDGTextureRef Atlas = nullptr;
	FIntPoint AtlasExtent = FIntPoint::ZeroValue;
	int32 Count = 0;
	/** The view's translated world -> face clip: XY spans the cascade's tile, Z is the atlas depth (0 at the light). */
	FMatrix TranslatedWorldToFace[MaxCascades];
	/** Tile scale (XY) and offset (ZW) in atlas UV. */
	FVector4f Tiles[MaxCascades];
	/** View depth at which each cascade ends. */
	float SplitFar[MaxCascades] = {};
	/** Atlas depth per world unit along the light. */
	float DepthPerUnit[MaxCascades] = {};
	/** World size of one atlas texel. */
	float WorldTexelSize[MaxCascades] = {};
};

bool GatherlilToonEngineCascades(const FViewInfo& View, const FLightSceneProxy* MainLight, FlilToonEngineCascades& Out, bool bRequireFullDistance = true);

/**
 * The shaders that sample the engine's virtual shadow maps (material passes and the attenuation
 * export) compile the lookup in only where the platform has them; elsewhere they never select them.
 */
inline bool UseslilToonEngineVirtualShadowMaps(EShaderPlatform Platform)
{
	return !IsMobilePlatform(Platform) && IsFeatureLevelSupported(Platform, ERHIFeatureLevel::SM6) &&
		DoesPlatformSupportVirtualShadowMaps(Platform);
}

/**
 * Compiles the engine's virtual shadow map lookup in or out (LIL_ENGINE_VIRTUAL_SHADOW_MAP). Since UE 5.9
 * the lookup also reads the page table layout from a define the renderer sets for its own passes only.
 */
inline void SetlilToonEngineVirtualShadowMapDefines(EShaderPlatform Platform, FShaderCompilerEnvironment& OutEnvironment)
{
	const bool bEngineVirtual = UseslilToonEngineVirtualShadowMaps(Platform);
	OutEnvironment.SetDefine(TEXT("LIL_ENGINE_VIRTUAL_SHADOW_MAP"), bEngineVirtual ? 1u : 0u);
#if !UE_VERSION_OLDER_THAN(5, 9, 0)
	if (bEngineVirtual)
	{
		// The page table keeps a power-of-two run of entries for single-page shadow maps ahead of the full
		// ones: the fewest entries whose level-0 pages outnumber VSM_MAX_SINGLE_PAGE_SHADOW_MAPS.
		constexpr uint32 PagesPerEntry = VSM_LEVEL0_DIM_PAGES_XY * VSM_LEVEL0_DIM_PAGES_XY;
		constexpr uint32 EntriesFilled = VSM_MAX_SINGLE_PAGE_SHADOW_MAPS / PagesPerEntry;
		const uint32 Log2ReservedEntries = EntriesFilled == 0u ? 0u : FMath::FloorLog2(EntriesFilled) + 1u;
		OutEnvironment.SetDefine(TEXT("VSM_LOG2_FULL_SHADOW_MAP_OFFSET"), *FString::Printf(TEXT("%uu"), Log2ReservedEntries));
	}
#endif
}

/**
 * Carries the engine's virtual shadow map uniform buffer in a pass's parameters. The renderer does
 * not export that buffer's layout, so it cannot be a member type here. This struct shares the
 * engine's static slot; a member of this type holding the engine's buffer makes the graph set the
 * slot for the pass and keep what the buffer reads alive and readable. Shaders never name it.
 */
BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FlilToonVirtualShadowMapSlot, )
	SHADER_PARAMETER(uint32, Unused)
END_GLOBAL_SHADER_PARAMETER_STRUCT()

/**
 * The engine's virtual shadow map uniform buffer for this view, bound statically. The renderer
 * creates it every frame, with placeholder data when virtual shadow maps are off, and a shader
 * that compiles the lookup in needs it bound whatever the view's backend is. Empty when the view
 * is not one of a scene renderer's own.
 */
TRDGUniformBufferBinding<FlilToonVirtualShadowMapSlot> GetlilToonVirtualShadowMapBinding(const FViewInfo& View);

/** Whether local lights take the engine's shadow maps (setting, r.lilToon.ShadowMap.LocalSource). */
bool IslilToonEngineLocalShadowRequested();

/**
 * Whether lilToon surfaces in this view will read a virtual shadow map the engine renders this
 * frame: the shadow map backend, receiving scene shadows, with the engine as the directional source
 * and a clipmap for the engine's forward directional light, or the engine as the local source and a
 * local light with a virtual shadow map. Valid from the end of the base pass, when the light setup
 * and the virtual shadow map ids are in place. The late passes still choose lilToon's main light
 * themselves; when it is not the engine's forward directional light, this answers yes in vain.
 */
bool WilllilToonReadEngineVirtualShadowMaps(const FViewInfo& View);

/**
 * r.lilToon.ShadowMap.LocalRayTracing: how the shadow map backend shadows a local light MegaLights ray
 * traces, for which the engine renders no shadow map. 0: lilToon's own faces only. 1: the ray tracing
 * scene for the lights the face budget leaves out. 2: the ray tracing scene for all of them.
 */
int32 GetlilToonLocalRayTracingMode();

/**
 * Whether this view can trace the engine's ray tracing scene for such lights: the shadow map backend
 * with the engine as local source, on a view that has the scene. The view does so once one of its
 * additional lights is such a light (FlilToonViewLightParameters::bTraceLocalShadows).
 */
bool ShouldTracelilToonLocalShadows(const FViewInfo& View);

/** Whether MegaLights lights this local light in this view and shadows it by ray tracing. */
bool IslilToonLightRayTracedByMegaLights(const FViewInfo& View, const FLightSceneProxy& Light);

/** The shadow the engine rendered for a local light this frame, as the material shaders read it. */
struct FlilToonEngineLocalShadow
{
	enum class EKind : uint8 { None, VirtualShadowMap, Spot, Cube };
	EKind Kind = EKind::None;
	/** VirtualShadowMap: the light's first virtual shadow map (six in a row for a point or rect light). */
	int32 VirtualShadowMapId = INDEX_NONE;
	/** Spot (a region of a shadow depth atlas) or Cube (a point or rect light's cube map): the projected shadow. */
	const FProjectedShadowInfo* Shadow = nullptr;
};

FlilToonEngineLocalShadow FindlilToonEngineLocalShadow(const FViewInfo& View, const FLightSceneProxy* Light);
