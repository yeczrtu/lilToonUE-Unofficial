#pragma once

#include "CoreMinimal.h"
#include "RenderGraphFwd.h"
#include "lilToonTypes.h"

class FRDGBuilder;
class FSceneView;
class FViewInfo;
struct FlilToonViewRenderContext;
struct FlilToonReferenceEnvironmentSettings;

const FlilToonReferenceEnvironmentSettings& GetlilToonReferenceEnvironment(
	const FlilToonViewRenderContext& Context);
struct FlilToonViewResources;

struct FlilToonSceneShadowBackendDecision
{
	ElilToonSceneShadowMode ActiveBackend = ElilToonSceneShadowMode::Disabled;
	bool bHasEligibleRayTracedMainLight = false;
	bool bUsedExplicitFallback = false;
	/** ShadowMap: the main directional light samples the engine's cascades, not lilToon's own. */
	bool bEngineDirectionalCascades = false;
	/** ShadowMap: the main directional light looks up the engine's virtual shadow map where the material shades. */
	bool bEngineDirectionalVirtual = false;
};

/** Resolves meshes once, then prepares lights/pass policy at the normal late render stage. */
const FlilToonViewRenderContext* CreatelilToonViewRenderContext(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View);

const FlilToonSceneShadowBackendDecision& GetlilToonSceneShadowBackendDecision(
	const FlilToonViewRenderContext& Context);

bool NeedslilToonGemCoverageResource(const FlilToonViewRenderContext& Context);
bool NeedslilToonSceneShadowDepthResource(const FlilToonViewRenderContext& Context);
bool NeedslilToonFakeShadowReceiverDepthResource(const FlilToonViewRenderContext& Context);
/** The depth, normal and mask targets of the receiver prepass: for RayTracedSoft scene shadows, or for the cavity of the ambient occlusion. */
bool NeedslilToonReceiverPrepassResources(const FlilToonViewRenderContext& Context);

void AddlilToonRenderPasses(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	FlilToonViewResources& ViewResources,
	const FlilToonViewRenderContext& Context);
