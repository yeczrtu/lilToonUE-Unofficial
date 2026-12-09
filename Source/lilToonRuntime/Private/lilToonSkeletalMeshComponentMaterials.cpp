#include "lilToonSkeletalMeshComponent.h"
#include "lilToonAudioLinkMaterialBindings.h"
#include "lilToonPlatformSupport.h"
#include "lilToonSkeletalMeshComponentInternal.h"
#include "Animation/AnimCurveTypes.h"
#include "Animation/AnimInstance.h"
#include "AnimationRuntime.h"
#include "BoneContainer.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/Texture2D.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/ScopeExit.h"
#include "PSOPrecache.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RenderingThread.h"
#include "SkeletalRenderPublic.h"
#include "lilToonCompiledMaterial.h"
#include "lilToonAdditionalMaterialDrawBindingInternal.h"
#include "lilToonComponentBounds.h"
#include "lilToonDynamicMaterial.h"
#include "lilToonMaterialInstance.h"
#include "lilToonMaterialStreaming.h"
#include "lilToonPreviewSupport.h"
#include "lilToonPSOPrecacheState.h"
#include "lilToonSkeletalMeshSceneProxy.h"

namespace lilToon::SkeletalMesh::Internal
{
bool UpdateMaterialStructuralSignature(
	const uint64 NewStructuralSignature,
	uint64& InOutCachedStructuralSignature)
{
	const bool bRequiresSceneProxyRecreation =
		InOutCachedStructuralSignature != NewStructuralSignature;
	InOutCachedStructuralSignature = NewStructuralSignature;
	return bRequiresSceneProxyRecreation;
}

void PreserveMaterialStructuralSignatureSlots(
	TArray<uint64>& InOutCachedStructuralSignatures,
	const int32 RequiredSlotCount)
{
	check(RequiredSlotCount >= 0);
	while (InOutCachedStructuralSignatures.Num() < RequiredSlotCount)
	{
		InOutCachedStructuralSignatures.Add(0);
	}
	if (InOutCachedStructuralSignatures.Num() > RequiredSlotCount)
	{
		InOutCachedStructuralSignatures.SetNum(
			RequiredSlotCount,
			EAllowShrinking::No);
	}
}

}

UlilToonDynamicMaterial* UlilToonSkeletalMeshComponent::CreateDynamicMaterialOverride(const int32 MaterialIndex)
{
	if (!lilToon::Platform::SupportsDedicatedRendering(GetWorld()))
	{
		// Unity state playback can attempt creation every frame. Report the
		// platform restriction once instead of flooding the device log.
		static bool bLoggedUnsupportedMobileOverride = false;
		if (!bLoggedUnsupportedMobileOverride)
		{
			bLoggedUnsupportedMobileOverride = true;
			UE_LOG(LoglilToonSkeletalMeshComponent, Warning,
				TEXT("%s: Dynamic Material Override is unavailable on the mobile UE Standard path. Use a standard material instance instead."), *GetPathName());
		}
		return nullptr;
	}
	// Preview quality must not change the authored dynamic-material API contract.
	if (GetRenderPath() != ElilToonRenderPath::DedicatedReference ||
		MaterialIndex < 0 || MaterialIndex >= GetNumMaterials())
	{
		return nullptr;
	}

	if (UlilToonDynamicMaterial* Existing = GetDynamicMaterialOverride(MaterialIndex))
	{
		return Existing;
	}

	UMaterialInterface* SourceMaterial = lilToonPreviewSourceMaterials.IsValidIndex(MaterialIndex)
		? lilToonPreviewSourceMaterials[MaterialIndex].Get()
		: GetMaterial(MaterialIndex);
	UlilToonMaterialInstance* Parent = Cast<UlilToonMaterialInstance>(SourceMaterial);
	if (!Parent)
	{
		return nullptr;
	}

	DynamicMaterialOverrides.SetNum(FMath::Max(DynamicMaterialOverrides.Num(), MaterialIndex + 1));
	if (UlilToonDynamicMaterial* StaleOverride = DynamicMaterialOverrides[MaterialIndex])
	{
		UnbindDynamicMaterialOverride(StaleOverride);
	}
	UlilToonDynamicMaterial* Override = NewObject<UlilToonDynamicMaterial>(this);
	Override->Initialize(Parent, GetSkinnedAsset(), GetMaterialSlotNameNoAllocation(MaterialIndex));
	DynamicMaterialOverrides[MaterialIndex] = Override;
	BindDynamicMaterialOverride(Override);
	InvalidateMaterialBoundsExpansion();
	SynchronizeSceneProxyMaterialOverride(MaterialIndex);
	RefreshClassicRasterProxyOverride();
	MarkRenderStateDirty();
	return Override;
}

UlilToonDynamicMaterial* UlilToonSkeletalMeshComponent::GetDynamicMaterialOverride(const int32 MaterialIndex) const
{
	const UMaterialInterface* SourceMaterial = lilToonPreviewSourceMaterials.IsValidIndex(MaterialIndex)
		? lilToonPreviewSourceMaterials[MaterialIndex].Get()
		: GetMaterial(MaterialIndex);
	return GetValidatedDynamicMaterialOverride(
		MaterialIndex,
		UlilToonMaterialInstance::FindlilToonMaterial(SourceMaterial));
}

bool UlilToonSkeletalMeshComponent::ClearDynamicMaterialOverride(const int32 MaterialIndex)
{
	UlilToonDynamicMaterial* Existing = DynamicMaterialOverrides.IsValidIndex(MaterialIndex)
		? DynamicMaterialOverrides[MaterialIndex].Get()
		: nullptr;
	if (!Existing)
	{
		return false;
	}

	UnbindDynamicMaterialOverride(Existing);
	DynamicMaterialOverrides[MaterialIndex] = nullptr;
	InvalidateMaterialBoundsExpansion();
	SynchronizeSceneProxyMaterialOverride(MaterialIndex);
	RefreshClassicRasterProxyOverride();
	UpdateBounds();
	MarkRenderStateDirty();
	return true;
}

UMaterialInterface* UlilToonSkeletalMeshComponent::GetSourceMaterialForState(const int32 MaterialIndex) const
{
	return lilToonPreviewSourceMaterials.IsValidIndex(MaterialIndex)
		? lilToonPreviewSourceMaterials[MaterialIndex].Get()
		: GetMaterial(MaterialIndex);
}

bool UlilToonSkeletalMeshComponent::RestoreDynamicMaterialOverride(
	const int32 MaterialIndex, UlilToonDynamicMaterial* DynamicMaterial)
{
	check(IsInGameThread());
	// A saved override may no longer belong to this mesh/slot after an external edit.
	// Never attach it to another component, parent material, or skinned asset.
	if (!IsValid(DynamicMaterial) || DynamicMaterial->GetOuter() != this ||
		MaterialIndex < 0 || MaterialIndex >= GetNumMaterials() ||
		DynamicMaterial->GetParent() != UlilToonMaterialInstance::FindlilToonMaterial(GetSourceMaterialForState(MaterialIndex)) ||
		DynamicMaterial->GetSourceSkinnedAsset() != GetSkinnedAsset() ||
		DynamicMaterial->GetSourceMaterialSlotName() != GetMaterialSlotNameNoAllocation(MaterialIndex))
	{
		return false;
	}
	if (GetDynamicMaterialOverride(MaterialIndex) == DynamicMaterial) { return true; }
	DynamicMaterialOverrides.SetNum(FMath::Max(DynamicMaterialOverrides.Num(), MaterialIndex + 1));
	UnbindDynamicMaterialOverride(DynamicMaterialOverrides[MaterialIndex]);
	DynamicMaterialOverrides[MaterialIndex] = DynamicMaterial;
	BindDynamicMaterialOverride(DynamicMaterial);
	InvalidateMaterialBoundsExpansion();
	SynchronizeSceneProxyMaterialOverride(MaterialIndex);
	RefreshClassicRasterProxyOverride();
	UpdateBounds();
	MarkRenderStateDirty();
	return true;
}

void UlilToonSkeletalMeshComponent::SetMaterial(int32 ElementIndex, UMaterialInterface* Material)
{
	if (!bApplyinglilToonPreviewMaterialOverride && ElementIndex >= 0)
	{
		ClearDynamicMaterialOverride(ElementIndex);
		if (lilToonPreviewSourceMaterials.Num() <= ElementIndex)
		{
			lilToonPreviewSourceMaterials.SetNum(ElementIndex + 1);
			lilToonPreviewMaterialInstances.SetNum(ElementIndex + 1);
		}

		UlilToonAudioLinkMaterialBindings::Unregister(this, lilToonPreviewMaterialInstances[ElementIndex]);
		lilToonPreviewSourceMaterials[ElementIndex] = Material;
		lilToonPreviewMaterialInstances[ElementIndex] = nullptr;
	}

	InvalidateMaterialBoundsExpansion();
	Super::SetMaterial(ElementIndex, Material);

	if (!bApplyinglilToonPreviewMaterialOverride)
	{
		RefreshlilToonPreviewMaterials();
		UpdatePreviewLightingFromScene(true);
		SynchronizeSceneProxyMaterialOverride(ElementIndex);
		RefreshClassicRasterProxyOverride();
		MarkRenderStateDirty();
	}
}

void UlilToonSkeletalMeshComponent::SetMaterialByName(FName MaterialSlotName, UMaterialInterface* Material)
{
	const int32 MaterialIndex = GetMaterialIndex(MaterialSlotName);
	if (MaterialIndex != INDEX_NONE)
	{
		SetMaterial(MaterialIndex, Material);
		return;
	}

	Super::SetMaterialByName(MaterialSlotName, Material);
}

void UlilToonSkeletalMeshComponent::GetUsedMaterials(
	TArray<UMaterialInterface*>& OutMaterials,
	const bool bGetDebugMaterials) const
{
	Super::GetUsedMaterials(OutMaterials, bGetDebugMaterials);
	if (UsesDedicatedlilToonRenderer())
	{
		for (int32 MaterialIndex = 0; MaterialIndex < GetNumMaterials(); ++MaterialIndex)
		{
			if (UMaterialInterface* Material = GetRayTracingMaterialOverride(MaterialIndex))
			{
				OutMaterials.AddUnique(Material);
			}
		}
	}
	for (int32 BindingIndex = 0;
		 BindingIndex < AdditionalMaterialDrawBindings.Num();
		 ++BindingIndex)
	{
		if (GetAdditionalMaterialBindingStatus(BindingIndex) !=
			ElilToonAdditionalMaterialBindingStatus::Resolved)
		{
			continue;
		}
		for (UMaterialInterface* Material :
			 lilToon::AdditionalMaterialDraw::Internal::GetEffectiveMaterials(
				 AdditionalMaterialDrawBindings[BindingIndex]))
		{
			// A null additional material is not drawn.
			if (Material)
			{
				OutMaterials.AddUnique(Material);
			}
		}
	}
}

void UlilToonSkeletalMeshComponent::GetUsedTextures(
	TArray<UTexture*>& OutTextures, const EMaterialQualityLevel::Type QualityLevel)
{
	Super::GetUsedTextures(OutTextures, QualityLevel);
	if (GetEffectiveRenderPath() != ElilToonRenderPath::DedicatedReference) { return; }
	const auto Append = [&OutTextures](const FlilToonMaterialDefinition& Definition)
	{
		for (const TWeakObjectPtr<UTexture>& Texture :
			lilToon::MaterialStreaming::Internal::CaptureDefinitionTextures(Definition).Textures)
		{
			if (UTexture* Asset = Texture.Get()) { OutTextures.AddUnique(Asset); }
		}
	};
	for (int32 MaterialIndex = 0; MaterialIndex < GetNumMaterials(); ++MaterialIndex)
	{
		const UlilToonMaterialInstance* Source = UlilToonMaterialInstance::FindlilToonMaterial(GetSourceMaterialForState(MaterialIndex));
		if (Source)
		{
			const UlilToonDynamicMaterial* Dynamic = GetValidatedDynamicMaterialOverride(MaterialIndex, Source);
			Append(Dynamic ? Dynamic->GetMaterialDefinitionRef() : Source->GetMaterialDefinitionRef());
		}
	}
	for (int32 BindingIndex = 0; BindingIndex < AdditionalMaterialDrawBindings.Num(); ++BindingIndex)
	{
		if (GetAdditionalMaterialBindingStatus(BindingIndex) != ElilToonAdditionalMaterialBindingStatus::Resolved) { continue; }
		for (UMaterialInterface* Material : lilToon::AdditionalMaterialDraw::Internal::GetEffectiveMaterials(AdditionalMaterialDrawBindings[BindingIndex]))
		{
			if (const UlilToonMaterialInstance* Source = UlilToonMaterialInstance::FindlilToonMaterial(Material))
			{
				Append(Source->GetMaterialDefinitionRef());
			}
		}
	}
}

void UlilToonSkeletalMeshComponent::GetStreamingRenderAssetInfo(
	FStreamingTextureLevelContext& LevelContext,
	TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamingRenderAssets) const
{
	Super::GetStreamingRenderAssetInfo(LevelContext, OutStreamingRenderAssets);
	if (GetEffectiveRenderPath() != ElilToonRenderPath::DedicatedReference || !GetSkinnedAsset()) { return; }
	const auto Append = [this, &OutStreamingRenderAssets](const FlilToonMaterialDefinition& Definition, const int32 SlotIndex)
	{
		static const FMeshUVChannelInfo FallbackUVChannelData(1.0f);
		const FMeshUVChannelInfo* UVChannelData = GetSkinnedAsset()->GetUVChannelData(SlotIndex);
		lilToon::MaterialStreaming::Internal::AppendDefinitionStreamingInfo(
			lilToon::MaterialStreaming::Internal::CaptureDefinitionTextures(Definition), Bounds,
			UVChannelData ? *UVChannelData : FallbackUVChannelData, OutStreamingRenderAssets, StreamingDistanceMultiplier);
	};
	for (int32 MaterialIndex = 0; MaterialIndex < GetNumMaterials(); ++MaterialIndex)
	{
		const UlilToonMaterialInstance* Source = UlilToonMaterialInstance::FindlilToonMaterial(GetSourceMaterialForState(MaterialIndex));
		if (Source)
		{
			const UlilToonDynamicMaterial* Dynamic = GetValidatedDynamicMaterialOverride(MaterialIndex, Source);
			Append(Dynamic ? Dynamic->GetMaterialDefinitionRef() : Source->GetMaterialDefinitionRef(), MaterialIndex);
		}
	}
	for (int32 BindingIndex = 0; BindingIndex < AdditionalMaterialDrawBindings.Num(); ++BindingIndex)
	{
		if (GetAdditionalMaterialBindingStatus(BindingIndex) != ElilToonAdditionalMaterialBindingStatus::Resolved) { continue; }
		const FlilToonAdditionalMaterialDrawBinding& Binding = AdditionalMaterialDrawBindings[BindingIndex];
		TSet<int32> Slots;
		for (const FlilToonAdditionalMaterialDrawSection& Section : Binding.Sections) { Slots.Add(Section.ExpectedMaterialSlotIndex); }
		for (UMaterialInterface* Material : lilToon::AdditionalMaterialDraw::Internal::GetEffectiveMaterials(Binding))
		{
			if (const UlilToonMaterialInstance* Source = UlilToonMaterialInstance::FindlilToonMaterial(Material))
			{
				for (const int32 SlotIndex : Slots) { Append(Source->GetMaterialDefinitionRef(), SlotIndex); }
			}
		}
	}
}

FMaterialRelevance UlilToonSkeletalMeshComponent::GetMaterialRelevance(
	const EShaderPlatform InShaderPlatform) const
{
	FMaterialRelevance Result = Super::GetMaterialRelevance(InShaderPlatform);
	if (!lilToon::Platform::SupportsDedicatedRendering(InShaderPlatform))
	{
		return Result;
	}
	if (GetEffectiveRenderPath() == ElilToonRenderPath::DedicatedReference)
	{
		Result = FMaterialRelevance();
		for (int32 MaterialIndex = 0; MaterialIndex < GetNumMaterials(); ++MaterialIndex)
		{
			UMaterialInterface* Material = GetRayTracingMaterialOverride(MaterialIndex);
			if (!Material) { Material = GetMaterial(MaterialIndex); }
			if (Material) { Result |= Material->GetRelevance_Concurrent(InShaderPlatform); }
		}
		if (UMaterialInterface* Overlay = GetOverlayMaterial())
		{
			Result |= Overlay->GetRelevance_Concurrent(InShaderPlatform);
		}
		TArray<TObjectPtr<UMaterialInterface>> SlotOverlays;
		GetMaterialSlotsOverlayMaterial(SlotOverlays);
		for (UMaterialInterface* Overlay : SlotOverlays)
		{
			if (Overlay) Result |= Overlay->GetRelevance_Concurrent(InShaderPlatform);
		}
	}
	for (int32 BindingIndex = 0;
		 BindingIndex < AdditionalMaterialDrawBindings.Num();
		 ++BindingIndex)
	{
		if (GetAdditionalMaterialBindingStatus(BindingIndex) !=
			ElilToonAdditionalMaterialBindingStatus::Resolved)
		{
			continue;
		}
		for (UMaterialInterface* Material :
			 lilToon::AdditionalMaterialDraw::Internal::GetEffectiveMaterials(
				 AdditionalMaterialDrawBindings[BindingIndex]))
		{
			if (Material)
			{
				Result |= Material->GetRelevance_Concurrent(InShaderPlatform);
			}
		}
	}
	return Result;
}

TSharedPtr<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe>
UlilToonSkeletalMeshComponent::GetCompiledMaterialSnapshotForSlot(const int32 MaterialIndex) const
{
	if (MaterialIndex < 0 || MaterialIndex >= GetNumMaterials())
	{
		return nullptr;
	}

	const UMaterialInterface* SourceMaterial = lilToonPreviewSourceMaterials.IsValidIndex(MaterialIndex)
		? lilToonPreviewSourceMaterials[MaterialIndex].Get()
		: GetMaterial(MaterialIndex);
	if (!SourceMaterial)
	{
		SourceMaterial = GetMaterial(MaterialIndex);
	}
	const UlilToonMaterialInstance* Parent =
		UlilToonMaterialInstance::FindlilToonMaterial(SourceMaterial);
	if (const UlilToonDynamicMaterial* DynamicMaterial =
		GetValidatedDynamicMaterialOverride(MaterialIndex, Parent))
	{
		return DynamicMaterial->GetCompiledMaterialSnapshot();
	}
	if (!Parent)
	{
		return nullptr;
	}
	return Parent->GetCompiledMaterialSnapshot();
}

void UlilToonSkeletalMeshComponent::RefreshMaterialStructuralSignatures()
{
	MaterialStructuralSignatures.SetNumZeroed(GetNumMaterials());
	for (int32 MaterialIndex = 0; MaterialIndex < MaterialStructuralSignatures.Num(); ++MaterialIndex)
	{
		if (const TSharedPtr<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe> Snapshot =
			GetCompiledMaterialSnapshotForSlot(MaterialIndex))
		{
			MaterialStructuralSignatures[MaterialIndex] =
				Snapshot->GetDescriptor().StructuralSignature;
		}
	}
}

void UlilToonSkeletalMeshComponent::EnqueueMaterialSnapshotUpdate(
	const int32 MaterialIndex,
	TSharedPtr<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe>&& Snapshot)
{
	if (!SceneProxy || !UsesDedicatedlilToonRenderer() || !Snapshot)
	{
		return;
	}

	// A material transition can still have UE's fallback proxy until the dirty state is rebuilt.
	// The component's desired renderer does not identify the currently installed proxy.
	if (SceneProxy->GetTypeHash() != FlilToonSkeletalMeshSceneProxy::GetlilToonTypeHash())
	{
		MarkRenderStateDirty();
		return;
	}

	FlilToonSkeletalMeshSceneProxy* lilToonSceneProxy =
		static_cast<FlilToonSkeletalMeshSceneProxy*>(SceneProxy);
	ENQUEUE_RENDER_COMMAND(lilToonUpdateMaterialSnapshot)(
		[lilToonSceneProxy, MaterialIndex, Snapshot = MoveTemp(Snapshot)](FRHICommandListImmediate&) mutable
		{
			lilToonSceneProxy->UpdateCompiledMaterial_RenderThread(
				MaterialIndex,
				MoveTemp(Snapshot));
		});
}

void UlilToonSkeletalMeshComponent::HandlelilToonMaterialDefinitionChanged(
	const UlilToonMaterialInstance* Material,
	const uint64 Revision)
{
	(void)Revision;
	bool bUsesChangedMaterial = false;
	bool bRequiresSceneProxyRecreation = !UsesDedicatedlilToonRenderer() || !SceneProxy ||
		SceneProxy->GetTypeHash() != FlilToonSkeletalMeshSceneProxy::GetlilToonTypeHash();
	struct FPendingSnapshotUpdate
	{
		int32 MaterialIndex = INDEX_NONE;
		TSharedPtr<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe> Snapshot;
	};
	TArray<FPendingSnapshotUpdate, TInlineAllocator<4>> PendingUpdates;
	lilToon::SkeletalMesh::Internal::PreserveMaterialStructuralSignatureSlots(
		MaterialStructuralSignatures,
		GetNumMaterials());
	for (int32 MaterialIndex = 0; MaterialIndex < GetNumMaterials(); ++MaterialIndex)
	{
		const UMaterialInterface* SourceMaterial = lilToonPreviewSourceMaterials.IsValidIndex(MaterialIndex)
			? lilToonPreviewSourceMaterials[MaterialIndex].Get()
			: GetMaterial(MaterialIndex);
		if (!SourceMaterial)
		{
			SourceMaterial = GetMaterial(MaterialIndex);
		}
		if (!lilToon::Preview::IsMaterialInParentChain(SourceMaterial, Material))
		{
			continue;
		}

		lilToon::Preview::RefreshRuntimeMaterialBaseProperties(SourceMaterial);
		bRequiresSceneProxyRecreation |= SynchronizeSceneProxyMaterialOverride(MaterialIndex);
		if (TSharedPtr<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe> Snapshot =
			GetCompiledMaterialSnapshotForSlot(MaterialIndex))
		{
			const uint64 NewStructuralSignature = Snapshot->GetDescriptor().StructuralSignature;
			bRequiresSceneProxyRecreation |=
				lilToon::SkeletalMesh::Internal::UpdateMaterialStructuralSignature(
					NewStructuralSignature,
					MaterialStructuralSignatures[MaterialIndex]);
			PendingUpdates.Add({ MaterialIndex, MoveTemp(Snapshot) });
		}
		bUsesChangedMaterial = true;
	}
	// Refresh every dependent runtime wrapper, including additional passes.
	{
		for (int32 BindingIndex = 0;
			 BindingIndex < AdditionalMaterialDrawBindings.Num();
			 ++BindingIndex)
		{
			if (GetAdditionalMaterialBindingStatus(BindingIndex) !=
				ElilToonAdditionalMaterialBindingStatus::Resolved)
			{
				continue;
			}
			for (UMaterialInterface* AdditionalMaterial :
				 lilToon::AdditionalMaterialDraw::Internal::GetEffectiveMaterials(
					 AdditionalMaterialDrawBindings[BindingIndex]))
			{
				if (lilToon::Preview::IsMaterialInParentChain(AdditionalMaterial, Material))
				{
					lilToon::Preview::RefreshRuntimeMaterialBaseProperties(AdditionalMaterial);
					bUsesChangedMaterial = true;
					bRequiresSceneProxyRecreation = true;
				}
			}
		}
	}

	if (bUsesChangedMaterial)
	{
		RefreshClassicRasterProxyOverride();
		if (!bRequiresSceneProxyRecreation)
		{
			for (FPendingSnapshotUpdate& Update : PendingUpdates)
			{
				EnqueueMaterialSnapshotUpdate(Update.MaterialIndex, MoveTemp(Update.Snapshot));
			}
			return;
		}

		// A Parent change may leave cached base properties and preview-only
		// parameters on the old MID even when Definition is unchanged.
		RestorelilToonPreviewSourceMaterials();
		RefreshlilToonPreviewMaterials();
		UpdatePreviewLightingFromScene(true);
		InvalidateMaterialBoundsExpansion();
		UpdateBounds();
		MarkRenderTransformDirty();
		MarkRenderStateDirty();
	}
}

void UlilToonSkeletalMeshComponent::HandleDynamicMaterialChanged(UlilToonDynamicMaterial* DynamicMaterial)
{
	if (!DynamicMaterial)
	{
		return;
	}

	const int32 MaterialIndex = DynamicMaterialOverrides.IndexOfByKey(DynamicMaterial);
	if (MaterialIndex == INDEX_NONE)
	{
		return;
	}

	const bool bSceneMaterialChanged = SynchronizeSceneProxyMaterialOverride(MaterialIndex);
	TSharedPtr<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe> Snapshot =
		GetCompiledMaterialSnapshotForSlot(MaterialIndex);
	lilToon::SkeletalMesh::Internal::PreserveMaterialStructuralSignatureSlots(
		MaterialStructuralSignatures,
		GetNumMaterials());
	const uint64 NewStructuralSignature = Snapshot
		? Snapshot->GetDescriptor().StructuralSignature
		: 0;
	const bool bStructuralSignatureChanged =
		lilToon::SkeletalMesh::Internal::UpdateMaterialStructuralSignature(
			NewStructuralSignature,
			MaterialStructuralSignatures[MaterialIndex]);
	const bool bRequiresSceneProxyRecreation =
		!UsesDedicatedlilToonRenderer() ||
		!SceneProxy ||
		SceneProxy->GetTypeHash() != FlilToonSkeletalMeshSceneProxy::GetlilToonTypeHash() ||
		bStructuralSignatureChanged || bSceneMaterialChanged;
	RefreshClassicRasterProxyOverride();
	if (!bRequiresSceneProxyRecreation)
	{
		EnqueueMaterialSnapshotUpdate(MaterialIndex, MoveTemp(Snapshot));
		return;
	}

	InvalidateMaterialBoundsExpansion();
	UpdateBounds();
	MarkRenderTransformDirty();
	MarkRenderStateDirty();
}

void UlilToonSkeletalMeshComponent::BindDynamicMaterialOverride(UlilToonDynamicMaterial* DynamicMaterial)
{
	if (DynamicMaterial)
	{
		DynamicMaterial->OnChanged().RemoveAll(this);
		DynamicMaterial->OnChanged().AddUObject(this, &UlilToonSkeletalMeshComponent::HandleDynamicMaterialChanged);
	}
}

void UlilToonSkeletalMeshComponent::UnbindDynamicMaterialOverride(UlilToonDynamicMaterial* DynamicMaterial)
{
	if (DynamicMaterial)
	{
		DynamicMaterial->OnChanged().RemoveAll(this);
	}
}

UlilToonDynamicMaterial* UlilToonSkeletalMeshComponent::GetValidatedDynamicMaterialOverride(
	const int32 MaterialIndex,
	const UlilToonMaterialInstance* ResolvedParent) const
{
	UlilToonDynamicMaterial* Override = DynamicMaterialOverrides.IsValidIndex(MaterialIndex)
		? DynamicMaterialOverrides[MaterialIndex].Get()
		: nullptr;
	if (!Override)
	{
		return nullptr;
	}

	const bool bParentMatches = ResolvedParent == Override->GetParent();
	const bool bSlotMatches = Override->GetSourceMaterialSlotName() == GetMaterialSlotNameNoAllocation(MaterialIndex);
	const bool bSkinnedAssetMatches = Override->GetSourceSkinnedAsset() == GetSkinnedAsset();
	return bParentMatches && bSlotMatches && bSkinnedAssetMatches ? Override : nullptr;
}

FName UlilToonSkeletalMeshComponent::GetMaterialSlotNameNoAllocation(const int32 MaterialIndex) const
{
	const USkinnedAsset* CurrentSkinnedAsset = GetSkinnedAsset();
	if (!CurrentSkinnedAsset)
	{
		return NAME_None;
	}

	const TArray<FSkeletalMaterial>& Materials = CurrentSkinnedAsset->GetMaterials();
	return Materials.IsValidIndex(MaterialIndex) ? Materials[MaterialIndex].MaterialSlotName : NAME_None;
}

float UlilToonSkeletalMeshComponent::GetMaterialBoundsExpansionCm(
	const float BaseDiameterCm,
	const float MaxComponentScale) const
{
	const float SafeBaseDiameterCm = FMath::Max(BaseDiameterCm, 0.0f);
	const bool bRebuildNonFurExpansion = bMaterialBoundsExpansionDirty ||
		SafeBaseDiameterCm > CachedMaterialBoundsBaseDiameterCm ||
		MaxComponentScale > CachedMaterialBoundsMaxComponentScale;
	const float EvaluatedBaseDiameterCm = bRebuildNonFurExpansion
		? SafeBaseDiameterCm
		: FMath::Max(SafeBaseDiameterCm, CachedMaterialBoundsBaseDiameterCm);

	float NonFurExpansionCm = bRebuildNonFurExpansion
		? 0.0f
		: CachedMaterialBoundsExpansionCm;
	float FurExpansionCm = 0.0f;
	const auto AccumulateDefinition = [
		&NonFurExpansionCm,
		&FurExpansionCm,
		bRebuildNonFurExpansion,
		EvaluatedBaseDiameterCm,
		MaxComponentScale](const FlilToonMaterialDefinition& Definition)
	{
		if (lilToonComponentBounds::IsFurFamily(Definition))
		{
			FurExpansionCm = FMath::Max(
				FurExpansionCm,
				lilToonComponentBounds::GetMaterialExpansionCm(
					Definition,
					EvaluatedBaseDiameterCm,
					MaxComponentScale));
		}
		else if (bRebuildNonFurExpansion)
		{
			NonFurExpansionCm = FMath::Max(
				NonFurExpansionCm,
				lilToonComponentBounds::GetMaterialNonFurExpansionCm(
					Definition,
					EvaluatedBaseDiameterCm,
					MaxComponentScale));
		}
	};
	const int32 NumMaterials = GetNumMaterials();
	for (int32 MaterialIndex = 0; MaterialIndex < NumMaterials; ++MaterialIndex)
	{
		const UMaterialInterface* OverrideSourceMaterial = lilToonPreviewSourceMaterials.IsValidIndex(MaterialIndex)
			? lilToonPreviewSourceMaterials[MaterialIndex].Get()
			: GetMaterial(MaterialIndex);
		const UlilToonMaterialInstance* ResolvedOverrideParent =
			UlilToonMaterialInstance::FindlilToonMaterial(OverrideSourceMaterial);
		if (const UlilToonDynamicMaterial* Override =
			GetValidatedDynamicMaterialOverride(MaterialIndex, ResolvedOverrideParent))
		{
			AccumulateDefinition(Override->GetMaterialDefinitionRef());
			continue;
		}

		const UMaterialInterface* Material = GetMaterial(MaterialIndex);
		const UlilToonMaterialInstance* lilToonMaterial = Material == OverrideSourceMaterial
			? ResolvedOverrideParent
			: UlilToonMaterialInstance::FindlilToonMaterial(Material);
		if (lilToonMaterial)
		{
			AccumulateDefinition(lilToonMaterial->GetMaterialDefinitionRef());
		}
	}
	for (int32 BindingIndex = 0;
		 BindingIndex < AdditionalMaterialDrawBindings.Num();
		 ++BindingIndex)
	{
		if (GetAdditionalMaterialBindingStatus(BindingIndex) !=
			ElilToonAdditionalMaterialBindingStatus::Resolved)
		{
			continue;
		}
		for (UMaterialInterface* Material :
			 lilToon::AdditionalMaterialDraw::Internal::GetEffectiveMaterials(
				 AdditionalMaterialDrawBindings[BindingIndex]))
		{
			if (const UlilToonMaterialInstance* lilToonMaterial =
				UlilToonMaterialInstance::FindlilToonMaterial(Material))
			{
				AccumulateDefinition(lilToonMaterial->GetMaterialDefinitionRef());
			}
		}
	}

	if (bRebuildNonFurExpansion)
	{
		CachedMaterialBoundsExpansionCm = NonFurExpansionCm;
		CachedMaterialBoundsBaseDiameterCm = EvaluatedBaseDiameterCm;
		CachedMaterialBoundsMaxComponentScale = MaxComponentScale;
		bMaterialBoundsExpansionDirty = false;
	}
	return FMath::Max(CachedMaterialBoundsExpansionCm, FurExpansionCm);
}

void UlilToonSkeletalMeshComponent::InvalidateMaterialBoundsExpansion()
{
	bMaterialBoundsExpansionDirty = true;
	CachedMaterialBoundsBaseDiameterCm = 0.0f;
	CachedMaterialBoundsMaxComponentScale = 0.0f;
}

void UlilToonSkeletalMeshComponent::SetMaterialInternal(int32 ElementIndex, UMaterialInterface* Material)
{
	bApplyinglilToonPreviewMaterialOverride = true;
	Super::SetMaterial(ElementIndex, Material);
	bApplyinglilToonPreviewMaterialOverride = false;
}
