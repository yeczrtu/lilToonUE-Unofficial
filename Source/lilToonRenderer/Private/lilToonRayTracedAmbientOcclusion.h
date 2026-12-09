#pragma once

#include "CoreMinimal.h"
#include "RenderGraphResources.h"
#include "SceneView.h"

class FRDGBuilder;
class FViewInfo;

/**
 * What the Ray Traced method of the ambient occlusion reads (lilToonRayTracedAmbientOcclusion.usf): the prepared depth
 * of lilToonAmbientOcclusion.cpp and how its texels map to view space, in the units of that file.
 */
struct FlilToonRayTracedAmbientOcclusionInputs
{
	/** View depth of the lilToon view at its own size: positive for receivers. */
	FRDGTextureRef Depth = nullptr;
	FIntPoint ViewSize = FIntPoint::ZeroValue;
	FVector4f TexelToViewRay = FVector4f::Zero();
	FVector2f SceneRayOffset = FVector2f::ZeroVector;
	bool bPerspective = true;

	/**
	 * The view of the lilToon passes that drew the depth: the rays start in its translated world, and the hit shaders
	 * read it.
	 */
	TUniformBufferRef<FViewUniformShaderParameters> ViewUniformBuffer;

	/** Texels of the lilToon view, from its first one, whose visibility is written. */
	FIntRect Rect = FIntRect(0, 0, 0, 0);
	/** Length of the rays in centimeters. */
	float Radius = 25.0f;
	/** Rays per receiver. */
	int32 RayCount = 2;
};

/** Registers the ray-generation shader with UE's material ray tracing pipeline preparation. */
void RegisterlilToonRayTracedAmbientOcclusionDelegates();

/** Removes the delegate registered by RegisterlilToonRayTracedAmbientOcclusionDelegates. */
void UnregisterlilToonRayTracedAmbientOcclusionDelegates();

/**
 * Whether UE's material hit shaders with any-hit are compiled and enabled, so a masked surface occludes by its
 * opacity mask. Safe before the ray tracing scene exists and from the game or the render thread, so a request that
 * cannot be served creates no ray tracing scene.
 */
bool ArelilToonRayTracedAmbientOcclusionMaterialsEnabled();

/**
 * True once the view has a ray tracing scene and a material ray tracing pipeline that holds this method's
 * ray-generation shader. The view's family must have requested the method before its ray tracing scene was set up.
 */
bool IslilToonRayTracedAmbientOcclusionSupported(const FViewInfo& View);

/**
 * Visibility of the receivers of Inputs.Rect: the share of the rays over the hemisphere around the normal that reach
 * the radius. 1 for the other texels of the rect. Returns null without adding a pass when the view cannot trace.
 */
FRDGTextureRef AddlilToonRayTracedAmbientOcclusionPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonRayTracedAmbientOcclusionInputs& Inputs);
