#pragma once

#include "CoreMinimal.h"
#include "StaticMeshSceneProxy.h"
#include "lilToonSceneProxyData.h"
#include "lilToonMaterialStreaming.h"

class UlilToonStaticMeshComponent;
class UMaterialInterface;
class UStaticMesh;

/** Classic proxy used for geometry passes unavailable through Nanite. */
class FlilToonStaticMeshSceneProxy final : public FStaticMeshSceneProxy, public IlilToonSceneProxy
{
public:
	explicit FlilToonStaticMeshSceneProxy(const UlilToonStaticMeshComponent* Component);

	static SIZE_T GetlilToonTypeHash();
	virtual SIZE_T GetTypeHash() const override;
	virtual bool GetMeshElement(
		int32 LODIndex,
		int32 BatchIndex,
		int32 SectionIndex,
		uint8 InDepthPriorityGroup,
		bool bUseSelectionOutline,
		bool bAllowPreCulledIndices,
		FMeshBatch& OutMeshBatch) const override;
	virtual bool GetRayTracingMeshElement(
		int32 LODIndex,
		int32 BatchIndex,
		int32 SectionIndex,
		uint8 InDepthPriorityGroup,
		FMeshBatch& OutMeshBatch) const override;
	virtual void DrawStaticElements(FStaticPrimitiveDrawInterface* PDI) override;
	virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override;
	virtual void GetStreamableRenderAssetInfo(
		const FBoxSphereBounds& InPrimitiveBounds,
		TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamableRenderAssets) const override;
	virtual void GetDynamicMeshElements(
		const TArray<const FSceneView*>& Views,
		const FSceneViewFamily& ViewFamily,
		uint32 VisibilityMap,
		FMeshElementCollector& Collector) const override;

	virtual const FlilToonUnityReflectionSnapshot& GetUnityReflectionInput() const override { return UnityReflectionInput; }
	virtual const FlilToonUnityLightingInput& GetUnityLightingInput() const override { return UnityLightingInput; }
	virtual FVector4f GetUnityObjectAxes() const override { return UnityObjectAxes; }

	virtual bool IslilToonPassEnabled() const override
	{
		return bDedicatedPassEnabled;
	}

	virtual bool CastslilToonSceneShadow() const override
	{
		return bCastlilToonSceneShadow;
	}

	virtual bool ReceiveslilToonSceneShadow() const override
	{
		return true;
	}

	virtual const FlilToonSceneProxyMaterialData* FindlilToonMaterial(
		const FMeshBatch& MeshBatch) const override;

private:
	struct FAdditionalMaterialPassSection
	{
		int32 LODIndex = INDEX_NONE;
		int32 SectionIndex = INDEX_NONE;
		int32 ExpectedMaterialSlotIndex = INDEX_NONE;
	};

	struct FAdditionalMaterialPass
	{
		int32 BindingIndex = INDEX_NONE;
		int32 MaterialIndex = INDEX_NONE;
		int32 MeshBatchUserIndex = INDEX_NONE;
		UMaterialInterface* Material = nullptr;
		lilToon::MaterialStreaming::Internal::FDefinitionTextures DedicatedTextures;
		const FMaterialRenderProxy* MaterialRenderProxy = nullptr;
		bool bCastRasterShadow = true;
		TArray<FAdditionalMaterialPassSection> Sections;
		FlilToonSceneProxyMaterialData lilToonMaterial;
	};

	bool BuildAdditionalMaterialPassMeshBatch(
		int32 LODIndex,
		int32 SectionIndex,
		const FAdditionalMaterialPass& AdditionalPass,
		FMeshBatch& OutMeshBatch) const;

#if WITH_EDITOR
	/**
	 * Turns a lilToon slot's batch into one that only the engine's hit proxy or selection
	 * outline pass draws, with the given stand-in material. False when the slot gets none.
	 */
	bool MakeEditorStandInMeshBatch(
		const FlilToonSceneProxyMaterialData& MaterialData,
		const FMaterialRenderProxy* StandInMaterialRenderProxy,
		FMeshBatch& InOutMeshBatch) const;
	void AddSelectionOutlineMeshBatches(
		int32 ViewIndex,
		const FLODMask& LODMask,
		FMeshElementCollector& Collector) const;

	const FMaterialRenderProxy* HitProxyMaterialRenderProxy = nullptr;
	const FMaterialRenderProxy* SelectionOutlineMaterialRenderProxy = nullptr;
#endif

	TArray<FAdditionalMaterialPass> AdditionalMaterialPasses;
	TArray<FlilToonSceneProxyMaterialData> lilToonMaterials;
	TArray<lilToon::MaterialStreaming::Internal::FDefinitionTextures> DedicatedTextures;
	const UStaticMesh* StaticMeshAsset = nullptr;
	FlilToonUnityReflectionSnapshot UnityReflectionInput;
	FlilToonUnityLightingInput UnityLightingInput;
	FVector4f UnityObjectAxes = FVector4f(-1.0f, 3.0f, 2.0f, 0.0f);
	bool bDedicatedPassEnabled = false;
	bool bHasStandardMaterial = false;
	bool bCastlilToonSceneShadow = true;
};
