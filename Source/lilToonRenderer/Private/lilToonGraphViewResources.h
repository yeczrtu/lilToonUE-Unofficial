#pragma once

#include "lilToonRenderResources.h"
#include "RenderGraphBuilder.h"
#include "ScreenPass.h"

class FSceneView;
class FViewInfo;

/** A view whose scene depth holds early lilToon depth in Restore mode. */
struct FlilToonEarlySceneDepthView
{
	/** Scene-resolution R32F: the original UE depth where early depth was written, -1 elsewhere. */
	FRDGTextureRef Backup = nullptr;
	/** The scene-pixel rect the backup and install passes covered. */
	FIntRect Rect = FIntRect(0, 0, 0, 0);
};

/** These pointers belong to one graph, including multiple captures in one frame. */
struct FlilToonGraphViewResources
{
	TArray<FSceneView*> Views;
	/** Pending restores, removed once the original depth is back. */
	TMap<const FSceneView*, FlilToonEarlySceneDepthView> EarlySceneDepthViews;
	/** One backup per scene depth target; split-screen views write disjoint rects of it. */
	TMap<FRDGTextureRef, FRDGTextureRef> EarlySceneDepthBackups;
	/** Views that hold early depth this frame, in either mode: the later hook leaves them alone. */
	TSet<const FSceneView*> EarlySceneDepthInstalledViews;
	// Independent of composite resources, which Scene Integrated consumes before post processing.
	TMap<const FSceneView*, FScreenPassTexture> UserSceneTextureSources;
	TMap<const FSceneView*, FRDGTextureRef> ShadowAttenuationOutputs;
	TSet<const FSceneView*> PreTranslucencyCompositeViews;
	TMap<const FSceneView*, FlilToonViewResources> CompositeResources;
};
RDG_REGISTER_BLACKBOARD_STRUCT(FlilToonGraphViewResources);

struct FlilToonResolutionInfo
{
	FIntPoint TextureExtent = FIntPoint(1, 1);
	FIntRect ViewRect = FIntRect(0, 0, 1, 1);
};

namespace lilToon::Renderer::Internal
{
bool ShouldRender_lilToonView(const FSceneView& View);
FlilToonResolutionInfo Get_lilToonResolutionInfo(const FViewInfo& View);
}
