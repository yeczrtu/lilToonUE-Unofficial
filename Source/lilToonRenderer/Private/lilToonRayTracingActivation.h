#pragma once

#include "SceneView.h"
#include "lilToonTypes.h"

#if RHI_RAYTRACING
/**
 * Per-family state for UE 5.8's temporary GI-plugin ray-tracing activation
 * bridge. The same object is shared by the game-thread family and the
 * renderer-owned copy, so it also records whether the lilToon RGS was actually
 * submitted to this family's material RTPSO.
 */
class FlilToonRayTracingActivationViewFamilyData final : public ISceneViewFamilyExtentionData
{
public:
	inline static const TCHAR* const GSubclassIdentifier =
		TEXT("FlilToonRayTracingActivationViewFamilyData");

	virtual const TCHAR* GetSubclassIdentifier() const override
	{
		return GSubclassIdentifier;
	}

	TArray<EDynamicGlobalIlluminationMethod::Type> OriginalDynamicGIMethods;
	ElilToonSceneShadowMode RequestedBackend = ElilToonSceneShadowMode::Disabled;
	bool bActivationBridgeApplied = false;
	bool bGameThreadOriginalMethodsRestored = false;
	bool bRenderThreadOriginalMethodsRestored = false;
	bool bRayTracedShadowRGSPrepared = false;
	/**
	 * A view of the family has ambient occlusion and the method is Ray Traced, so the family asked for the ray tracing
	 * scene and the material pipeline for it. RequestedBackend stays the scene shadow backend.
	 */
	bool bRequestedRayTracedAmbientOcclusion = false;
	bool bRayTracedAmbientOcclusionRGSPrepared = false;
};
#endif
