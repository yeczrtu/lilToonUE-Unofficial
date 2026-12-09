#include "lilToonSkeletalMeshSceneProxy.h"
#include "lilToonUnityMeshImportData.h"
#include "SkinnedMeshSceneProxyDesc.h"
#include "lilToonPlatformSupport.h"
#include "Engine/PointLight.h"
#include "Components/LightComponent.h"
#include "lilToonSkeletalMeshSceneProxyInternal.h"
#include "lilToonAdditionalMaterialDrawBindingInternal.h"
#include "lilToonAdditionalMaterialDrawSceneProxyInternal.h"
#include "lilToonMaterialStreaming.h"

#include "MaterialDomain.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "MeshBatch.h"
#include "Misc/EngineVersionComparison.h"
#include "RayTracingInstance.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RenderingThread.h"
#include "SceneManagement.h"
#include "SceneInterface.h"
#include "SceneView.h"
#include "SkeletalRenderPublic.h"
#include "lilToonRayTracing.h"
#include "lilToonDynamicMaterial.h"
#include "lilToonSkeletalMeshComponent.h"
#include "lilToonMaterialInstance.h"

namespace lilToon::SkeletalMesh::Internal
{
bool ShouldEmitAdditionalMaterialPassSection(
	const bool bMaterialHidden,
	const bool bSectionDisabled,
	const int32 NumTriangles)
{
	return !bMaterialHidden && !bSectionDisabled && NumTriangles > 0;
}

bool ShouldIncludeRayTracingSectionGeometry(
	const bool bMaterialHidden,
	const bool bSectionDisabled,
	const bool bVisibleInRayTracing)
{
	return !bMaterialHidden && !bSectionDisabled && bVisibleInRayTracing;
}

bool ShouldCastRayTracedSceneShadowForSection(
	const bool bSectionShadowCastingEnabled,
	const bool bPrimitiveCastsRayTracedSceneShadow,
	const bool bMaterialEligible)
{
	return bSectionShadowCastingEnabled &&
		bPrimitiveCastsRayTracedSceneShadow &&
		bMaterialEligible;
}
}

namespace
{
bool IsMaterialHiddenForRayTracing(
	const FSkeletalMeshObject* MeshObject,
	int32 LODIndex,
	int32 UseMaterialIndex)
{
	return MeshObject &&
		MeshObject->LODInfo.IsValidIndex(LODIndex) &&
		MeshObject->LODInfo[LODIndex].HiddenMaterials.IsValidIndex(UseMaterialIndex) &&
		MeshObject->LODInfo[LODIndex].HiddenMaterials[UseMaterialIndex];
}

bool ShouldIncludeRayTracingSectionGeometry(
	const FSkeletalMeshObject* MeshObject,
	const int32 LODIndex,
	const FSkelMeshRenderSection& Section,
	const int32 UseMaterialIndex)
{
	return lilToon::SkeletalMesh::Internal::ShouldIncludeRayTracingSectionGeometry(
		IsMaterialHiddenForRayTracing(MeshObject, LODIndex, UseMaterialIndex),
		Section.bDisabled,
		Section.bVisibleInRayTracing);
}
}

FSkinnedMeshSceneProxyDesc FlilToonSkeletalMeshSceneProxy::MakeSceneProxyDesc(
	const UlilToonSkeletalMeshComponent* Component, const bool bDedicatedPassEnabled)
{
	FSkinnedMeshSceneProxyDesc Desc(Component);
	if (bDedicatedPassEnabled && lilToon::Platform::SupportsDedicatedRendering(Component->GetWorld()))
	{
		// The view is backed by a reflected, component-owned array. Changing the
		// section materials after the base constructor is too late for relevance,
		// cached Lumen card commands and the engine's material usage bookkeeping.
		check(Component->SceneProxyMaterials.Num() == Component->GetNumMaterials());
		Desc.OverrideMaterials = Component->SceneProxyMaterials;
		Desc.MaterialRelevance = Component->GetMaterialRelevance(Desc.GetScene()->GetShaderPlatform());
	}
	return Desc;
}

FlilToonSkeletalMeshSceneProxy::FlilToonSkeletalMeshSceneProxy(
	const UlilToonSkeletalMeshComponent* Component,
	FSkeletalMeshRenderData* InSkelMeshRenderData)
	: FlilToonSkeletalMeshSceneProxy(Component, InSkelMeshRenderData, true)
{
}

FlilToonSkeletalMeshSceneProxy::FlilToonSkeletalMeshSceneProxy(
	const UlilToonSkeletalMeshComponent* Component,
	FSkeletalMeshRenderData* InSkelMeshRenderData,
	const bool bInDedicatedPassEnabled)
	: FSkeletalMeshSceneProxy(MakeSceneProxyDesc(Component, bInDedicatedPassEnabled), InSkelMeshRenderData)
	, bCastlilToonSceneShadow(Component->CastslilToonSceneShadow())
	, bReceivelilToonSceneShadow(Component->ReceiveslilToonSceneShadow())
	, bDedicatedPassEnabled(bInDedicatedPassEnabled && lilToon::Platform::SupportsDedicatedRendering(Component->GetWorld()))
{
	UnityLightingInput = Component->GetUnityLightingInput();
	UnityReflectionInput = FlilToonUnityReflectionSnapshot::Create(Component->GetUnityReflectionInput());
	UnityObjectAxes = lilToon::UnityMesh::GetUnityObjectAxes(Component->GetSkeletalMeshAsset());
	for (const APointLight* Light : Component->GetGemVertexLights())
	{
		if (GemVertexLightIds.Num() == 4) break;
		const ULightComponent* LightComponent = Light ? Light->GetLightComponent() : nullptr;
		GemVertexLightIds.Add(LightComponent ? LightComponent->GetLightComponentId() : FLightComponentId());
	}
	const int32 NumMaterials = Component->GetNumMaterials();
	TArray<uint64> BaseDynamicBatchUpperBoundsByLod;
	TArray<uint64> AdditionalDynamicBatchCountsByLod;
	if (RenderData)
	{
		BaseDynamicBatchUpperBoundsByLod.SetNumZeroed(RenderData->LODRenderData.Num());
		AdditionalDynamicBatchCountsByLod.SetNumZeroed(RenderData->LODRenderData.Num());
		for (int32 LODIndex = 0; LODIndex < RenderData->LODRenderData.Num(); ++LODIndex)
		{
			if (!LODSections.IsValidIndex(LODIndex))
			{
				continue;
			}
			const FSkeletalMeshLODRenderData& LODData = RenderData->LODRenderData[LODIndex];
			const FLODSectionElements& LODSection = LODSections[LODIndex];
			const int32 SectionCount = FMath::Min(
				LODData.RenderSections.Num(),
				LODSection.SectionElements.Num());
			for (int32 SectionIndex = 0; SectionIndex < SectionCount; ++SectionIndex)
			{
				const FSkelMeshRenderSection& Section = LODData.RenderSections[SectionIndex];
				if (Section.bDisabled || Section.NumTriangles == 0)
				{
					continue;
				}
				// Reserve a conservative two-batch upper bound per base section.
				// This keeps the custom repeated-draw bookkeeping independent of
				// every native UE overlay setting while remaining overflow-safe.
				BaseDynamicBatchUpperBoundsByLod[LODIndex] += 2;
			}
		}
	}

	if (bDedicatedPassEnabled)
	{
		lilToonMaterials.Reserve(NumMaterials);
		DedicatedTextures.Reserve(NumMaterials);
#if RHI_RAYTRACING
		RayTracingCasterMaterialPolicies.Reserve(NumMaterials);
		RayTracingSceneMaterialRenderProxies.Reserve(NumMaterials);
#endif

		for (int32 MaterialIndex = 0; MaterialIndex < NumMaterials; ++MaterialIndex)
		{
			UMaterialInterface* Material = Component->GetMaterial(MaterialIndex);
			const UlilToonMaterialInstance* lilToonMaterial =
				CastChecked<UlilToonMaterialInstance>(Material);

			FlilToonSceneProxyMaterialData MaterialData;
			MaterialData.MaterialIndex = MaterialIndex;
			MaterialData.MaterialRenderProxy = Material->GetRenderProxy();
			if (const UlilToonDynamicMaterial* DynamicMaterial =
				Component->GetDynamicMaterialOverride(MaterialIndex))
			{
				DedicatedTextures.Add(lilToon::MaterialStreaming::Internal::CaptureDefinitionTextures(
					DynamicMaterial->GetMaterialDefinitionRef()));
				MaterialData.CompiledMaterial =
					DynamicMaterial->GetCompiledMaterialSnapshot();
			}
			else
			{
				DedicatedTextures.Add(lilToon::MaterialStreaming::Internal::CaptureDefinitionTextures(
					lilToonMaterial->GetMaterialDefinitionRef()));
				MaterialData.CompiledMaterial =
					lilToonMaterial->GetCompiledMaterialSnapshot();
			}

	#if RHI_RAYTRACING
			FRayTracingCasterMaterialPolicy RayTracingCasterPolicy;
			if (const FlilToonCompiledMaterialDescriptor* Descriptor =
				MaterialData.GetDescriptor())
			{
				const bool bCommonCaster =
					!Descriptor->bInvisible &&
					!Descriptor->bAsOverlay &&
					EnumHasAnyFlags(
						Descriptor->PassMask,
						ElilToonMaterialPassMask::SceneShadowDepth);
				const UMaterialInterface* SceneMaterial = Component->GetRayTracingMaterialOverride(MaterialIndex);
				const EBlendMode MaterialBlendMode =
					SceneMaterial ? SceneMaterial->GetBlendMode() : BLEND_MAX;
				RayTracingCasterPolicy.bInlineEligible =
					bCommonCaster && Descriptor->BlendMode == ElilToonBlendMode::Opaque;
				RayTracingCasterPolicy.bSoftShadowEligible =
					bCommonCaster &&
					((Descriptor->BlendMode == ElilToonBlendMode::Opaque &&
							MaterialBlendMode == BLEND_Opaque) ||
						((Descriptor->BlendMode == ElilToonBlendMode::Cutout ||
							Descriptor->BlendMode == ElilToonBlendMode::FurCutout) &&
							MaterialBlendMode == BLEND_Masked &&
							Descriptor->SupportsRayTracedSoftCutoutSilhouette()));
			}
			RayTracingCasterMaterialPolicies.Add(RayTracingCasterPolicy);
			UMaterialInterface* RayTracingMaterial =
				Component->GetRayTracingMaterialOverride(MaterialIndex);
			RayTracingSceneMaterialRenderProxies.Add(
				RayTracingMaterial
					? RayTracingMaterial->GetRenderProxy()
					: MaterialData.MaterialRenderProxy);
	#endif

			lilToonMaterials.Add(MaterialData);
		}

		for (FLODSectionElements& LODSection : LODSections)
		{
			for (FSectionElementInfo& Section : LODSection.SectionElements)
			{
				if (lilToonMaterials.IsValidIndex(Section.UseMaterialIndex))
				{
					const FlilToonCompiledMaterialDescriptor* Descriptor =
						lilToonMaterials[Section.UseMaterialIndex].GetDescriptor();
					Section.bEnableShadowCasting &= Descriptor &&
						EnumHasAnyFlags(
							Descriptor->PassMask,
							ElilToonMaterialPassMask::SceneShadowDepth);
				}
			}
		}
	}

	for (int32 BindingIndex = 0;
		 BindingIndex < Component->AdditionalMaterialDrawBindings.Num();
		 ++BindingIndex)
	{
		if (Component->GetAdditionalMaterialBindingStatus(BindingIndex) !=
			ElilToonAdditionalMaterialBindingStatus::Resolved)
		{
			continue;
		}
		const FlilToonAdditionalMaterialDrawBinding& Binding =
			Component->AdditionalMaterialDrawBindings[BindingIndex];
		if (!Component->IsAdditionalMaterialBindingVisible(BindingIndex))
		{
			continue;
		}
		const TArray<TObjectPtr<UMaterialInterface>>& Materials =
			lilToon::AdditionalMaterialDraw::Internal::GetEffectiveMaterials(Binding);
		for (int32 MaterialIndex = 0; MaterialIndex < Materials.Num(); ++MaterialIndex)
		{
			UMaterialInterface* Material =
				Component->GetAdditionalMaterialForRendering(BindingIndex, MaterialIndex);
			const UlilToonMaterialInstance* lilToonMaterial =
				Cast<UlilToonMaterialInstance>(Material);
			const UlilToonMaterialInstance* SourceLilToonMaterial =
				UlilToonMaterialInstance::FindlilToonMaterial(Material);
			// Unity skips a None or missing additional material; the element keeps its index.
			if (!Material || (bDedicatedPassEnabled && !lilToonMaterial))
			{
				continue;
			}

			FAdditionalMaterialPass Candidate;
			Candidate.BindingIndex = BindingIndex;
			Candidate.MaterialIndex = MaterialIndex;
			Candidate.bCastRasterShadow =
				!SourceLilToonMaterial ||
				EnumHasAnyFlags(
					SourceLilToonMaterial->GetCompiledMaterialSnapshot()->GetDescriptor().PassMask,
					ElilToonMaterialPassMask::SceneShadowDepth);
			if (!lilToon::AdditionalMaterialDraw::Internal::TryMakeMeshBatchUserIndex(
					AdditionalMaterialPasses.Num(),
					Candidate.MeshBatchUserIndex))
			{
				continue;
			}
			Candidate.Material = Material;
			Candidate.MaterialRenderProxy = Material->GetRenderProxy();
			bool bSectionsValid = Candidate.MaterialRenderProxy != nullptr;
			bool bStandardUsagesValid = true;
			for (const FlilToonAdditionalMaterialDrawSection& Target : Binding.Sections)
			{
				if (!LODSections.IsValidIndex(Target.LODIndex) ||
					!LODSections[Target.LODIndex].SectionElements.IsValidIndex(Target.SectionIndex) ||
					LODSections[Target.LODIndex].SectionElements[Target.SectionIndex].UseMaterialIndex !=
						Target.ExpectedMaterialSlotIndex ||
					!RenderData || !RenderData->LODRenderData.IsValidIndex(Target.LODIndex) ||
					!RenderData->LODRenderData[Target.LODIndex].RenderSections.IsValidIndex(Target.SectionIndex))
				{
					bSectionsValid = false;
					break;
				}
				if (!bDedicatedPassEnabled)
				{
					const bool bUsesMeshDeformer =
						const_cast<UlilToonSkeletalMeshComponent*>(Component)
							->GetMeshDeformerInstanceForLOD(Target.LODIndex) != nullptr;
					bStandardUsagesValid &= Material->CheckMaterialUsage_Concurrent(
						bUsesMeshDeformer ? MATUSAGE_MeshDeformer : MATUSAGE_SkeletalMesh);
					if (bInstancedSkinnedMesh)
					{
						bStandardUsagesValid &= Material->CheckMaterialUsage_Concurrent(
							MATUSAGE_InstancedSkinnedMesh);
					}
					if (RenderData->LODRenderData[Target.LODIndex]
						.RenderSections[Target.SectionIndex].HasClothingData())
					{
						bStandardUsagesValid &= Material->CheckMaterialUsage_Concurrent(
							MATUSAGE_Clothing);
					}
				}
				Candidate.Sections.Add({
					Target.LODIndex,
					Target.SectionIndex,
					Target.ExpectedMaterialSlotIndex });
			}
			if (!bSectionsValid || Candidate.Sections.IsEmpty())
			{
				continue;
			}
			if (!bDedicatedPassEnabled && !bStandardUsagesValid)
			{
				Candidate.Material = UMaterial::GetDefaultMaterial(MD_Surface);
				Candidate.MaterialRenderProxy = Candidate.Material
					? Candidate.Material->GetRenderProxy()
					: nullptr;
				if (!Candidate.MaterialRenderProxy)
				{
					continue;
				}
			}

			TArray<uint64, TInlineAllocator<4>> CandidateCounts;
			CandidateCounts.SetNumZeroed(BaseDynamicBatchUpperBoundsByLod.Num());
			bool bFits = !CandidateCounts.IsEmpty();
			for (const FAdditionalMaterialPassSection& Target : Candidate.Sections)
			{
				if (!CandidateCounts.IsValidIndex(Target.LODIndex))
				{
					bFits = false;
					break;
				}
				++CandidateCounts[Target.LODIndex];
			}
			for (int32 LODIndex = 0; bFits && LODIndex < CandidateCounts.Num(); ++LODIndex)
			{
				if (CandidateCounts[LODIndex] > 0)
				{
					bFits = lilToon::AdditionalMaterialDraw::Internal::CanAppendDynamicMeshBatches(
						BaseDynamicBatchUpperBoundsByLod[LODIndex],
						AdditionalDynamicBatchCountsByLod[LODIndex],
						CandidateCounts[LODIndex]);
				}
			}
			if (!bFits)
			{
				continue;
			}
			for (int32 LODIndex = 0; LODIndex < CandidateCounts.Num(); ++LODIndex)
			{
				AdditionalDynamicBatchCountsByLod[LODIndex] += CandidateCounts[LODIndex];
			}
			if (bDedicatedPassEnabled)
			{
				Candidate.DedicatedTextures = lilToon::MaterialStreaming::Internal::CaptureDefinitionTextures(
					lilToonMaterial->GetMaterialDefinitionRef());
				Candidate.lilToonMaterial.MaterialIndex =
					NumMaterials + AdditionalMaterialPasses.Num();
				Candidate.lilToonMaterial.MaterialRenderProxy =
					Candidate.MaterialRenderProxy;
				Candidate.lilToonMaterial.CompiledMaterial =
					lilToonMaterial->GetCompiledMaterialSnapshot();
			}
			MaterialRelevance |= Candidate.Material->GetRelevance_Concurrent(
				GetScene().GetShaderPlatform());
			MaterialsInUse_GameThread.Add(Candidate.Material);
			AdditionalMaterialPasses.Add(MoveTemp(Candidate));
		}
	}
#if WITH_EDITOR
	UMaterialInterface* SelectionOutlineMaterial = nullptr;
	if (bDedicatedPassEnabled)
	{
		// The editor's selection outline pass only takes batches that are also offered
		// to the base pass. A translucent material keeps such a batch out of the opaque
		// base pass, and the outline pass draws it with the default surface material.
		UMaterial* DecalMaterial = UMaterial::GetDefaultMaterial(MD_DeferredDecal);
		if (DecalMaterial && IsTranslucentBlendMode(DecalMaterial->GetBlendMode()))
		{
			SelectionOutlineMaterial = DecalMaterial;
			SelectionOutlineMaterialRenderProxy = DecalMaterial->GetRenderProxy();
		}
	}
	if (!AdditionalMaterialPasses.IsEmpty() || SelectionOutlineMaterial)
	{
		TArray<UMaterialInterface*> UsedMaterials;
		Component->GetUsedMaterials(UsedMaterials, true);
		for (const FAdditionalMaterialPass& Pass : AdditionalMaterialPasses)
		{
			UsedMaterials.AddUnique(Pass.Material);
		}
		if (SelectionOutlineMaterial)
		{
			UsedMaterials.AddUnique(SelectionOutlineMaterial);
		}
		SetUsedMaterialForVerification(UsedMaterials);
	}
#endif
}

SIZE_T FlilToonSkeletalMeshSceneProxy::GetlilToonTypeHash()
{
	static size_t UniquePointer;
	return reinterpret_cast<size_t>(&UniquePointer);
}

SIZE_T FlilToonSkeletalMeshSceneProxy::GetTypeHash() const
{
	return GetlilToonTypeHash();
}

FPrimitiveViewRelevance FlilToonSkeletalMeshSceneProxy::GetViewRelevance(const FSceneView* View) const
{
	FPrimitiveViewRelevance Result = FSkeletalMeshSceneProxy::GetViewRelevance(View);
	if (!bDedicatedPassEnabled)
	{
		if (!AdditionalMaterialPasses.IsEmpty())
		{
			Result.bStaticRelevance = false;
			Result.bDynamicRelevance = true;
		}
		return Result;
	}

	const bool bRenderingHitProxies =
		View && View->Family && View->Family->EngineShowFlags.HitProxies;
	Result.bStaticRelevance = false;
	Result.bDynamicRelevance = true;
	Result.bRenderInMainPass = bRenderingHitProxies;
	Result.bRenderInDepthPass = false;
	Result.bRenderCustomDepth = ShouldRenderCustomDepth();
	Result.bVelocityRelevance = false;
	const lilToon::RayTracing::FSceneShadowCasterPolicy CasterPolicy =
		lilToon::RayTracing::GetSceneShadowCasterPolicy_AnyThread();
	Result.bShadowRelevance =
		Result.bShadowRelevance && bCastlilToonSceneShadow && CasterPolicy.bCastSceneShadows;

	return Result;
}

bool FlilToonSkeletalMeshSceneProxy::IsSceneSurfaceMaterialEligible(const int32 MaterialIndex) const
{
	const FlilToonCompiledMaterialDescriptor* Descriptor = lilToonMaterials.IsValidIndex(MaterialIndex)
		? lilToonMaterials[MaterialIndex].GetDescriptor() : nullptr;
	return Descriptor && !Descriptor->bInvisible && !Descriptor->bAsOverlay &&
		Descriptor->MaterialRole == ElilToonMaterialRole::Surface;
}

void FlilToonSkeletalMeshSceneProxy::DrawStaticElements(FStaticPrimitiveDrawInterface* PDI)
{
	if (!bDedicatedPassEnabled)
	{
		FSkeletalMeshSceneProxy::DrawStaticElements(PDI);
		return;
	}
	class FSurfaceCaptureDrawInterface final : public FStaticPrimitiveDrawInterface
	{
	public:
		FSurfaceCaptureDrawInterface(FStaticPrimitiveDrawInterface& InTarget,
			TFunctionRef<bool(const FMeshBatch&)> InShouldCapture)
			: Target(InTarget), ShouldCapture(InShouldCapture) {}
		virtual void SetHitProxy(HHitProxy* HitProxy) override { Target.SetHitProxy(HitProxy); }
		virtual void ReserveMemoryForMeshes(int32 MeshNum) override { Target.ReserveMemoryForMeshes(MeshNum); }
		virtual void DrawMesh(const FMeshBatch& Mesh, float ScreenSize) override
		{
			if (ShouldCapture(Mesh))
			{
				Target.DrawMesh(Mesh, ScreenSize);
			}
		}
	private:
		FStaticPrimitiveDrawInterface& Target;
		TFunctionRef<bool(const FMeshBatch&)> ShouldCapture;
	};
	const auto ShouldCapture = [this](const FMeshBatch& Mesh)
	{
		const FlilToonSceneProxyMaterialData* Material = FindlilToonMaterial(Mesh);
		return !Material || IsSceneSurfaceMaterialEligible(Material->MaterialIndex);
	};
	// Card capture also accepts bUseForMaterial, so suppress the static draw
	// entirely for invisible/non-surface slots. Dedicated and editor selection
	// batches use GetDynamicMeshElements and remain available.
	FSurfaceCaptureDrawInterface CapturePDI(*PDI, ShouldCapture);
	FSkeletalMeshSceneProxy::DrawStaticElements(&CapturePDI);
}

void FlilToonSkeletalMeshSceneProxy::GetStreamableRenderAssetInfo(
	const FBoxSphereBounds& InPrimitiveBounds,
	TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamableRenderAssets) const
{
	FSkeletalMeshSceneProxy::GetStreamableRenderAssetInfo(
		InPrimitiveBounds,
		OutStreamableRenderAssets);
	if (!SkinnedAsset)
	{
		return;
	}
	const EMaterialQualityLevel::Type QualityLevel =
		GetCurrentMaterialQualityLevelChecked();
	// Dedicated shaders can use maps absent from the selected fallback graph.
	for (int32 MaterialIndex = 0; MaterialIndex < DedicatedTextures.Num(); ++MaterialIndex)
	{
		static const FMeshUVChannelInfo FallbackUVChannelData(1.0f);
		const FMeshUVChannelInfo* UVChannelData = SkinnedAsset->GetUVChannelData(MaterialIndex);
		lilToon::MaterialStreaming::Internal::AppendDefinitionStreamingInfo(
			DedicatedTextures[MaterialIndex], InPrimitiveBounds,
			UVChannelData ? *UVChannelData : FallbackUVChannelData, OutStreamableRenderAssets);
	}
	TSet<TPair<const UMaterialInterface*, int32>> Added;
	for (const FAdditionalMaterialPass& Pass : AdditionalMaterialPasses)
	{
		for (const FAdditionalMaterialPassSection& Target : Pass.Sections)
		{
			const TPair<const UMaterialInterface*, int32> Key(
				Pass.Material,
				Target.ExpectedMaterialSlotIndex);
			if (!Pass.Material || Added.Contains(Key))
			{
				continue;
			}
			Added.Add(Key);
			static const FMeshUVChannelInfo FallbackUVChannelData(1.0f);
			const FMeshUVChannelInfo* UVChannelData =
				SkinnedAsset->GetUVChannelData(Target.ExpectedMaterialSlotIndex);
			if (!UVChannelData)
			{
				UVChannelData = &FallbackUVChannelData;
			}
			if (TSharedPtr<const FMaterialCachedTexturesSamplingInfo> SamplingInfo =
				Pass.Material->GetCachedTexturesSamplingInfo())
			{
				lilToon::MaterialStreaming::Internal::AppendCachedMaterialStreamingInfo(
					*SamplingInfo,
					InPrimitiveBounds,
					*UVChannelData,
					QualityLevel,
					OutStreamableRenderAssets);
			}
			lilToon::MaterialStreaming::Internal::AppendDefinitionStreamingInfo(
				Pass.DedicatedTextures, InPrimitiveBounds, *UVChannelData, OutStreamableRenderAssets);
		}
	}
}

void FlilToonSkeletalMeshSceneProxy::GetDynamicMeshElements(
	const TArray<const FSceneView*>& Views,
	const FSceneViewFamily& ViewFamily,
	const uint32 VisibilityMap,
	FMeshElementCollector& Collector) const
{
	const uint32 CustomDepthSurfaceViews =
		GetCustomDepthSurfaceViews(Views, ViewFamily, VisibilityMap);
	if (const uint32 EngineBatchViews = VisibilityMap & ~CustomDepthSurfaceViews)
	{
		FSkeletalMeshSceneProxy::GetDynamicMeshElements(
			Views,
			ViewFamily,
			EngineBatchViews,
			Collector);
	}
	if (CustomDepthSurfaceViews != 0)
	{
		AddCustomDepthSurfaceMeshBatches(Views, CustomDepthSurfaceViews, false, Collector);
	}
	AddAdditionalMaterialPassMeshBatches(Views, ViewFamily, VisibilityMap, Collector);
#if WITH_EDITOR
	// After every batch the dedicated renderer draws: their order within the primitive
	// is part of its transparent sort and must not depend on the editor selection.
	if (CustomDepthSurfaceViews != 0)
	{
		AddCustomDepthSurfaceMeshBatches(Views, CustomDepthSurfaceViews, true, Collector);
	}
#endif
}

void FlilToonSkeletalMeshSceneProxy::AddAdditionalMaterialPassMeshBatches(
	const TArray<const FSceneView*>& Views,
	const FSceneViewFamily& ViewFamily,
	const uint32 VisibilityMap,
	FMeshElementCollector& Collector) const
{
	const FEngineShowFlags& ShowFlags = ViewFamily.EngineShowFlags;
	if (AdditionalMaterialPasses.IsEmpty() || !MeshObject || !RenderData ||
		!ShowFlags.SkeletalMeshes || !ShowFlags.Materials ||
		ShowFlags.Wireframe || ShowFlags.HitProxies ||
		ShowFlags.Collision || ShowFlags.CollisionPawn ||
		ShowFlags.CollisionVisibility)
	{
		return;
	}
	const int32 LODIndex = MeshObject->GetLOD();
	if (!RenderData->LODRenderData.IsValidIndex(LODIndex) ||
		!LODSections.IsValidIndex(LODIndex))
	{
		return;
	}
	const FSkeletalMeshLODRenderData& LODData =
		RenderData->LODRenderData[LODIndex];
	const FLODSectionElements& LODSection = LODSections[LODIndex];
	for (const FAdditionalMaterialPass& Pass : AdditionalMaterialPasses)
	{
		for (const FAdditionalMaterialPassSection& Target : Pass.Sections)
		{
			if (Target.LODIndex != LODIndex ||
				!LODData.RenderSections.IsValidIndex(Target.SectionIndex) ||
				!LODSection.SectionElements.IsValidIndex(Target.SectionIndex))
			{
				continue;
			}
			const FSkelMeshRenderSection& Section =
				LODData.RenderSections[Target.SectionIndex];
			const FSectionElementInfo& SectionElementInfo =
				LODSection.SectionElements[Target.SectionIndex];
			if (SectionElementInfo.UseMaterialIndex != Target.ExpectedMaterialSlotIndex ||
				!lilToon::SkeletalMesh::Internal::ShouldEmitAdditionalMaterialPassSection(
					IsMaterialHiddenForRayTracing(
						MeshObject,
						LODIndex,
						SectionElementInfo.UseMaterialIndex),
					Section.bDisabled,
					Section.NumTriangles))
			{
				continue;
			}
			for (int32 ViewIndex = 0;
				 ViewIndex < FMath::Min(Views.Num(), 32);
				 ++ViewIndex)
			{
				if ((VisibilityMap & (1u << ViewIndex)) == 0 || !Views[ViewIndex])
				{
					continue;
				}
				AddAdditionalMaterialPassMeshBatch(
					Views[ViewIndex],
					ViewIndex,
					LODData,
					LODIndex,
					Target.SectionIndex,
					SectionElementInfo,
					Pass,
					Collector);
			}
		}
	}
}

void FlilToonSkeletalMeshSceneProxy::FillSkinnedSectionElement(
	const FSkeletalMeshLODRenderData& LODData,
	const FSkelMeshRenderSection& Section,
	FMeshBatchElement& OutElement) const
{
	// The section's triangles over its own vertex range, drawn with this proxy's
	// primitive data and instance count.
	OutElement.IndexBuffer = LODData.MultiSizeIndexContainer.GetIndexBuffer();
	OutElement.FirstIndex = Section.BaseIndex;
	OutElement.NumPrimitives = Section.NumTriangles;
	OutElement.MinVertexIndex = Section.GetVertexBufferIndex();
	OutElement.MaxVertexIndex = OutElement.MinVertexIndex + Section.GetNumVertices() - 1;
	OutElement.PrimitiveUniformBuffer = GetUniformBuffer();
	OutElement.NumInstances = GetInstanceDataHeader().NumInstances;
	OutElement.bFetchInstanceCountFromScene = bInstancedSkinnedMesh;
}

FMeshBatch* FlilToonSkeletalMeshSceneProxy::AllocateSkinnedSectionMeshBatch(
	const FSceneView* View,
	const FSkeletalMeshLODRenderData& LODData,
	const int32 LODIndex,
	const int32 SectionIndex,
	FMeshElementCollector& Collector) const
{
	const FVertexFactory* VertexFactory = MeshObject->GetSkinVertexFactory(
		View,
		LODIndex,
		SectionIndex,
		ESkinVertexFactoryMode::Default);
	if (!VertexFactory)
	{
		return nullptr;
	}

	// The same skinned section as the engine's base draw, without selection, overlay,
	// virtual texture or Lumen card contribution.
	FMeshBatch& Mesh = Collector.AllocateMesh();
	Mesh.VertexFactory = VertexFactory;
	Mesh.Type = PT_TriangleList;
	Mesh.SegmentIndex = SectionIndex;
	Mesh.ReverseCulling = IsLocalToWorldDeterminantNegative();
	FMeshBatchElement& Element = Mesh.Elements[0];
	FillSkinnedSectionElement(LODData, LODData.RenderSections[SectionIndex], Element);
	// As the engine's own skinned section batches: UE 5.8 forces instance culling for them under the mobile
	// GPU Scene; UE 5.9 dropped that, together with bMobileGPUScene.
#if UE_VERSION_OLDER_THAN(5, 9, 0)
	Element.bForceInstanceCulling =
		bMobileGPUScene && !VertexFactory->GetType()->SupportsGPUSkinPassThrough();
#endif
	Mesh.bSelectable = false;
	Mesh.bUseSelectionOutline = false;
	Mesh.bOverlayMaterial = false;
	Mesh.bRenderToVirtualTexture = false;
	Mesh.bUseForLumenSurfaceCacheCapture = false;
	Mesh.bWireframe |= bForceWireframe;
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	Mesh.VisualizeLODIndex = LODIndex;
	Element.VisualizeElementIndex = SectionIndex;
#endif
	return &Mesh;
}

void FlilToonSkeletalMeshSceneProxy::AddAdditionalMaterialPassMeshBatch(
	const FSceneView* View,
	const int32 ViewIndex,
	const FSkeletalMeshLODRenderData& LODData,
	const int32 LODIndex,
	const int32 SectionIndex,
	const FSectionElementInfo& SectionElementInfo,
	const FAdditionalMaterialPass& AdditionalPass,
	FMeshElementCollector& Collector) const
{
	if (!View || !LODData.RenderSections.IsValidIndex(SectionIndex) ||
		!AdditionalPass.MaterialRenderProxy)
	{
		return;
	}
	// The same skinned section as the base draw, redrawn with the binding's material.
	FMeshBatch* Mesh =
		AllocateSkinnedSectionMeshBatch(View, LODData, LODIndex, SectionIndex, Collector);
	if (!Mesh)
	{
		return;
	}
	Mesh->LODIndex = LODIndex;
	const int32 FirstDynamicBoundsIndex = MeshObject->GetDynamicBoundsStartOffset(LODIndex);
	if (bAllowDynamicMeshBounds && FirstDynamicBoundsIndex >= 0)
	{
		Mesh->DynamicMeshBoundsIndex = FirstDynamicBoundsIndex + SectionIndex;
	}
	// Identifies the binding pass to the dedicated renderer.
	Mesh->Elements[0].UserIndex = AdditionalPass.MeshBatchUserIndex;

	// An extra surface only: raster shadows only when the binding's material casts them.
	Mesh->MaterialRenderProxy = AdditionalPass.MaterialRenderProxy;
	Mesh->CastShadow =
		AdditionalPass.bCastRasterShadow && SectionElementInfo.bEnableShadowCasting;
#if RHI_RAYTRACING
	Mesh->CastRayTracedShadow = false;
#endif
	Mesh->bCanApplyViewModeOverrides = !bDedicatedPassEnabled;
	if (bDedicatedPassEnabled)
	{
		// The dedicated renderer draws it. The engine's depth and base passes must not,
		// and they are offered every dynamic batch while the primitive renders custom depth.
		Mesh->bUseForMaterial = false;
		Mesh->bUseForDepthPass = false;
		Mesh->bUseAsOccluder = false;
	}
	Collector.AddMesh(ViewIndex, *Mesh);
}

uint32 FlilToonSkeletalMeshSceneProxy::GetCustomDepthSurfaceViews(
	const TArray<const FSceneView*>& Views,
	const FSceneViewFamily& ViewFamily,
	const uint32 VisibilityMap) const
{
	// Custom depth relevance makes the renderer offer every dynamic batch of the
	// primitive to its depth and base passes as well. Those passes then ask the proxy,
	// not the view relevance, whether it renders in the main pass, and the dedicated
	// path keeps that on for ray tracing and Lumen. So with custom depth on, the
	// engine's own batches would be drawn with the UE Standard materials.
	if (!bDedicatedPassEnabled || !ShouldRenderCustomDepth() || !MeshObject || !RenderData)
	{
		return 0;
	}
	// The engine's batches still serve hit proxies, debug view modes and the debug
	// drawing and section highlighting that come with them.
	const FEngineShowFlags& ShowFlags = ViewFamily.EngineShowFlags;
	if (ShowFlags.HitProxies || IsRichView(ViewFamily) ||
		ShowFlags.Bounds || ShowFlags.Bones || ShowFlags.MassProperties ||
		ShowFlags.Collision || ShowFlags.CollisionPawn || ShowFlags.CollisionVisibility ||
		ShowFlags.VertexColors || ShowFlags.VisualizeGPUSkinCache)
	{
		return 0;
	}
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	if (bDrawDebugSkeleton)
	{
		return 0;
	}
#endif
#if WITH_EDITORONLY_DATA
	if (MeshObject->SelectedEditorMaterial != INDEX_NONE ||
		MeshObject->SelectedEditorSection != INDEX_NONE ||
		MeshObject->MaterialIndexPreview != INDEX_NONE ||
		MeshObject->SectionIndexPreview != INDEX_NONE ||
		(PoseWatchDynamicData && !PoseWatchDynamicData->PoseWatches.IsEmpty()))
	{
		return 0;
	}
#endif

	uint32 ViewMask = 0;
	for (int32 ViewIndex = 0; ViewIndex < FMath::Min(Views.Num(), 32); ++ViewIndex)
	{
		// Shadow depth gathers are not tied to custom depth relevance.
		const FSceneView* View = Views[ViewIndex];
		if ((VisibilityMap & (1u << ViewIndex)) != 0 && View &&
			!View->GetDynamicMeshElementsShadowCullFrustum())
		{
			ViewMask |= 1u << ViewIndex;
		}
	}
	return ViewMask;
}

void FlilToonSkeletalMeshSceneProxy::AddCustomDepthSurfaceMeshBatches(
	const TArray<const FSceneView*>& Views,
	const uint32 ViewMask,
	const bool bEditorOutlineBatches,
	FMeshElementCollector& Collector) const
{
#if WITH_EDITOR
	// The editor's selection outline and level instance passes need a batch that is
	// used for materials. Its translucent material keeps it out of the opaque base
	// pass, and FindlilToonMaterial keeps it from the dedicated renderer.
	const bool bOutlineSelection =
		!bCanHighlightSelectedSections && (IsSelected() || WantsEditorEffects());
	if (bEditorOutlineBatches &&
		(!SelectionOutlineMaterialRenderProxy ||
			!(bOutlineSelection || IsEditingLevelInstanceChild())))
	{
		return;
	}
#else
	if (bEditorOutlineBatches)
	{
		return;
	}
#endif
	const int32 LODIndex = MeshObject->GetLOD();
	if (LODIndex < RenderData->CurrentFirstLODIdx ||
		!RenderData->LODRenderData.IsValidIndex(LODIndex) ||
		!LODSections.IsValidIndex(LODIndex))
	{
		return;
	}
	const FSkeletalMeshLODRenderData& LODData = RenderData->LODRenderData[LODIndex];
	const TArray<FSectionElementInfo>& SectionElements = LODSections[LODIndex].SectionElements;
	const int32 SectionCount = FMath::Min(LODData.RenderSections.Num(), SectionElements.Num());
	for (int32 SectionIndex = 0; SectionIndex < SectionCount; ++SectionIndex)
	{
		const FSkelMeshRenderSection& Section = LODData.RenderSections[SectionIndex];
		const FSectionElementInfo& SectionElementInfo = SectionElements[SectionIndex];
		if (!SectionElementInfo.Material ||
			!lilToon::SkeletalMesh::Internal::ShouldEmitAdditionalMaterialPassSection(
				IsMaterialHiddenForRayTracing(
					MeshObject,
					LODIndex,
					SectionElementInfo.UseMaterialIndex),
				Section.bDisabled,
				Section.NumTriangles))
		{
			continue;
		}
#if WITH_EDITOR
		if (bEditorOutlineBatches)
		{
			// The outline pass draws the whole section here. A slot whose lilToon material
			// draws nothing must stay without one, as its fully masked UE Standard
			// material gave the engine's own batch.
			const FlilToonCompiledMaterialDescriptor* Descriptor =
				lilToonMaterials.IsValidIndex(SectionElementInfo.UseMaterialIndex)
					? lilToonMaterials[SectionElementInfo.UseMaterialIndex].GetDescriptor()
					: nullptr;
			if (Descriptor && Descriptor->bInvisible)
			{
				continue;
			}
		}
#endif
		for (int32 ViewIndex = 0; ViewIndex < FMath::Min(Views.Num(), 32); ++ViewIndex)
		{
			if ((ViewMask & (1u << ViewIndex)) == 0)
			{
				continue;
			}
			FMeshBatch* Mesh = AllocateSkinnedSectionMeshBatch(
				Views[ViewIndex], LODData, LODIndex, SectionIndex, Collector);
			if (!Mesh)
			{
				continue;
			}
			Mesh->bUseForDepthPass = false;
			Mesh->bUseAsOccluder = false;
			Mesh->bCanApplyViewModeOverrides = false;
#if WITH_EDITOR
			if (bEditorOutlineBatches)
			{
				Mesh->MaterialRenderProxy = SelectionOutlineMaterialRenderProxy;
				Mesh->CastShadow = false;
				Mesh->bUseSelectionOutline = bOutlineSelection;
			}
			else
#endif
			{
				// The section's base draw for the dedicated renderer and the custom
				// depth pass, neither of which reads the flags the engine's depth and
				// base passes filter on. Like the engine's dynamic batch it carries no
				// LOD index, and FindlilToonMaterial resolves it against the mesh
				// object's current LOD.
				Mesh->MaterialRenderProxy = SectionElementInfo.Material->GetRenderProxy();
				Mesh->CastShadow = SectionElementInfo.bEnableShadowCasting;
				Mesh->bUseForMaterial = false;
			}
			Collector.AddMesh(ViewIndex, *Mesh);
		}
	}
}

#if RHI_RAYTRACING
bool FlilToonSkeletalMeshSceneProxy::ShouldCastRayTracedSceneShadow() const
{
	const lilToon::RayTracing::FSceneShadowCasterPolicy CasterPolicy =
		lilToon::RayTracing::GetSceneShadowCasterPolicy_AnyThread();
	return CasterPolicy.bCastSceneShadows &&
		bCastlilToonSceneShadow &&
		CastsDynamicShadow();
}

bool FlilToonSkeletalMeshSceneProxy::IsRayTracedSceneShadowCasterMaterialEligible(
	const int32 UseMaterialIndex,
	const bool bIncludeCutoutCasters) const
{
	if (!RayTracingCasterMaterialPolicies.IsValidIndex(UseMaterialIndex))
	{
		return false;
	}

	const FRayTracingCasterMaterialPolicy& MaterialPolicy =
		RayTracingCasterMaterialPolicies[UseMaterialIndex];
	return bIncludeCutoutCasters
		? MaterialPolicy.bSoftShadowEligible
		: MaterialPolicy.bInlineEligible;
}

const FMaterialRenderProxy* FlilToonSkeletalMeshSceneProxy::GetRayTracingSceneMaterialRenderProxy(
	const int32 UseMaterialIndex,
	const UMaterialInterface* FallbackMaterial) const
{
	if (RayTracingSceneMaterialRenderProxies.IsValidIndex(UseMaterialIndex))
	{
		if (const FMaterialRenderProxy* OverrideProxy = RayTracingSceneMaterialRenderProxies[UseMaterialIndex])
		{
			return OverrideProxy;
		}
	}
	return FallbackMaterial ? FallbackMaterial->GetRenderProxy() : nullptr;
}

FlilToonSkeletalMeshSceneProxy::FRayTracingSceneShadowRules
FlilToonSkeletalMeshSceneProxy::GetRayTracingSceneShadowRules() const
{
	FRayTracingSceneShadowRules Rules;
	Rules.bIncludeCutoutCasters =
		lilToon::RayTracing::GetSceneShadowCasterPolicy_AnyThread().bIncludeCutoutCasters;
	Rules.bPrimitiveCastsShadow = ShouldCastRayTracedSceneShadow();
	return Rules;
}

bool FlilToonSkeletalMeshSceneProxy::ResolveRayTracingSection(
	const int32 LODIndex,
	const int32 SectionIndex,
	const FRayTracingSceneShadowRules& Rules,
	const FMaterialRenderProxy*& OutHitMaterial,
	bool& bOutCastsShadow) const
{
	if (!RenderData ||
		!RenderData->LODRenderData.IsValidIndex(LODIndex) ||
		!LODSections.IsValidIndex(LODIndex))
	{
		return false;
	}
	const TArray<FSkelMeshRenderSection>& RenderSections =
		RenderData->LODRenderData[LODIndex].RenderSections;
	const TArray<FSectionElementInfo>& Elements = LODSections[LODIndex].SectionElements;
	if (!RenderSections.IsValidIndex(SectionIndex) || !Elements.IsValidIndex(SectionIndex))
	{
		return false;
	}

	// A section is traced only with a material, while its slot is shown and the
	// section itself is enabled and visible to ray tracing.
	const FSectionElementInfo& Element = Elements[SectionIndex];
	if (!Element.Material ||
		!ShouldIncludeRayTracingSectionGeometry(
			MeshObject,
			LODIndex,
			RenderSections[SectionIndex],
			Element.UseMaterialIndex))
	{
		return false;
	}

	OutHitMaterial = GetRayTracingSceneMaterialRenderProxy(Element.UseMaterialIndex, Element.Material);
	bOutCastsShadow = lilToon::SkeletalMesh::Internal::ShouldCastRayTracedSceneShadowForSection(
		Element.bEnableShadowCasting,
		Rules.bPrimitiveCastsShadow,
		IsRayTracedSceneShadowCasterMaterialEligible(Element.UseMaterialIndex, Rules.bIncludeCutoutCasters));
	return OutHitMaterial != nullptr;
}

void FlilToonSkeletalMeshSceneProxy::GetStaticRayTracingInstances(
	FStaticRayTracingInstances& OutRayTracingInstances)
{
	// The engine gathers the cached instance of every LOD. The dedicated path then
	// swaps in its own hit materials and scene-shadow decision per section, and
	// leaves out what it never traces: overlay copies and untraced sections.
	FSkeletalMeshSceneProxy::GetStaticRayTracingInstances(OutRayTracingInstances);
	if (!bDedicatedPassEnabled)
	{
		return;
	}

	const FRayTracingSceneShadowRules Rules = GetRayTracingSceneShadowRules();
	for (int32 LODIndex = 0; LODIndex < OutRayTracingInstances.LODs.Num(); ++LODIndex)
	{
		TArray<FRayTracingInstance, TInlineAllocator<1>>& Instances =
			OutRayTracingInstances.LODs[LODIndex].Instances;
		for (FRayTracingInstance& Instance : Instances)
		{
			TArray<FMeshBatch> TracedBatches;
			TracedBatches.Reserve(Instance.Materials.Num());
			for (FMeshBatch& Batch : Instance.Materials)
			{
				const FMaterialRenderProxy* HitMaterial = nullptr;
				bool bCastsShadow = false;
				if (Batch.bOverlayMaterial ||
					!ResolveRayTracingSection(LODIndex, Batch.SegmentIndex, Rules, HitMaterial, bCastsShadow))
				{
					continue;
				}
				Batch.MaterialRenderProxy = HitMaterial;
				Batch.CastShadow = bCastsShadow;
				Batch.CastRayTracedShadow = bCastsShadow;
				TracedBatches.Add(MoveTemp(Batch));
			}
			Instance.Materials = MoveTemp(TracedBatches);
		}
		Instances.RemoveAll([](const FRayTracingInstance& Instance)
		{
			return Instance.Materials.IsEmpty();
		});
	}
}

bool FlilToonSkeletalMeshSceneProxy::BuildDynamicRayTracingBatch(
	const FSkeletalMeshLODRenderData& LODData,
	const int32 LODIndex,
	const int32 SectionIndex,
	const FRayTracingSceneShadowRules& Rules,
	FMeshBatch& OutBatch) const
{
	const FMaterialRenderProxy* HitMaterial = nullptr;
	bool bCastsShadow = false;
	if (!ResolveRayTracingSection(LODIndex, SectionIndex, Rules, HitMaterial, bCastsShadow))
	{
		return false;
	}
	const FVertexFactory* VertexFactory = MeshObject->GetSkinVertexFactory(
		nullptr,
		LODIndex,
		SectionIndex,
		ESkinVertexFactoryMode::RayTracing);
	if (!VertexFactory)
	{
		return false;
	}

	OutBatch.VertexFactory = VertexFactory;
	OutBatch.MaterialRenderProxy = HitMaterial;
	OutBatch.Type = PT_TriangleList;
	OutBatch.SegmentIndex = SectionIndex;
	OutBatch.MeshIdInPrimitive = SectionIndex;
	OutBatch.CastShadow = bCastsShadow;
	OutBatch.CastRayTracedShadow = bCastsShadow;
	FillSkinnedSectionElement(LODData, LODData.RenderSections[SectionIndex], OutBatch.Elements[0]);
	return true;
}

void FlilToonSkeletalMeshSceneProxy::GetDynamicRayTracingInstances(FRayTracingInstanceCollector& Collector)
{
	if (!bDedicatedPassEnabled)
	{
		FSkeletalMeshSceneProxy::GetDynamicRayTracingInstances(Collector);
		return;
	}

	// Only primitives the renderer gathers every frame reach here; cached ones
	// were already described by GetStaticRayTracingInstances. UE's flags leave a
	// primitive that does not render in the main pass out of ray tracing. The
	// component keeps its main pass on (ApplylilToonMainPassPolicy), so only a
	// runtime SetRenderInMainPass(false) takes it out, as for lilToon static meshes.
	const ERayTracingPrimitiveFlags PrimitiveFlags = GetRayTracingPrimitiveFlags();
	const ERayTracingPrimitiveFlags NotTracedFlags =
		ERayTracingPrimitiveFlags::Exclude |
		ERayTracingPrimitiveFlags::Skip |
		ERayTracingPrimitiveFlags::UnsupportedProxyType;
	if (EnumHasAnyFlags(PrimitiveFlags, NotTracedFlags) ||
		!EnumHasAnyFlags(PrimitiveFlags, ERayTracingPrimitiveFlags::Dynamic))
	{
		return;
	}

	// The skinned geometry this frame traces and the LOD it was built from.
	FRayTracingGeometry* Geometry = MeshObject ? MeshObject->GetRayTracingGeometry() : nullptr;
	const int32 LODIndex = MeshObject ? MeshObject->GetRayTracingLOD() : INDEX_NONE;
	if (!Geometry || !RenderData ||
		LODIndex < RenderData->CurrentFirstLODIdx ||
		!RenderData->LODRenderData.IsValidIndex(LODIndex) ||
		!LODSections.IsValidIndex(LODIndex))
	{
		return;
	}
	const FSkeletalMeshLODRenderData& LODData = RenderData->LODRenderData[LODIndex];
	const int32 SectionCount = LODSections[LODIndex].SectionElements.Num();
	// Geometry segment i is render section i, so the geometry must describe this
	// LOD with one segment per section.
	if (!ensureMsgf(
			Geometry->LODIndex == LODIndex &&
				Geometry->GetInitializer().IndexBuffer.IsValid() &&
				SectionCount == LODData.RenderSections.Num() &&
				SectionCount == Geometry->GetInitializer().Segments.Num(),
			TEXT("lilToon: the skinned ray tracing geometry of %s does not match its LOD %d section by section."),
			*MeshObject->GetDebugName().ToString(),
			LODIndex))
	{
		return;
	}

	const TConstArrayView<const FSceneView*> Views = Collector.GetViews();
	const uint32 VisibilityMap = Collector.GetVisibilityMap();
	const int32 BuildViewIndex = FMath::CountTrailingZeros(VisibilityMap);
	if (!Views.IsValidIndex(BuildViewIndex))
	{
		return;
	}

	const FRayTracingSceneShadowRules Rules = GetRayTracingSceneShadowRules();
	TArray<FMeshBatch>& Batches = Collector.AllocateMeshBatchArray();
	Batches.Reserve(SectionCount);
	// World position offset is applied by the dynamic geometry update, which every
	// traced vertex factory has to support.
	bool bCanApplyWorldPositionOffset = true;
	for (int32 SectionIndex = 0; SectionIndex < SectionCount; ++SectionIndex)
	{
		FMeshBatch Batch;
		if (!BuildDynamicRayTracingBatch(LODData, LODIndex, SectionIndex, Rules, Batch))
		{
			continue;
		}
		if (bAnySegmentUsesWorldPositionOffset &&
			!Batch.VertexFactory->GetType()->SupportsRayTracingDynamicGeometry())
		{
			ensureMsgf(false,
				TEXT("lilToon: %s uses world position offset, which vertex factory %s cannot apply to its ray tracing geometry."),
				*MeshObject->GetDebugName().ToString(),
				Batch.VertexFactory->GetType()->GetName());
			bCanApplyWorldPositionOffset = false;
		}
		Batches.Add(MoveTemp(Batch));
	}
	if (Batches.IsEmpty())
	{
		return;
	}

	if (bAnySegmentUsesWorldPositionOffset && bCanApplyWorldPositionOffset)
	{
		FRayTracingDynamicGeometryUpdateParams Deform;
		Deform.Geometry = Geometry;
		Deform.Buffer = MeshObject->GetRayTracingDynamicVertexBuffer();
		Deform.MeshBatchesView = Batches;
		Deform.NumVertices = LODData.GetNumVertices();
		Deform.VertexBufferSize = Deform.NumVertices * static_cast<uint32>(sizeof(FVector3f));
		Deform.NumTriangles = Geometry->GetInitializer().TotalPrimitiveCount;
		Deform.bUsingIndirectDraw = false;
		Deform.bApplyWorldPositionOffset = true;
		Collector.AddRayTracingGeometryUpdate(BuildViewIndex, MoveTemp(Deform));
	}
	else if (Geometry->GetRequiresUpdate() || !Geometry->IsValid() || Geometry->IsEvicted())
	{
		// Skinning already wrote the vertices; only the acceleration structure is stale.
		FRayTracingDynamicGeometryUpdateParams Rebuild;
		Rebuild.Geometry = Geometry;
		Collector.AddRayTracingGeometryUpdate(BuildViewIndex, MoveTemp(Rebuild));
	}

	FRayTracingInstance Instance;
	Instance.Geometry = Geometry;
	Instance.MaterialsView = Batches;
	Instance.NumTransforms = 1;
	TArray<int32, TInlineAllocator<4>> VisibleViews;
	for (int32 ViewIndex = 0; ViewIndex < FMath::Min(Views.Num(), 32); ++ViewIndex)
	{
		if ((VisibilityMap & (1u << ViewIndex)) != 0)
		{
			VisibleViews.Add(ViewIndex);
		}
	}
	// Every visible view gets the instance; the last one takes it over.
	for (int32 Position = 0; Position < VisibleViews.Num(); ++Position)
	{
		if (Position + 1 < VisibleViews.Num())
		{
			Collector.AddRayTracingInstance(VisibleViews[Position], Instance);
		}
		else
		{
			Collector.AddRayTracingInstance(VisibleViews[Position], MoveTemp(Instance));
		}
	}
}

#endif

void FlilToonSkeletalMeshSceneProxy::UpdateCompiledMaterial_RenderThread(
	const int32 MaterialIndex,
	TSharedPtr<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe>&& CompiledMaterial)
{
	check(IsInRenderingThread());
	if (!lilToonMaterials.IsValidIndex(MaterialIndex) || !CompiledMaterial)
	{
		return;
	}

	FlilToonSceneProxyMaterialData& MaterialData = lilToonMaterials[MaterialIndex];
	if (MaterialData.MaterialIndex == MaterialIndex)
	{
		MaterialData.CompiledMaterial = MoveTemp(CompiledMaterial);
	}
}

const FlilToonSceneProxyMaterialData* FlilToonSkeletalMeshSceneProxy::FindlilToonMaterial(
	const FMeshBatch& MeshBatch) const
{
	if (!bDedicatedPassEnabled)
	{
		return nullptr;
	}
#if WITH_EDITOR
	// The selection outline batch is the engine's to draw.
	if (SelectionOutlineMaterialRenderProxy &&
		MeshBatch.MaterialRenderProxy == SelectionOutlineMaterialRenderProxy)
	{
		return nullptr;
	}
#endif
	// Slot identity is authoritative. Multiple skeletal slots can share one UE
	// render proxy while carrying distinct per-component dynamic snapshots. UE's
	// dynamic skeletal raster batches leave LODIndex at INDEX_NONE, although the
	// section SegmentIndex is valid. Resolve that batch against the mesh object's
	// current LOD directly; static and ray-tracing batches carry an explicit LOD.
	const int32 MaterialLODIndex = LODSections.IsValidIndex(MeshBatch.LODIndex)
		? MeshBatch.LODIndex
		: MeshObject
			? MeshObject->GetLOD()
			: INDEX_NONE;
	int32 AdditionalPassIndex = INDEX_NONE;
	const int32 BatchUserIndex = MeshBatch.Elements.Num() > 0
		? MeshBatch.Elements[0].UserIndex
		: INDEX_NONE;
	if (lilToon::AdditionalMaterialDraw::Internal::TryGetPassIndexFromMeshBatchUserIndex(
			BatchUserIndex,
			AdditionalPassIndex))
	{
		if (!AdditionalMaterialPasses.IsValidIndex(AdditionalPassIndex) ||
			MaterialLODIndex == INDEX_NONE)
		{
			return nullptr;
		}
		const FAdditionalMaterialPass& AdditionalPass =
			AdditionalMaterialPasses[AdditionalPassIndex];
		for (const FAdditionalMaterialPassSection& Target : AdditionalPass.Sections)
		{
			if (Target.LODIndex == MaterialLODIndex &&
				Target.SectionIndex == MeshBatch.SegmentIndex)
			{
				return &AdditionalPass.lilToonMaterial;
			}
		}
		return nullptr;
	}
	if (MeshBatch.bOverlayMaterial)
	{
		return nullptr;
	}
	if (LODSections.IsValidIndex(MaterialLODIndex))
	{
		const FLODSectionElements& LODSection = LODSections[MaterialLODIndex];
		if (LODSection.SectionElements.IsValidIndex(MeshBatch.SegmentIndex))
		{
			const int32 UseMaterialIndex = LODSection.SectionElements[MeshBatch.SegmentIndex].UseMaterialIndex;
			if (lilToonMaterials.IsValidIndex(UseMaterialIndex))
			{
				const FlilToonSceneProxyMaterialData& MaterialData = lilToonMaterials[UseMaterialIndex];
				if (MaterialData.MaterialIndex == UseMaterialIndex)
				{
					return &MaterialData;
				}
			}
		}
	}

	return nullptr;
}
