#pragma once

#include "SceneViewExtension.h"
#include "lilToonRenderResources.h"
#include "lilToonTypes.h"

#if RHI_RAYTRACING
/**
 * Restores the temporary UE 5.8 GI-plugin activation marker before ordinary
 * game-thread and render-thread extension callbacks inspect the view settings.
 */
class FlilToonRayTracingActivationRestoreViewExtension final : public FSceneViewExtensionBase
{
public:
	explicit FlilToonRayTracingActivationRestoreViewExtension(const FAutoRegister& AutoRegister);

	virtual bool IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const override;
	virtual int32 GetPriority() const override;
	virtual void PostCreateSceneRenderer(const FSceneViewFamily& InViewFamily, ISceneRenderer* Renderer) override;
	virtual void PreRenderViewFamily_RenderThread(FRDGBuilder& GraphBuilder, FSceneViewFamily& InViewFamily) override;
};
#endif

class FlilToonSceneViewExtension final : public FSceneViewExtensionBase
{
public:
	explicit FlilToonSceneViewExtension(const FAutoRegister& AutoRegister);

	virtual bool IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const override;
	virtual int32 GetPriority() const override;
	virtual ESceneViewExtensionFlags GetFlags() const override;
	virtual void BeginRenderViewFamily(FSceneViewFamily& InViewFamily) override;
	virtual void PreRenderView_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& InView) override;
	virtual void PostTLASBuild_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& InView) override;
	virtual void PreRenderBasePass_RenderThread(FRDGBuilder& GraphBuilder, bool bDepthBufferIsPopulated) override;
	virtual void PostRenderBasePassDeferred_RenderThread(
		FRDGBuilder& GraphBuilder,
		FSceneView& InView,
		const FRenderTargetBindingSlots& RenderTargets,
		TRDGUniformBufferRef<FSceneTextureUniformParameters> SceneTextures) override;
	virtual void PrePostProcessPass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessingInputs& Inputs) override;
	virtual void SubscribeToPostProcessingPass(EPostProcessingPass PassId, const FSceneView& View, FPostProcessingPassDelegateArray& InOutPassCallbacks, bool bIsPassEnabled) override;

	void PostOpaqueRender_RenderThread(class FPostOpaqueRenderParameters& Parameters);
	void RegisterlilToonPasses(FRDGBuilder& GraphBuilder, const FSceneView& View,
		FRDGTextureRef SceneColor, FRDGTextureRef SceneDepth, FRDGTextureRef SceneDepthTarget, FRDGTextureRef SceneVelocity = nullptr);

private:
	FScreenPassTexture ExportUserSceneTexture_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessMaterialInputs& Inputs);
	FScreenPassTexture PostProcessPass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessMaterialInputs& Inputs);
	EPostProcessingPass GetPostProcessingPassForLocation(ElilToonCompositeLocation CompositeLocation) const;
	// Bounded LRU-style history for the view-scoped fallback warning. Scene
	// captures can create unbounded distinct view keys over the renderer module's
	// lifetime, so a permanent TSet would leak one entry per transient view.
	TMap<uint32, uint32> WarnedRayTracingFallbackViewFrames;
	TMap<uint32, uint32> WarnedRayTracedAmbientOcclusionFallbackViewFrames;
	TAtomic<bool> bRequestRayTracingSceneShadow = false;
	/** The last family set up on the game thread has a view with ray traced ambient occlusion. */
	TAtomic<bool> bRequestRayTracedAmbientOcclusion = false;
};
