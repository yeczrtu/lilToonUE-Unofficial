#pragma once

#include "CoreMinimal.h"
#include "SkeletalMeshSceneProxy.h"
#include "lilToonSceneProxyData.h"
#include "lilToonMaterialStreaming.h"

class UlilToonSkeletalMeshComponent;
struct FMeshBatch;
class FMaterialRenderProxy;

class LILTOONRUNTIME_API FlilToonSkeletalMeshSceneProxy : public FSkeletalMeshSceneProxy, public IlilToonSceneProxy
{
public:
	FlilToonSkeletalMeshSceneProxy(const UlilToonSkeletalMeshComponent* Component, FSkeletalMeshRenderData* InSkelMeshRenderData);
	FlilToonSkeletalMeshSceneProxy(
		const UlilToonSkeletalMeshComponent* Component,
		FSkeletalMeshRenderData* InSkelMeshRenderData,
		bool bInDedicatedPassEnabled);

	static SIZE_T GetlilToonTypeHash();
	virtual SIZE_T GetTypeHash() const override;

	virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override;
	virtual void DrawStaticElements(FStaticPrimitiveDrawInterface* PDI) override;
	virtual void GetDynamicMeshElements(
		const TArray<const FSceneView*>& Views,
		const FSceneViewFamily& ViewFamily,
		uint32 VisibilityMap,
		FMeshElementCollector& Collector) const override;
	virtual void GetStreamableRenderAssetInfo(
		const FBoxSphereBounds& InPrimitiveBounds,
		TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamableRenderAssets) const override;

#if RHI_RAYTRACING
	virtual void GetStaticRayTracingInstances(FStaticRayTracingInstances& OutRayTracingInstances) override;
	virtual void GetDynamicRayTracingInstances(FRayTracingInstanceCollector& Collector) override;
#endif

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
		return bReceivelilToonSceneShadow;
	}

	virtual const FlilToonSceneProxyMaterialData* FindlilToonMaterial(const FMeshBatch& MeshBatch) const override;
	void UpdateCompiledMaterial_RenderThread(
		int32 MaterialIndex,
		TSharedPtr<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe>&& CompiledMaterial);

	virtual TConstArrayView<FLightComponentId> GetGemVertexLightIds() const override { return GemVertexLightIds; }

private:
	static FSkinnedMeshSceneProxyDesc MakeSceneProxyDesc(
		const UlilToonSkeletalMeshComponent* Component, bool bDedicatedPassEnabled);
	bool IsSceneSurfaceMaterialEligible(int32 MaterialIndex) const;
	TArray<lilToon::MaterialStreaming::Internal::FDefinitionTextures> DedicatedTextures;
	TArray<FLightComponentId, TInlineAllocator<4>> GemVertexLightIds;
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

	void FillSkinnedSectionElement(
		const FSkeletalMeshLODRenderData& LODData,
		const FSkelMeshRenderSection& Section,
		FMeshBatchElement& OutElement) const;

	/**
	 * One skinned section as a dynamic batch that still needs its material; null when
	 * the section cannot be drawn in the view.
	 */
	FMeshBatch* AllocateSkinnedSectionMeshBatch(
		const FSceneView* View,
		const FSkeletalMeshLODRenderData& LODData,
		int32 LODIndex,
		int32 SectionIndex,
		FMeshElementCollector& Collector) const;

	void AddAdditionalMaterialPassMeshBatch(
		const FSceneView* View,
		int32 ViewIndex,
		const FSkeletalMeshLODRenderData& LODData,
		int32 LODIndex,
		int32 SectionIndex,
		const FSectionElementInfo& SectionElementInfo,
		const FAdditionalMaterialPass& AdditionalPass,
		FMeshElementCollector& Collector) const;

	void AddAdditionalMaterialPassMeshBatches(
		const TArray<const FSceneView*>& Views,
		const FSceneViewFamily& ViewFamily,
		uint32 VisibilityMap,
		FMeshElementCollector& Collector) const;

	/**
	 * The views in which this proxy emits its surface batches itself, so that the
	 * engine's depth and base passes leave them alone while custom depth is rendered.
	 */
	uint32 GetCustomDepthSurfaceViews(
		const TArray<const FSceneView*>& Views,
		const FSceneViewFamily& ViewFamily,
		uint32 VisibilityMap) const;

	/** The surface batches of those views, or the editor's selection outline batches. */
	void AddCustomDepthSurfaceMeshBatches(
		const TArray<const FSceneView*>& Views,
		uint32 ViewMask,
		bool bEditorOutlineBatches,
		FMeshElementCollector& Collector) const;

#if RHI_RAYTRACING
	struct FRayTracingCasterMaterialPolicy
	{
		bool bInlineEligible = false;
		bool bSoftShadowEligible = false;
	};

	bool ShouldCastRayTracedSceneShadow() const;
	bool IsRayTracedSceneShadowCasterMaterialEligible(
		int32 UseMaterialIndex,
		bool bIncludeCutoutCasters) const;
	const FMaterialRenderProxy* GetRayTracingSceneMaterialRenderProxy(
		int32 UseMaterialIndex,
		const UMaterialInterface* FallbackMaterial) const;

	/** The scene-shadow caster policy of this frame, as a ray tracing section sees it. */
	struct FRayTracingSceneShadowRules
	{
		bool bIncludeCutoutCasters = false;
		bool bPrimitiveCastsShadow = false;
	};
	FRayTracingSceneShadowRules GetRayTracingSceneShadowRules() const;

	/** Whether a section is traced, and with which hit material and scene-shadow flag. */
	bool ResolveRayTracingSection(
		int32 LODIndex,
		int32 SectionIndex,
		const FRayTracingSceneShadowRules& Rules,
		const FMaterialRenderProxy*& OutHitMaterial,
		bool& bOutCastsShadow) const;
	bool BuildDynamicRayTracingBatch(
		const FSkeletalMeshLODRenderData& LODData,
		int32 LODIndex,
		int32 SectionIndex,
		const FRayTracingSceneShadowRules& Rules,
		FMeshBatch& OutBatch) const;
#endif

	bool bCastlilToonSceneShadow = true;
	bool bReceivelilToonSceneShadow = true;
	FlilToonUnityReflectionSnapshot UnityReflectionInput;
	FlilToonUnityLightingInput UnityLightingInput;
	FVector4f UnityObjectAxes = FVector4f(-1.0f, 3.0f, 2.0f, 0.0f);
	bool bDedicatedPassEnabled = true;
	TArray<FlilToonSceneProxyMaterialData> lilToonMaterials;
	TArray<FAdditionalMaterialPass> AdditionalMaterialPasses;
#if WITH_EDITOR
	/** Material of the batch that only draws the editor selection outline. */
	const FMaterialRenderProxy* SelectionOutlineMaterialRenderProxy = nullptr;
#endif
#if RHI_RAYTRACING
	TArray<FRayTracingCasterMaterialPolicy> RayTracingCasterMaterialPolicies;
	TArray<const FMaterialRenderProxy*> RayTracingSceneMaterialRenderProxies;
#endif
};
