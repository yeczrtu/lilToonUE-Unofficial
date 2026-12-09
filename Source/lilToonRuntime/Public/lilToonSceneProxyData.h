#pragma once

#include "CoreMinimal.h"
#include "LightComponentId.h"
#include "lilToonUnityReferenceInputs.h"
#include "lilToonCompiledMaterial.h"

class FMaterialRenderProxy;
class FPrimitiveSceneProxy;
struct FMeshBatch;

struct LILTOONRUNTIME_API FlilToonSceneProxyMaterialData
{
	int32 MaterialIndex = INDEX_NONE;
	const FMaterialRenderProxy* MaterialRenderProxy = nullptr;
	TSharedPtr<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe> CompiledMaterial;

	const FlilToonCompiledMaterialDescriptor* GetDescriptor() const
	{
		return CompiledMaterial ? &CompiledMaterial->GetDescriptor() : nullptr;
	}
};

class LILTOONRUNTIME_API IlilToonSceneProxy
{
public:
	virtual ~IlilToonSceneProxy() = default;

	virtual bool IslilToonPassEnabled() const = 0;
	virtual bool CastslilToonSceneShadow() const = 0;
	virtual bool ReceiveslilToonSceneShadow() const = 0;
	virtual const FlilToonUnityReflectionSnapshot& GetUnityReflectionInput() const = 0;
	virtual const FlilToonUnityLightingInput& GetUnityLightingInput() const = 0;
	virtual TConstArrayView<FLightComponentId> GetGemVertexLightIds() const { return {}; }
	/** Signed UE local axis (1-based) of Unity object X, Y and Z (lilToon::UnityMesh::GetUnityObjectAxes). */
	virtual FVector4f GetUnityObjectAxes() const { return FVector4f(-1.0f, 3.0f, 2.0f, 0.0f); }
	virtual const FlilToonSceneProxyMaterialData* FindlilToonMaterial(const FMeshBatch& MeshBatch) const = 0;
};

namespace lilToon::SceneProxy
{
	/** Runtime-owned type query; renderer consumers never include concrete UE scene-proxy headers. */
	LILTOONRUNTIME_API const IlilToonSceneProxy* TryGet(const FPrimitiveSceneProxy* PrimitiveSceneProxy);
}
