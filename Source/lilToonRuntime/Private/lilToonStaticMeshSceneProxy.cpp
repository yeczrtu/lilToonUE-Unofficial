#include "lilToonStaticMeshSceneProxy.h"
#include "lilToonUnityMeshImportData.h"
#include "lilToonPlatformSupport.h"

#include "lilToonAdditionalMaterialDrawBindingInternal.h"
#include "lilToonAdditionalMaterialDrawSceneProxyInternal.h"
#include "lilToonMaterialStreaming.h"

#include "Engine/StaticMesh.h"
#include "MaterialDomain.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialRenderProxy.h"
#include "MeshBatch.h"
#include "SceneInterface.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "StaticMeshResources.h"
#include "lilToonMaterialInstance.h"
#include "lilToonStaticMeshComponent.h"

FlilToonStaticMeshSceneProxy::FlilToonStaticMeshSceneProxy(
	const UlilToonStaticMeshComponent* Component)
	: FStaticMeshSceneProxy(
		const_cast<UlilToonStaticMeshComponent*>(Component),
		false)
	, StaticMeshAsset(Component ? Component->GetStaticMesh() : nullptr)
	, bCastlilToonSceneShadow(Component && Component->CastShadow)
{
	check(Component);
#if WITH_EDITOR
	TArray<UMaterialInterface*> VerifiedMaterials;
	Component->GetUsedMaterials(VerifiedMaterials, true);
#endif
	UnityLightingInput = Component->GetUnityLightingInput();
	UnityReflectionInput = FlilToonUnityReflectionSnapshot::Create(Component->GetUnityReflectionInput());
	UnityObjectAxes = lilToon::UnityMesh::GetUnityObjectAxes(StaticMeshAsset);
	const int32 NumMaterials = Component->GetNumMaterials();
	lilToonMaterials.SetNum(NumMaterials);
	DedicatedTextures.SetNum(NumMaterials);
	for (int32 MaterialIndex = 0; MaterialIndex < NumMaterials; ++MaterialIndex)
	{
		UMaterialInterface* BatchMaterial = Component->GetMaterial(MaterialIndex);
		UMaterialInterface* SourceMaterial =
			Component->lilToonPreviewSourceMaterials.IsValidIndex(MaterialIndex) &&
				Component->lilToonPreviewSourceMaterials[MaterialIndex]
				? Component->lilToonPreviewSourceMaterials[MaterialIndex].Get()
				: BatchMaterial;
		const UlilToonMaterialInstance* lilToonMaterial =
			UlilToonMaterialInstance::FindlilToonMaterial(SourceMaterial);
		FlilToonSceneProxyMaterialData& MaterialData = lilToonMaterials[MaterialIndex];
		MaterialData.MaterialIndex = MaterialIndex;
		if (!lilToonMaterial)
		{
			bHasStandardMaterial = true;
			continue;
		}
		MaterialData.MaterialRenderProxy = BatchMaterial
			? BatchMaterial->GetRenderProxy()
			: nullptr;
		MaterialData.CompiledMaterial = lilToonMaterial->GetCompiledMaterialSnapshot();
		DedicatedTextures[MaterialIndex] = lilToon::MaterialStreaming::Internal::CaptureDefinitionTextures(
			lilToonMaterial->GetMaterialDefinitionRef());
		bDedicatedPassEnabled |=
			MaterialData.CompiledMaterial->GetDescriptor().RequiresDedicatedStaticRaster();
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
		for (UMaterialInterface* Material :
			 lilToon::AdditionalMaterialDraw::Internal::GetEffectiveMaterials(Binding))
		{
			if (!Material)
			{
				// A null additional material is not drawn.
				continue;
			}
			const UlilToonMaterialInstance* lilToonMaterial =
				UlilToonMaterialInstance::FindlilToonMaterial(Material);
			bHasStandardMaterial |= lilToonMaterial == nullptr;
			bDedicatedPassEnabled |= lilToonMaterial &&
				lilToonMaterial->GetCompiledMaterialSnapshot()->GetDescriptor().RequiresDedicatedStaticRaster();
		}
	}
	const EShaderPlatform ShaderPlatform = GetScene().GetShaderPlatform();
	bDedicatedPassEnabled &= lilToon::Platform::SupportsDedicatedRendering(ShaderPlatform);
#if WITH_EDITOR
	if (bDedicatedPassEnabled)
	{
		// The engine's hit proxy and selection outline passes only take batches that are
		// also offered to the base pass, which must not draw a lilToon slot. A hit proxy
		// view has no base pass, so its batch is opaque: the slot can be clicked whatever
		// blend mode its UE material has. In the other views a translucent material keeps
		// the outline batch out of the opaque base pass, and one of the deferred decal
		// domain out of the translucency passes. The outline pass draws it with the
		// default surface material.
		if (UMaterial* SurfaceMaterial = UMaterial::GetDefaultMaterial(MD_Surface))
		{
			HitProxyMaterialRenderProxy = SurfaceMaterial->GetRenderProxy();
			VerifiedMaterials.AddUnique(SurfaceMaterial);
		}
		UMaterial* DecalMaterial = UMaterial::GetDefaultMaterial(MD_DeferredDecal);
		if (DecalMaterial && IsTranslucentBlendMode(DecalMaterial->GetBlendMode()))
		{
			SelectionOutlineMaterialRenderProxy = DecalMaterial->GetRenderProxy();
			VerifiedMaterials.AddUnique(DecalMaterial);
		}
	}
#endif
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
		const TArray<TObjectPtr<UMaterialInterface>>& Materials =
			lilToon::AdditionalMaterialDraw::Internal::GetEffectiveMaterials(Binding);
		for (int32 MaterialIndex = 0; MaterialIndex < Materials.Num(); ++MaterialIndex)
		{
			UMaterialInterface* Material =
				Component->GetAdditionalMaterialForRendering(BindingIndex, MaterialIndex);
			const UlilToonMaterialInstance* SourceLilToonMaterial =
				UlilToonMaterialInstance::FindlilToonMaterial(Material);
			// Unity skips a None or missing additional material; the element keeps its index.
			if (!Material)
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
			bool bRequiresStaticLighting = false;
			bool bSectionsValid = true;
			for (const FlilToonAdditionalMaterialDrawSection& Target : Binding.Sections)
			{
				if (!RenderData ||
					!RenderData->LODResources.IsValidIndex(Target.LODIndex) ||
					!RenderData->LODResources[Target.LODIndex].Sections.IsValidIndex(Target.SectionIndex) ||
					RenderData->LODResources[Target.LODIndex].Sections[Target.SectionIndex].MaterialIndex !=
						Target.ExpectedMaterialSlotIndex ||
					!LODs.IsValidIndex(Target.LODIndex))
				{
					bSectionsValid = false;
					break;
				}
				const FLODInfo& TargetLOD = LODs[Target.LODIndex];
				bRequiresStaticLighting |=
					TargetLOD.GetLightMap() != nullptr || TargetLOD.GetShadowMap() != nullptr;
				Candidate.Sections.Add({
					Target.LODIndex,
					Target.SectionIndex,
					Target.ExpectedMaterialSlotIndex });
			}
			if (!bSectionsValid || Candidate.Sections.IsEmpty())
			{
				continue;
			}
			if ((!bDedicatedPassEnabled || !SourceLilToonMaterial) &&
				(!Material->CheckMaterialUsage_Concurrent(MATUSAGE_StaticMesh) ||
					(bRequiresStaticLighting &&
					 !Material->CheckMaterialUsage_Concurrent(MATUSAGE_StaticLighting))))
			{
				Material = UMaterial::GetDefaultMaterial(MD_Surface);
			}
			Candidate.Material = Material;
			Candidate.MaterialRenderProxy = Material ? Material->GetRenderProxy() : nullptr;
			if (!Candidate.MaterialRenderProxy)
			{
				continue;
			}
			if (SourceLilToonMaterial)
			{
				Candidate.DedicatedTextures = lilToon::MaterialStreaming::Internal::CaptureDefinitionTextures(
					SourceLilToonMaterial->GetMaterialDefinitionRef());
				Candidate.lilToonMaterial.MaterialRenderProxy =
					Candidate.MaterialRenderProxy;
				Candidate.lilToonMaterial.CompiledMaterial =
					SourceLilToonMaterial->GetCompiledMaterialSnapshot();
			}

			const FMaterialRelevance Relevance =
				Material->GetRelevance_Concurrent(ShaderPlatform);
			MaterialRelevance |= Relevance;
			CombinedMaterialRelevance |= Relevance;
			bOpaqueOrMasked |= Relevance.bOpaque;
			MaxWPOExtent = FMath::Max(
				MaxWPOExtent,
				Material->GetMaxWorldPositionOffsetDisplacement());
			bAnyMaterialHasWorldPositionOffset |=
				Material->IsUsingWorldPositionOffset_Concurrent(ShaderPlatform);
			bAnyMaterialHasPixelAnimation |= Material->HasPixelAnimation();
			bAnyMaterialUsesTemporalResponsiveness |=
				Material->IsUsingTemporalResponsiveness_Concurrent(ShaderPlatform);
			bAnyMaterialUsesMotionVectorWorldOffset |=
				Material->IsUsingMotionVectorWorldOffset_Concurrent(ShaderPlatform);
			bGoodCandidateForCachedShadowmap &=
				!Relevance.bUsesWorldPositionOffset && !Relevance.bUsesDisplacement;
#if WITH_EDITOR
			VerifiedMaterials.AddUnique(Material);
#endif
			AdditionalMaterialPasses.Add(MoveTemp(Candidate));
		}
	}

	TArray<uint64> BaseDynamicBatchUpperBoundsByLod;
	TArray<uint64> AdditionalDynamicBatchCountsByLod;
	if (RenderData)
	{
		BaseDynamicBatchUpperBoundsByLod.SetNumZeroed(RenderData->LODResources.Num());
		AdditionalDynamicBatchCountsByLod.SetNumZeroed(RenderData->LODResources.Num());
		const uint64 BaseBatchCount = static_cast<uint64>(FMath::Max(GetNumMeshBatches(), 0));
		for (int32 LODIndex = 0; LODIndex < RenderData->LODResources.Num(); ++LODIndex)
		{
			BaseDynamicBatchUpperBoundsByLod[LODIndex] =
				static_cast<uint64>(RenderData->LODResources[LODIndex].Sections.Num()) *
				BaseBatchCount;
#if WITH_EDITOR
			if (bDedicatedPassEnabled)
			{
				// Room for the selection outline batch of each base batch.
				BaseDynamicBatchUpperBoundsByLod[LODIndex] *= 2;
			}
#endif
		}
	}
	for (int32 PassOrdinal = 0; PassOrdinal < AdditionalMaterialPasses.Num();)
	{
		bool bFits = true;
		TArray<uint64, TInlineAllocator<4>> CandidateCounts;
		CandidateCounts.SetNumZeroed(BaseDynamicBatchUpperBoundsByLod.Num());
		for (const FAdditionalMaterialPassSection& Target :
			 AdditionalMaterialPasses[PassOrdinal].Sections)
		{
			if (!RenderData || !RenderData->LODResources.IsValidIndex(Target.LODIndex))
			{
				bFits = false;
				break;
			}
			++CandidateCounts[Target.LODIndex];
			uint16 MeshId = 0;
			bFits &= lilToon::AdditionalMaterialDraw::Internal::TryMakeStaticMeshId(
				RenderData->LODResources[Target.LODIndex].Sections.Num(),
				Target.SectionIndex,
				PassOrdinal,
				MeshId);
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
			AdditionalMaterialPasses.RemoveAt(PassOrdinal);
			continue;
		}
		for (int32 LODIndex = 0; LODIndex < CandidateCounts.Num(); ++LODIndex)
		{
			AdditionalDynamicBatchCountsByLod[LODIndex] += CandidateCounts[LODIndex];
		}
		++PassOrdinal;
	}
	for (int32 PassOrdinal = 0; PassOrdinal < AdditionalMaterialPasses.Num();)
	{
		FAdditionalMaterialPass& Pass = AdditionalMaterialPasses[PassOrdinal];
		if (!lilToon::AdditionalMaterialDraw::Internal::TryMakeMeshBatchUserIndex(
				PassOrdinal,
				Pass.MeshBatchUserIndex))
		{
			AdditionalMaterialPasses.RemoveAt(PassOrdinal);
			continue;
		}
		Pass.lilToonMaterial.MaterialIndex = NumMaterials + PassOrdinal;
		++PassOrdinal;
	}
#if WITH_EDITOR
	if (!AdditionalMaterialPasses.IsEmpty() || bDedicatedPassEnabled)
	{
		SetUsedMaterialForVerification(VerifiedMaterials);
	}
#endif
}

SIZE_T FlilToonStaticMeshSceneProxy::GetlilToonTypeHash()
{
	static size_t UniquePointer;
	return reinterpret_cast<size_t>(&UniquePointer);
}

SIZE_T FlilToonStaticMeshSceneProxy::GetTypeHash() const
{
	return GetlilToonTypeHash();
}

bool FlilToonStaticMeshSceneProxy::GetMeshElement(
	const int32 LODIndex,
	const int32 BatchIndex,
	const int32 SectionIndex,
	const uint8 InDepthPriorityGroup,
	const bool bUseSelectionOutline,
	const bool bAllowPreCulledIndices,
	FMeshBatch& OutMeshBatch) const
{
	if (!FStaticMeshSceneProxy::GetMeshElement(
			LODIndex,
			BatchIndex,
			SectionIndex,
			InDepthPriorityGroup,
			bUseSelectionOutline,
			bAllowPreCulledIndices,
			OutMeshBatch))
	{
		return false;
	}
	if (const FlilToonSceneProxyMaterialData* MaterialData =
		FindlilToonMaterial(OutMeshBatch))
	{
		OutMeshBatch.CastShadow &= EnumHasAnyFlags(
			MaterialData->CompiledMaterial->GetDescriptor().PassMask,
			ElilToonMaterialPassMask::SceneShadowDepth);
	}
	return true;
}

bool FlilToonStaticMeshSceneProxy::GetRayTracingMeshElement(
	const int32 LODIndex,
	const int32 BatchIndex,
	const int32 SectionIndex,
	const uint8 InDepthPriorityGroup,
	FMeshBatch& OutMeshBatch) const
{
	if (!FStaticMeshSceneProxy::GetRayTracingMeshElement(
			LODIndex,
			BatchIndex,
			SectionIndex,
			InDepthPriorityGroup,
			OutMeshBatch))
	{
		return false;
	}
	const FlilToonSceneProxyMaterialData* MaterialData =
		FindlilToonMaterial(OutMeshBatch);
	if (!MaterialData)
	{
		return true;
	}

	const FlilToonCompiledMaterialDescriptor& Descriptor =
		MaterialData->CompiledMaterial->GetDescriptor();
	const bool bCommonCaster =
		!Descriptor.bInvisible && !Descriptor.bAsOverlay &&
		EnumHasAnyFlags(
			Descriptor.PassMask,
			ElilToonMaterialPassMask::SceneShadowDepth);
	bool bRayTracedShadowEligible = bCommonCaster;
	if (Descriptor.bUsesFur)
	{
		const EBlendMode MaterialBlendMode = LODs.IsValidIndex(LODIndex) &&
			LODs[LODIndex].Sections.IsValidIndex(SectionIndex) &&
			LODs[LODIndex].Sections[SectionIndex].Material
				? LODs[LODIndex].Sections[SectionIndex].Material->GetBlendMode()
				: BLEND_MAX;
		bRayTracedShadowEligible =
			bCommonCaster &&
			Descriptor.BlendMode == ElilToonBlendMode::FurCutout &&
			MaterialBlendMode == BLEND_Masked &&
			Descriptor.SupportsRayTracedSoftCutoutSilhouette();
	}
	OutMeshBatch.CastShadow &= bRayTracedShadowEligible;
#if RHI_RAYTRACING
	OutMeshBatch.CastRayTracedShadow &= bRayTracedShadowEligible;
#endif
	return true;
}

void FlilToonStaticMeshSceneProxy::DrawStaticElements(FStaticPrimitiveDrawInterface* PDI)
{
	if (bDedicatedPassEnabled)
	{
		return;
	}
	FStaticMeshSceneProxy::DrawStaticElements(PDI);
	if (!PDI || AdditionalMaterialPasses.IsEmpty() || !RenderData || HasViewDependentDPG())
	{
		return;
	}
	PDI->SetHitProxy(nullptr);
	int32 TargetCount = 0;
	for (const FAdditionalMaterialPass& Pass : AdditionalMaterialPasses)
	{
		TargetCount += Pass.Sections.Num();
	}
	PDI->ReserveMemoryForMeshes(TargetCount);
	const ESceneDepthPriorityGroup PrimitiveDPG = GetStaticDepthPriorityGroup();
	auto EmitLOD = [this, PDI, PrimitiveDPG](const int32 LODIndex, const float ScreenSize)
	{
		if (!RenderData->LODResources.IsValidIndex(LODIndex))
		{
			return;
		}
		const int32 NumSections = RenderData->LODResources[LODIndex].Sections.Num();
		for (int32 PassOrdinal = 0; PassOrdinal < AdditionalMaterialPasses.Num(); ++PassOrdinal)
		{
			const FAdditionalMaterialPass& Pass = AdditionalMaterialPasses[PassOrdinal];
			for (const FAdditionalMaterialPassSection& Target : Pass.Sections)
			{
				if (Target.LODIndex != LODIndex)
				{
					continue;
				}
				FMeshBatch MeshBatch;
				if (!BuildAdditionalMaterialPassMeshBatch(
						LODIndex, Target.SectionIndex, Pass, MeshBatch))
				{
					continue;
				}
				uint16 MeshId = 0;
				if (!ensure(lilToon::AdditionalMaterialDraw::Internal::TryMakeStaticMeshId(
					NumSections, Target.SectionIndex, PassOrdinal, MeshId)))
				{
					continue;
				}
				MeshBatch.MeshIdInPrimitive = MeshId;
				MeshBatch.DepthPriorityGroup = PrimitiveDPG;
				PDI->DrawMesh(MeshBatch, ScreenSize);
			}
		}
	};
	const int32 NumLODs = RenderData->LODResources.Num();
	if (ForcedLodModel > 0)
	{
		EmitLOD(FMath::Clamp(ForcedLodModel, ClampedMinLOD + 1, NumLODs) - 1, FLT_MAX);
		return;
	}
	for (int32 LODIndex = ClampedMinLOD; LODIndex < NumLODs; ++LODIndex)
	{
		EmitLOD(LODIndex, GetScreenSize(LODIndex));
	}
}

FPrimitiveViewRelevance FlilToonStaticMeshSceneProxy::GetViewRelevance(
	const FSceneView* View) const
{
	FPrimitiveViewRelevance Result = FStaticMeshSceneProxy::GetViewRelevance(View);
	if (bDedicatedPassEnabled)
	{
		const bool bRenderingHitProxies =
			View && View->Family && View->Family->EngineShowFlags.HitProxies;
		Result.bStaticRelevance = false;
		Result.bDynamicRelevance = true;
		Result.bRenderInMainPass = bHasStandardMaterial || bRenderingHitProxies;
		Result.bRenderInDepthPass = bHasStandardMaterial;
		Result.bVelocityRelevance = false;
	}
	return Result;
}

void FlilToonStaticMeshSceneProxy::GetStreamableRenderAssetInfo(
	const FBoxSphereBounds& InPrimitiveBounds,
	TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamableRenderAssets) const
{
	FStaticMeshSceneProxy::GetStreamableRenderAssetInfo(
		InPrimitiveBounds,
		OutStreamableRenderAssets);
	if (!StaticMeshAsset)
	{
		return;
	}
	if (bDedicatedPassEnabled)
	{
		for (int32 MaterialIndex = 0; MaterialIndex < DedicatedTextures.Num(); ++MaterialIndex)
		{
			static const FMeshUVChannelInfo FallbackUVChannelData(1.0f);
			const FMeshUVChannelInfo* UVChannelData = StaticMeshAsset->GetUVChannelData(MaterialIndex);
			lilToon::MaterialStreaming::Internal::AppendDefinitionStreamingInfo(
				DedicatedTextures[MaterialIndex], InPrimitiveBounds,
				UVChannelData ? *UVChannelData : FallbackUVChannelData, OutStreamableRenderAssets);
		}
	}
	const EMaterialQualityLevel::Type QualityLevel =
		GetCurrentMaterialQualityLevelChecked();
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
				StaticMeshAsset->GetUVChannelData(Target.ExpectedMaterialSlotIndex);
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
			if (bDedicatedPassEnabled)
			{
				lilToon::MaterialStreaming::Internal::AppendDefinitionStreamingInfo(
					Pass.DedicatedTextures, InPrimitiveBounds, *UVChannelData, OutStreamableRenderAssets);
			}
		}
	}
}

void FlilToonStaticMeshSceneProxy::GetDynamicMeshElements(
	const TArray<const FSceneView*>& Views,
	const FSceneViewFamily& ViewFamily,
	const uint32 VisibilityMap,
	FMeshElementCollector& Collector) const
{
	const FEngineShowFlags& ViewFamilyShowFlags = ViewFamily.EngineShowFlags;
	const bool bUseParentDynamicPath =
		IsRichView(ViewFamily) || HasViewDependentDPG() ||
		ViewFamilyShowFlags.Collision || ViewFamilyShowFlags.Bounds ||
		ViewFamilyShowFlags.VisualizeInstanceUpdates ||
		(HasStaticLighting() && !HasValidSettingsForStaticLighting());
	if (!bDedicatedPassEnabled || bUseParentDynamicPath)
	{
		FStaticMeshSceneProxy::GetDynamicMeshElements(
			Views,
			ViewFamily,
			VisibilityMap,
			Collector);
	}
	if (!RenderData || (!bDedicatedPassEnabled && AdditionalMaterialPasses.IsEmpty()))
	{
		return;
	}
	for (int32 ViewIndex = 0; ViewIndex < FMath::Min(Views.Num(), 32); ++ViewIndex)
	{
		const FSceneView* View = Views[ViewIndex];
		if (!View || !View->Family || (VisibilityMap & (1u << ViewIndex)) == 0 || (!IsShown(View) && !(View->GetDynamicMeshElementsShadowCullFrustum() && IsShadowCast(View))))
		{
			continue;
		}
		const FEngineShowFlags& ShowFlags = View->Family->EngineShowFlags;
		bool bDrawSimpleCollision = false;
		bool bDrawComplexCollision = false;
		if (!ShowFlags.StaticMeshes || !ShowFlags.Materials || ShowFlags.Wireframe ||
			IsCollisionView(ShowFlags, bDrawSimpleCollision, bDrawComplexCollision))
		{
			continue;
		}
		const FLODMask LODMask = GetLODMask(View);
		if (bDedicatedPassEnabled && !bUseParentDynamicPath)
		{
			for (int32 LODIndex = ClampedMinLOD;
				 LODIndex < RenderData->LODResources.Num();
				 ++LODIndex)
			{
				if (!LODMask.ContainsLOD(LODIndex) || !LODs.IsValidIndex(LODIndex))
				{
					continue;
				}
				const FStaticMeshLODResources& LOD = RenderData->LODResources[LODIndex];
				for (int32 SectionIndex = 0; SectionIndex < LOD.Sections.Num(); ++SectionIndex)
				{
					for (int32 BatchIndex = 0; BatchIndex < GetNumMeshBatches(); ++BatchIndex)
					{
						FMeshBatch& MeshBatch = Collector.AllocateMesh();
						if (!GetMeshElement(
								LODIndex,
								BatchIndex,
								SectionIndex,
								GetStaticDepthPriorityGroup(),
								IsSelected(),
								true,
								MeshBatch))
						{
							continue;
						}
#if WITH_EDITOR
						if (GIsEditor)
						{
							const HHitProxy* SectionHitProxy =
								LODs[LODIndex].Sections[SectionIndex].HitProxy;
							MeshBatch.BatchHitProxyId =
								SectionHitProxy ? SectionHitProxy->Id : FHitProxyId();
						}
#endif
						if (const FlilToonSceneProxyMaterialData* MaterialData =
							FindlilToonMaterial(MeshBatch))
						{
							MeshBatch.bUseForMaterial = false;
							MeshBatch.bUseForDepthPass = false;
							MeshBatch.bUseAsOccluder = false;
							MeshBatch.bRenderToVirtualTexture = false;
							MeshBatch.bUseForLumenSurfaceCacheCapture = false;
							MeshBatch.bCanApplyViewModeOverrides = false;
#if WITH_EDITOR
							// Nothing but the hit proxy pass draws a hit proxy view.
							if (ShowFlags.HitProxies &&
								!MakeEditorStandInMeshBatch(
									*MaterialData, HitProxyMaterialRenderProxy, MeshBatch))
							{
								continue;
							}
#endif
						}
						Collector.AddMesh(ViewIndex, MeshBatch);
					}
				}
			}
		}
		if (ShowFlags.HitProxies)
		{
			continue;
		}
		for (const FAdditionalMaterialPass& Pass : AdditionalMaterialPasses)
		{
			for (const FAdditionalMaterialPassSection& Target : Pass.Sections)
			{
				if (Target.LODIndex < ClampedMinLOD ||
					!LODMask.ContainsLOD(Target.LODIndex) ||
					!RenderData->LODResources.IsValidIndex(Target.LODIndex))
				{
					continue;
				}
				const FStaticMeshLODResources& LOD = RenderData->LODResources[Target.LODIndex];
				if (!LOD.Sections.IsValidIndex(Target.SectionIndex) ||
					LOD.Sections[Target.SectionIndex].MaterialIndex !=
						Target.ExpectedMaterialSlotIndex)
				{
					continue;
				}
				FMeshBatch& MeshBatch = Collector.AllocateMesh();
				if (BuildAdditionalMaterialPassMeshBatch(
						Target.LODIndex, Target.SectionIndex, Pass, MeshBatch))
				{
					Collector.AddMesh(ViewIndex, MeshBatch);
				}
			}
		}
#if WITH_EDITOR
		// After every batch the dedicated renderer draws: their order within the primitive
		// is part of its transparent sort and must not depend on the editor selection.
		if (bDedicatedPassEnabled && !bUseParentDynamicPath &&
			!View->GetDynamicMeshElementsShadowCullFrustum())
		{
			AddSelectionOutlineMeshBatches(ViewIndex, LODMask, Collector);
		}
#endif
	}
}

#if WITH_EDITOR
bool FlilToonStaticMeshSceneProxy::MakeEditorStandInMeshBatch(
	const FlilToonSceneProxyMaterialData& MaterialData,
	const FMaterialRenderProxy* StandInMaterialRenderProxy,
	FMeshBatch& InOutMeshBatch) const
{
	// A slot whose lilToon material draws nothing has nothing to click or outline.
	if (!StandInMaterialRenderProxy || !InOutMeshBatch.MaterialRenderProxy ||
		MaterialData.CompiledMaterial->GetDescriptor().bInvisible)
	{
		return false;
	}
	// The stand-in is single sided, and it covers the whole section.
	InOutMeshBatch.bDisableBackfaceCulling |=
		InOutMeshBatch.MaterialRenderProxy
			->GetIncompleteMaterialWithFallback(GetScene().GetFeatureLevel())
			.IsTwoSided();
	InOutMeshBatch.MaterialRenderProxy = StandInMaterialRenderProxy;
	InOutMeshBatch.bUseForMaterial = true;
	InOutMeshBatch.bUseForDepthPass = false;
	InOutMeshBatch.bUseAsOccluder = false;
	InOutMeshBatch.bRenderToVirtualTexture = false;
	InOutMeshBatch.bUseForLumenSurfaceCacheCapture = false;
	InOutMeshBatch.bCanApplyViewModeOverrides = false;
	InOutMeshBatch.bOverlayMaterial = false;
	InOutMeshBatch.bDitheredLODTransition = false;
	InOutMeshBatch.CastShadow = false;
#if RHI_RAYTRACING
	InOutMeshBatch.CastRayTracedShadow = false;
#endif
	return true;
}

void FlilToonStaticMeshSceneProxy::AddSelectionOutlineMeshBatches(
	const int32 ViewIndex,
	const FLODMask& LODMask,
	FMeshElementCollector& Collector) const
{
	const bool bOutlineSelection =
		WantsEditorEffects() || (WantsSelectionOutline() && (IsSelected() || IsHovered()));
	if (!SelectionOutlineMaterialRenderProxy ||
		!(bOutlineSelection || IsEditingLevelInstanceChild()))
	{
		return;
	}
	for (int32 LODIndex = ClampedMinLOD; LODIndex < RenderData->LODResources.Num(); ++LODIndex)
	{
		if (!LODMask.ContainsLOD(LODIndex) || !LODs.IsValidIndex(LODIndex))
		{
			continue;
		}
		const int32 NumSections = RenderData->LODResources[LODIndex].Sections.Num();
		for (int32 SectionIndex = 0; SectionIndex < NumSections; ++SectionIndex)
		{
			for (int32 BatchIndex = 0; BatchIndex < GetNumMeshBatches(); ++BatchIndex)
			{
				FMeshBatch& MeshBatch = Collector.AllocateMesh();
				if (!GetMeshElement(
						LODIndex,
						BatchIndex,
						SectionIndex,
						GetStaticDepthPriorityGroup(),
						LODs[LODIndex].Sections[SectionIndex].bSelected,
						true,
						MeshBatch))
				{
					continue;
				}
				// The slots without a lilToon material are outlined through the batch
				// the engine's own passes draw.
				const FlilToonSceneProxyMaterialData* MaterialData =
					FindlilToonMaterial(MeshBatch);
				if (!MaterialData ||
					!MakeEditorStandInMeshBatch(
						*MaterialData, SelectionOutlineMaterialRenderProxy, MeshBatch))
				{
					continue;
				}
				MeshBatch.bSelectable = false;
				Collector.AddMesh(ViewIndex, MeshBatch);
			}
		}
	}
}
#endif

const FlilToonSceneProxyMaterialData* FlilToonStaticMeshSceneProxy::FindlilToonMaterial(
	const FMeshBatch& MeshBatch) const
{
	if (!bDedicatedPassEnabled || !LODs.IsValidIndex(MeshBatch.LODIndex))
	{
		return nullptr;
	}
#if WITH_EDITOR
	// The selection outline batch is the engine's to draw. The hit proxy stand-in is not
	// told apart here: the default surface material is also the engine's fallback for a
	// slot's own batch, and nothing but the hit proxy pass draws a hit proxy view.
	if (SelectionOutlineMaterialRenderProxy &&
		MeshBatch.MaterialRenderProxy == SelectionOutlineMaterialRenderProxy)
	{
		return nullptr;
	}
#endif

	int32 AdditionalPassIndex = INDEX_NONE;
	const int32 BatchUserIndex = MeshBatch.Elements.Num() > 0
		? MeshBatch.Elements[0].UserIndex
		: INDEX_NONE;
	if (lilToon::AdditionalMaterialDraw::Internal::TryGetPassIndexFromMeshBatchUserIndex(
			BatchUserIndex,
			AdditionalPassIndex))
	{
		if (!AdditionalMaterialPasses.IsValidIndex(AdditionalPassIndex))
		{
			return nullptr;
		}
		const FAdditionalMaterialPass& AdditionalPass =
			AdditionalMaterialPasses[AdditionalPassIndex];
		for (const FAdditionalMaterialPassSection& Target : AdditionalPass.Sections)
		{
			if (Target.LODIndex == MeshBatch.LODIndex &&
				Target.SectionIndex == MeshBatch.SegmentIndex)
			{
				return AdditionalPass.lilToonMaterial.CompiledMaterial
					? &AdditionalPass.lilToonMaterial
					: nullptr;
			}
		}
		return nullptr;
	}

	if (MeshBatch.bOverlayMaterial ||
		!LODs[MeshBatch.LODIndex].Sections.IsValidIndex(MeshBatch.SegmentIndex))
	{
		return nullptr;
	}
	const int32 MaterialIndex =
		LODs[MeshBatch.LODIndex].Sections[MeshBatch.SegmentIndex].MaterialIndex;
	return lilToonMaterials.IsValidIndex(MaterialIndex) &&
		lilToonMaterials[MaterialIndex].CompiledMaterial
			? &lilToonMaterials[MaterialIndex]
			: nullptr;
}

bool FlilToonStaticMeshSceneProxy::BuildAdditionalMaterialPassMeshBatch(
	const int32 LODIndex,
	const int32 SectionIndex,
	const FAdditionalMaterialPass& AdditionalPass,
	FMeshBatch& OutMeshBatch) const
{
	if (!RenderData || !AdditionalPass.MaterialRenderProxy ||
		!RenderData->LODResources.IsValidIndex(LODIndex) ||
		!RenderData->LODVertexFactories.IsValidIndex(LODIndex) ||
		!LODs.IsValidIndex(LODIndex) ||
		!RenderData->LODResources[LODIndex].Sections.IsValidIndex(SectionIndex) ||
		!LODs[LODIndex].Sections.IsValidIndex(SectionIndex))
	{
		return false;
	}
	const FStaticMeshLODResources& LOD = RenderData->LODResources[LODIndex];
	const FStaticMeshSection& Section = LOD.Sections[SectionIndex];
	// A painted vertex color stream that does not cover the section cannot be drawn.
	const FColorVertexBuffer* OverrideColors = LODs[LODIndex].OverrideColorVertexBuffer;
	if (OverrideColors && Section.MaxVertexIndex >= OverrideColors->GetNumVertices())
	{
		return false;
	}

	// The engine describes the section's own draw: vertex streams, lightmap, LOD
	// screen sizes and editor preview filtering. The pass then draws its own material.
	if (!FStaticMeshSceneProxy::GetMeshElement(
			LODIndex,
			0,
			SectionIndex,
			GetStaticDepthPriorityGroup(),
			false,
			false,
			OutMeshBatch))
	{
		return false;
	}

	// The engine chose reversed indices and the dithered LOD transition from the
	// section's own material. The pass material decides both instead: the pass always
	// uses the forward index order, and the pass material's dither setting.
	if (SetMeshElementGeometrySource(
			Section,
			LOD.IndexBuffer,
			LOD.AdditionalIndexBuffers,
			OutMeshBatch.VertexFactory,
			false,
			false,
			OutMeshBatch) == 0)
	{
		return false;
	}
	OutMeshBatch.ReverseCulling = IsReversedCullingNeeded(false);
	const FMaterial& PassMaterial =
		AdditionalPass.MaterialRenderProxy->GetIncompleteMaterialWithFallback(
			GetScene().GetFeatureLevel());
	SetMeshElementScreenSize(
		LODIndex,
		!IsMovable() && PassMaterial.IsDitheredLODTransition(),
		OutMeshBatch);

	OutMeshBatch.MaterialRenderProxy = AdditionalPass.MaterialRenderProxy;
	OutMeshBatch.CastShadow = AdditionalPass.bCastRasterShadow && OutMeshBatch.CastShadow;
#if RHI_RAYTRACING
	OutMeshBatch.CastRayTracedShadow = false;
#endif
	// An extra surface only: no selection, overlay, virtual texture or Lumen card
	// contribution.
	OutMeshBatch.bSelectable = false;
	OutMeshBatch.bUseSelectionOutline = false;
	OutMeshBatch.bOverlayMaterial = false;
	OutMeshBatch.bRenderToVirtualTexture = false;
	OutMeshBatch.bUseForLumenSurfaceCacheCapture = false;
	OutMeshBatch.bCanApplyViewModeOverrides = true;
	if (bDedicatedPassEnabled && AdditionalPass.lilToonMaterial.CompiledMaterial)
	{
		// The dedicated renderer draws it; the engine passes must not.
		OutMeshBatch.bUseForMaterial = false;
		OutMeshBatch.bUseForDepthPass = false;
		OutMeshBatch.bUseAsOccluder = false;
		OutMeshBatch.bCanApplyViewModeOverrides = false;
	}
	// Identifies the binding pass to the dedicated renderer.
	OutMeshBatch.Elements[0].UserIndex = AdditionalPass.MeshBatchUserIndex;
	return true;
}
