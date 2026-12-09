#pragma once
class FRDGBuilder;
class FViewInfo;
struct FlilToonViewResources;
struct FlilToonViewRenderContext;

void AddlilToonReferenceShadowPass(FRDGBuilder& GraphBuilder, const FViewInfo& View,
	FlilToonViewResources& Resources, const FlilToonViewRenderContext& Context);
