#pragma once

#include "SceneViewExtension.h"
#include "lilToonTypes.h"

/**
 * True when the family's post-tonemap scene color holds linear values (Movie
 * Render Queue, HDR scene captures, a Float RGBA back buffer) instead of display-encoded SDR.
 * Uses the output device saved before the lilToon tonemapper switched the
 * family to HDR intermediate output. Render thread only.
 */
bool IslilToonPostTonemapOutputLinear(const FSceneViewFamily& Family);

/** Scene-wide SDR tone mapping, independent of the dedicated lilToon renderer. */
class FlilToonTonemapperViewExtension final : public FSceneViewExtensionBase
{
public:
	explicit FlilToonTonemapperViewExtension(const FAutoRegister& AutoRegister);
	// Higher priorities execute first. Run before the Reference Color extension
	// (MIN_int32) and after ordinary extensions that may already request HDR/OCIO.
	virtual int32 GetPriority() const override { return -1; }
	virtual void BeginRenderViewFamily(FSceneViewFamily& InViewFamily) override;
	virtual void PostCreateSceneRenderer(const FSceneViewFamily& InViewFamily, ISceneRenderer* Renderer) override;
	virtual void PreRenderViewFamily_RenderThread(FRDGBuilder& GraphBuilder, FSceneViewFamily& InViewFamily) override;
	virtual void SubscribeToPostProcessingPass(EPostProcessingPass PassId, const FSceneView& View,
		FPostProcessingPassDelegateArray& InOutPassCallbacks, bool bIsPassEnabled) override;

private:
	struct FPreparedFamily
	{
		ElilToonTonemapperMode Mode;
		ESceneCaptureSource OriginalSource;
	};
	// Used only between the paired game-thread renderer construction callbacks.
	TMap<const FSceneViewFamily*, FPreparedFamily> PreparedFamilies;
	FScreenPassTexture Tonemap_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View,
		const FPostProcessMaterialInputs& Inputs);
};
