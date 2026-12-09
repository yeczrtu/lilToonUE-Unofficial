#pragma once

#include "CoreMinimal.h"
#include "RenderGraphFwd.h"
#include "lilToonTypes.h"

class FSceneView;
class FViewInfo;
struct FlilToonResolvedViewMesh;
struct FlilToonViewRenderContext;
struct FlilToonViewResources;

/** Ambient occlusion of the lilToon Post Process Volume for one view, as resolved before its lilToon passes are added. */
struct FlilToonAmbientOcclusionSetup
{
	/**
	 * The forward pass group the occlusion is applied before: the first one above Unity render queue 2500, or the
	 * number of groups when every group is at or below it. INDEX_NONE without ambient occlusion.
	 */
	int32 GroupIndex = INDEX_NONE;
	float Intensity = 0.0f;
	/** Centimeters. */
	float Radius = 15.0f;
	float Thickness = 5.0f;
	FLinearColor Color = FLinearColor::Black;
	/** Share of the multi-bounce fill-in, and the step that the occlusion is remapped to while Softness is below 1. */
	float Bounce = 0.5f;
	float Threshold = 0.25f;
	float Softness = 1.0f;
	/** The occlusion itself runs (Intensity above zero). Without it only the cavity is applied. */
	bool bOcclusion = false;
	/** Strength of the dark line in concave bends and of the bright line on convex ones; both zero without cavity. */
	float CavityValley = 0.0f;
	float CavityRidge = 0.0f;
	ElilToonAmbientOcclusionQuality Quality = ElilToonAmbientOcclusionQuality::Medium;
	/** What finds the occluders in this view: the project's method, or Visibility Bitmask when the view cannot trace. */
	ElilToonAmbientOcclusionMethod Method = ElilToonAmbientOcclusionMethod::VisibilityBitmask;
	/** The project's method is Ray Traced and this view cannot trace. */
	bool bRayTracedFallback = false;
	/** lilDepth starts as a copy of the scene depth. */
	bool bSceneDepthSeed = false;
	/** That copy already holds lilToon depth (early scene depth without restore), so depth cannot tell lilToon from the scene. */
	bool bSeedHoldslilToonDepth = false;
	/** Texels of the scene depth copy occlude. */
	bool bSceneOccluders = false;
	/** r.lilToon.AO.Debug: the lilToon color is replaced by the visibility. */
	bool bShowVisibility = false;
	/** A material drawn before the occlusion receives it at a strength other than 1, so the receive mask is drawn. */
	bool bReceiveMask = false;
	/**
	 * The texels of the lilToon view, counted from its first one, that can hold a receiver or lie within the reach of
	 * one: the passes work there only. The whole view when the meshes give no bounded rectangle.
	 */
	FIntRect WorkRect;

	bool IsEnabled() const
	{
		return GroupIndex != INDEX_NONE;
	}
};

/** r.lilToon.PostProcess.AmbientOcclusion, from any thread. */
bool IslilToonAmbientOcclusionAllowed();

/** Whether the lilToon Post Process Volumes blended into the view turn the occlusion on. */
bool HaslilToonAmbientOcclusion(const FSceneView& View);

/**
 * Whether the lilToon Post Process Volumes blended into the view turn the cavity on, so the receiver prepass has to
 * draw the normals of the meshes that get it.
 */
bool UseslilToonAmbientOcclusionCavity(const FSceneView& View);

/** Whether lilToon of this Unity render queue is drawn before the occlusion and receives it. */
bool IslilToonAmbientOcclusionReceiverQueue(int32 RenderQueue);

/**
 * Whether and how the view gets ambient occlusion and cavity: a lilToon Post Process Volume sets an intensity or a
 * cavity strength above zero (r.lilToon.PostProcess.AmbientOcclusion is not 0), no debug view and no Unity reference
 * target is active, and lilToon of Unity render queue 2500 or below is drawn. Needs the view's lilToon color and depth
 * targets, and for the cavity the targets of the receiver prepass.
 */
FlilToonAmbientOcclusionSetup ResolvelilToonAmbientOcclusion(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& Resources,
	const FlilToonViewRenderContext& Context);

/**
 * Whether the mesh goes into the receive mask: it is drawn before the occlusion and its material receives the
 * occlusion at a strength below 1 (RenderState.AmbientOcclusionReceive).
 */
bool UseslilToonAmbientOcclusionReceiveMask(const FlilToonResolvedViewMesh& Mesh);

/**
 * Multiplies the lilToon color drawn so far by the ambient occlusion of the lilToon depth drawn so far. lilToon pixels
 * that wrote depth (or lie over lilToon that did) receive it; the scene depth copied into lilDepth only occludes.
 * Call between the forward pass groups, where Setup.GroupIndex says.
 * ReceiveMask: the receive strength of each sample of the lilToon targets, or null when every material receives fully.
 */
void AddlilToonAmbientOcclusionPasses(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& Resources,
	const FlilToonAmbientOcclusionSetup& Setup,
	FRDGTextureRef ReceiveMask);
