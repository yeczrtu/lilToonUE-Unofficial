#pragma once

#include "CoreMinimal.h"
#include "RenderGraphResources.h"
#include "SceneView.h"

class FRDGBuilder;
class FViewInfo;

/**
 * Inputs consumed by the high-quality directional-light shadow visibility pass.
 *
 * The receiver textures are single-sample and share ReceiverViewRect:
 *  - ReceiverDepth contains device Z.
 *  - ReceiverNormal is PF_G16R16F and contains a signed octahedral world
 *    normal in RG [-1, 1].
 *  - ReceiverCoverageAndLightingChannels is PF_R8_UINT. Bit 7 marks a covered
 *    receiver and bits 0..2 contain the receiver's UE lighting-channel mask.
 *
 * LightDirection points from the receiver towards the directional light.
 * DirectionalSourceRadius is sin(0.5 * SourceAngleRadians), multiplied by the
 * light's Shadow Source Angle Factor (the same convention as UE RT shadows).
 */
struct FlilToonRayTracedShadowInputs
{
	FRDGTextureRef ReceiverDepth = nullptr;
	FRDGTextureRef ReceiverNormal = nullptr;
	FRDGTextureRef ReceiverCoverageAndLightingChannels = nullptr;
	FIntRect ReceiverViewRect = FIntRect(0, 0, 0, 0);

	// ReceiverDepth was rasterized with the dedicated lilToon pass view. Ray
	// reconstruction and filtering must use that exact unjittered view uniform
	// buffer and rect rather than the main scene's temporally jittered view.
	TUniformBufferRef<FViewUniformShaderParameters> ViewUniformBuffer;
	FIntRect ViewRect = FIntRect(0, 0, 0, 0);

	FVector3f LightDirection = FVector3f::ZeroVector;
	float DirectionalSourceRadius = 0.0f;
	uint32 LightLightingChannelMask = 0x1u;

	uint32 SamplesPerPixel = 4u;
	float NormalBias = 0.1f;
	float SlopeBias = 0.5f;
	float TraceDistance = 1.0e7f;
	uint32 RayTracingInstanceMask = 0x04u; // RAY_TRACING_MASK_OPAQUE_SHADOW

	uint32 FilterPassCount = 2u;
	float ResolutionScale = 1.0f;
};

/**
 * Both textures are PF_G16R16F: R is visibility (0 shadowed, 1 visible) and G
 * is closest-hit distance in centimetres. Negative G values are diagnostic
 * sentinels: -1 = covered receiver/all rays miss, -2 = no coverage,
 * -3 = lighting-channel mismatch, and -4 = invalid receiver depth. The
 * filtered output preserves the raw per-pixel sentinel or hit distance in G
 * while edge-aware filtering R.
 */
struct FlilToonRayTracedShadowOutputs
{
	FRDGTextureRef RawVisibilityAndHitDistance = nullptr;
	FRDGTextureRef FilteredVisibilityAndHitDistance = nullptr;
	FIntPoint Extent = FIntPoint::ZeroValue;
	FIntRect ViewRect = FIntRect(0, 0, 0, 0);

	bool IsValid() const
	{
		return RawVisibilityAndHitDistance != nullptr &&
			FilteredVisibilityAndHitDistance != nullptr &&
			Extent.X > 0 && Extent.Y > 0;
	}
};

#if RHI_RAYTRACING
/**
 * The uniform buffers that platforms with a ray tracing shader binding layout read through static slots, for a
 * lilToon ray-generation pass of the material pipeline. Unset on other platforms.
 */
TOptional<FUniformBufferStaticBindings> GetlilToonRayTracingStaticBindings(
	const FViewInfo& View,
	FRHIUniformBuffer* ViewUniformBuffer,
	FRHIUniformBuffer* SceneUniformBuffer,
	FRHIUniformBuffer* NaniteRayTracingUniformBuffer);
#endif

/** Registers the ray-generation shader with UE's material RTPSO preparation. */
void RegisterlilToonRayTracedShadowDelegates();

/** Removes the delegate registered by RegisterlilToonRayTracedShadowDelegates. */
void UnregisterlilToonRayTracedShadowDelegates();

/**
 * Returns true once a full-pipeline material RT scene and SBT are available for
 * the view. The integration must request a ray-tracing pass before TLAS setup.
 */
bool IslilToonRayTracedShadowSupported(const FViewInfo& View);

/**
 * Returns whether UE's material any-hit shadow path is compiled and enabled.
 * This is safe to query before TLAS construction and from either game or
 * render thread, allowing an unsupported RayTracedSoft request to avoid
 * creating ray-tracing scene resources solely for this plugin.
 */
bool ArelilToonRayTracedShadowMaterialsEnabled();

/**
 * Adds one material ray-generation pass followed by FilterPassCount spatial
 * a-trous passes. Returns an invalid output without adding passes if the view or
 * receiver contract is unavailable.
 */
FlilToonRayTracedShadowOutputs AddlilToonRayTracedShadowPasses(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FlilToonRayTracedShadowInputs& Inputs);
