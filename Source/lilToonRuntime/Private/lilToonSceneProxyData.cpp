#include "lilToonSceneProxyData.h"

#include "PrimitiveSceneProxy.h"
#include "lilToonSkeletalMeshSceneProxy.h"
#include "lilToonStaticMeshSceneProxy.h"

const IlilToonSceneProxy* lilToon::SceneProxy::TryGet(const FPrimitiveSceneProxy* PrimitiveSceneProxy)
{
	if (!PrimitiveSceneProxy)
	{
		return nullptr;
	}
	const SIZE_T TypeHash = PrimitiveSceneProxy->GetTypeHash();
	if (TypeHash == FlilToonSkeletalMeshSceneProxy::GetlilToonTypeHash())
	{
		return static_cast<const FlilToonSkeletalMeshSceneProxy*>(PrimitiveSceneProxy);
	}
	if (TypeHash == FlilToonStaticMeshSceneProxy::GetlilToonTypeHash())
	{
		return static_cast<const FlilToonStaticMeshSceneProxy*>(PrimitiveSceneProxy);
	}
	return nullptr;
}
