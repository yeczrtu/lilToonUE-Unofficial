#include "lilToonRayTracing.h"

#include "CoreGlobals.h"
#include "UObject/UObjectBase.h"
#include "UObject/UObjectIterator.h"
#include "lilToonSkeletalMeshComponent.h"

namespace
{
constexpr uint8 CastSceneShadowsPolicyBit = 1u << 0;
constexpr uint8 IncludeCutoutCastersPolicyBit = 1u << 1;
TAtomic<uint8> GSceneShadowCasterPolicyBits(CastSceneShadowsPolicyBit);

void DirtylilToonSkeletalSceneProxies()
{
	if (!GIsRunning || !UObjectInitialized() || IsEngineExitRequested())
	{
		return;
	}

	for (TObjectIterator<UlilToonSkeletalMeshComponent> It; It; ++It)
	{
		if (!It->HasAnyFlags(RF_ClassDefaultObject) && It->IsRegistered())
		{
			It->MarkRenderStateDirty();
		}
	}
}
}

namespace lilToon::RayTracing
{
void SetSceneShadowCasterPolicy_GameThread(
	const bool bCastSceneShadows,
	const bool bIncludeCutoutCasters)
{
	check(IsInGameThread());
	const uint8 NewPolicyBits =
		(bCastSceneShadows ? CastSceneShadowsPolicyBit : 0u) |
		(bIncludeCutoutCasters ? IncludeCutoutCastersPolicyBit : 0u);
	const uint8 PreviousPolicyBits = GSceneShadowCasterPolicyBits.Exchange(NewPolicyBits);
	if (PreviousPolicyBits != NewPolicyBits)
	{
		DirtylilToonSkeletalSceneProxies();
	}
}

FSceneShadowCasterPolicy GetSceneShadowCasterPolicy_AnyThread()
{
	const uint8 PolicyBits = GSceneShadowCasterPolicyBits.Load();
	FSceneShadowCasterPolicy Result;
	Result.bCastSceneShadows = (PolicyBits & CastSceneShadowsPolicyBit) != 0u;
	Result.bIncludeCutoutCasters = (PolicyBits & IncludeCutoutCastersPolicyBit) != 0u;
	return Result;
}
}
