#pragma once

#include "CoreMinimal.h"
#include "PrimitiveSceneProxy.h"

namespace lilToon::RayTracing
{
struct FSceneShadowCasterPolicy
{
	bool bCastSceneShadows = true;
	bool bIncludeCutoutCasters = false;
};

/**
 * Publishes the game-thread scene-shadow caster policy to renderer callbacks.
 * Existing skeletal proxies are recreated when the policy changes so cached
 * ray tracing mesh commands cannot retain the old policy.
 */
void SetSceneShadowCasterPolicy_GameThread(bool bCastSceneShadows, bool bIncludeCutoutCasters);

/** Thread-safe snapshot used by scene proxies and ray tracing gather tasks. */
FSceneShadowCasterPolicy GetSceneShadowCasterPolicy_AnyThread();
}

