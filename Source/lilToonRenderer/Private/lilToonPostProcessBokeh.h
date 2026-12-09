#pragma once

#include "CoreMinimal.h"
#include "RenderGraphFwd.h"

class FViewInfo;
struct FlilToonViewResources;

/**
 * Bokeh of the lilToon Post Process Volume, for the Reference Color composite: the lilToon color blurred by the camera's
 * depth of field at the lilToon depth and by the uniform blur. Returns a texture of lilColor's size with the result in
 * lilViewRect (transparent outside it), or nullptr when no blur applies, so the caller keeps lilColor.
 */
FRDGTextureRef AddlilToonBokehPasses(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonViewResources& Resources,
	FRDGTextureRef lilColor,
	const FIntRect& lilViewRect);
