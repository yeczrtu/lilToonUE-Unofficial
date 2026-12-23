#pragma once

#include "CoreMinimal.h"
#include "SceneViewExtension.h"

class FPostOpaqueRenderParameters;

namespace lilToon::Core
{
/** Draws the view's lilToon materials over its scene color, after the engine's opaque lighting. */
void RenderPostOpaque(FPostOpaqueRenderParameters& Parameters);

/** Reaches the point after the base pass, before the engine requests virtual shadow map pages. */
class FViewExtension final : public FSceneViewExtensionBase
{
public:
	FViewExtension(const FAutoRegister& AutoRegister);
	virtual void SetupViewFamily(FSceneViewFamily&) override {}
	virtual void SetupView(FSceneViewFamily&, FSceneView&) override {}
	virtual void BeginRenderViewFamily(FSceneViewFamily&) override {}
	virtual void PostRenderBasePassDeferred_RenderThread(
		FRDGBuilder& GraphBuilder, FSceneView& InView, const FRenderTargetBindingSlots& RenderTargets,
		TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures) override;
};
}
