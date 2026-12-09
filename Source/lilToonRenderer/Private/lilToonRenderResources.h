#pragma once

#include "CoreMinimal.h"
#include "lilToonAmbientOcclusion.h"
#include "lilToonShadowMap.h"
#include "RenderGraphUtils.h"
#include "RenderGraphResources.h"
#include "SceneRenderTargetParameters.h"

struct FlilToonViewResources
{
	bool bTemporalIntegration = false;
	/** Single-sample in every mode, including MSAA color rendering. */
	FRDGTextureRef TemporalVelocity = nullptr;
	/** Compatibility mode and MSAA only: pixel-center depth for UE writeback. */
	FRDGTextureRef TemporalSurfaceDepth = nullptr;
	/** Compatibility mode only; the default path reads existing final depth. */
	FRDGTextureRef TemporalRasterDepth = nullptr;
	const FlilToonShadowMapResources* ShadowMap = nullptr;
	FRDGTextureRef ReferenceShadowAtlas = nullptr;
	FVector4f ReferenceShadowControls = FVector4f(0,0,0,0);
	FMatrix44f ReferenceShadowMatrix = FMatrix44f::Identity;
	FRDGTextureRef SceneColor = nullptr;
	/** Pre-exposed scene HDR sampled by Gem before post processing. */
	FRDGTextureRef GemSceneColor = nullptr;
	/** Populated exactly once while constructing this view's RDG graph. */
	mutable FRDGTextureRef NamedGrabPass = nullptr;
	/** BRP RefractionBlur horizontal-pass snapshot, recaptured by every blur draw of this view. */
	mutable FRDGTextureRef AnonymousGrabPass = nullptr;
	bool bReferenceTarget = false;
	bool bReferenceGamma = false;
	FRDGTextureRef SceneDepth = nullptr;
	FRDGTextureRef SceneDepthTarget = nullptr;
	FIntRect SceneViewRect = FIntRect(0, 0, 0, 0);
	FIntPoint lilTextureExtent = FIntPoint(0, 0);
	FIntRect lilViewRect = FIntRect(0, 0, 0, 0);
	/** Ambient occlusion that the forward passes apply to lilColor between two of their groups. */
	FlilToonAmbientOcclusionSetup AmbientOcclusion;
	FRDGTextureMSAA lilColorMSAA;
	FRDGTextureMSAA lilDepthMSAA;
	/** Complete receiver depth retained while queue-ordered Base rebuilds lilDepth locally. */
	FRDGTextureMSAA lilFakeShadowReceiverDepthMSAA;
	/** Temporary depth-plane backup used while early FakeShadow evaluates full receivers on main DS. */
	FRDGTextureMSAA lilQueueLocalDepthScratchMSAA;
	FRDGTextureMSAA lilSceneShadowDepthMSAA;
	/** Single-sample receiver depth used by the full-pipeline soft-shadow RayGen pass. */
	FRDGTextureMSAA lilShadowReceiverDepthMSAA;
	FRDGTextureMSAA lilNormalMSAA;
	FRDGTextureMSAA lilLightingDebugMSAA;
	FRDGTextureMSAA lilFeatureDebug0MSAA;
	FRDGTextureMSAA lilFeatureDebug1MSAA;
	FRDGTextureMSAA lilFeatureDebug2MSAA;
	FRDGTextureMSAA lilBaseColorDebugMSAA;
	FRDGTextureMSAA lilStencilMaskMSAA;
	FRDGTextureRef lilColor = nullptr;
	FRDGTextureRef lilDepth = nullptr;
	FRDGTextureRef lilFakeShadowReceiverDepth = nullptr;
	FRDGTextureRef lilSceneShadowDepth = nullptr;
	/** Signed octahedral world normal (RG16F) and packed coverage/channel mask (R8_UINT). */
	FRDGTextureRef lilShadowReceiverDepth = nullptr;
	FRDGTextureRef lilShadowReceiverNormal = nullptr;
	FRDGTextureRef lilShadowReceiverMask = nullptr;
	/** RG16F: R = visibility, G = closest hit distance in centimeters (-1 for miss). */
	FRDGTextureRef lilSceneShadowRaw = nullptr;
	FRDGTextureRef lilSceneShadowFiltered = nullptr;
	FIntRect lilSceneShadowOutputRect = FIntRect(0, 0, 0, 0);
	FRDGTextureRef lilNormal = nullptr;
	FRDGTextureRef lilLightingDebug = nullptr;
	FRDGTextureRef lilFeatureDebug0 = nullptr;
	FRDGTextureRef lilFeatureDebug1 = nullptr;
	FRDGTextureRef lilFeatureDebug2 = nullptr;
	FRDGTextureRef lilBaseColorDebug = nullptr;
	FRDGTextureRef lilStencilMask = nullptr;
};
