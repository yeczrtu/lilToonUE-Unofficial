#include "lilToonAdditionalMaterialDrawBindingInternal.h"

#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "StaticMeshResources.h"

namespace
{
int32 GetEffectiveSkeletalSlotIndex(
	const USkeletalMesh& Mesh,
	const FSkeletalMeshLODRenderData& LODData,
	const int32 LODIndex,
	const int32 SectionIndex)
{
	if (!LODData.RenderSections.IsValidIndex(SectionIndex))
	{
		return INDEX_NONE;
	}
	int32 Result = LODData.RenderSections[SectionIndex].MaterialIndex;
	if (const FSkeletalMeshLODInfo* LODInfo = Mesh.GetLODInfo(LODIndex))
	{
		if (LODInfo->LODMaterialMap.IsValidIndex(SectionIndex) &&
			Mesh.IsValidMaterialIndex(LODInfo->LODMaterialMap[SectionIndex]))
		{
			Result = LODInfo->LODMaterialMap[SectionIndex];
		}
	}
	return Result;
}

template <typename MaterialArrayType>
int32 CountSlotName(const MaterialArrayType& Materials, const FName SlotName)
{
	int32 Count = 0;
	for (const auto& Material : Materials)
	{
		Count += Material.MaterialSlotName == SlotName ? 1 : 0;
	}
	return Count;
}

bool AddSectionKey(TSet<uint64>& Keys, const int32 LODIndex, const int32 SectionIndex)
{
	if (LODIndex < 0 || SectionIndex < 0)
	{
		return false;
	}
	const uint64 Key = (static_cast<uint64>(static_cast<uint32>(LODIndex)) << 32u) |
		static_cast<uint32>(SectionIndex);
	if (Keys.Contains(Key))
	{
		return false;
	}
	Keys.Add(Key);
	return true;
}
}

namespace lilToon::AdditionalMaterialDraw::Internal
{
int32 FindBinding(TConstArrayView<FlilToonAdditionalMaterialDrawBinding> Bindings, const FName SlotName)
{
	return Bindings.IndexOfByPredicate([SlotName](const FlilToonAdditionalMaterialDrawBinding& Binding)
	{
		return Binding.TargetMaterialSlotName == SlotName;
	});
}

void SetOverrideMaterials(
	FlilToonAdditionalMaterialDrawBinding& Binding,
	TConstArrayView<UMaterialInterface*> Materials)
{
	Binding.OverrideMaterials.Reset(Materials.Num());
	for (UMaterialInterface* Material : Materials)
	{
		Binding.OverrideMaterials.Add(Material);
	}
	Binding.bHasUEOverride = true;
}

bool CanMoveMaterial(const FlilToonAdditionalMaterialDrawBinding& Binding, const int32 FromIndex, const int32 ToIndex)
{
	const int32 Count = GetEffectiveMaterials(Binding).Num();
	return FromIndex >= 0 && ToIndex >= 0 && FromIndex < Count && ToIndex < Count && FromIndex != ToIndex;
}

void MoveMaterial(FlilToonAdditionalMaterialDrawBinding& Binding, const int32 FromIndex, const int32 ToIndex)
{
	check(CanMoveMaterial(Binding, FromIndex, ToIndex));
	if (!Binding.bHasUEOverride)
	{
		Binding.OverrideMaterials = Binding.ImportedMaterials;
		Binding.bHasUEOverride = true;
	}
	TObjectPtr<UMaterialInterface> Moved = Binding.OverrideMaterials[FromIndex];
	Binding.OverrideMaterials.RemoveAt(FromIndex);
	Binding.OverrideMaterials.Insert(Moved, ToIndex);
}

void ApplyRebindProof(FlilToonAdditionalMaterialDrawBinding& Binding, FlilToonAdditionalMaterialDrawBinding&& Proof)
{
	Binding.ExpectedMesh = Proof.ExpectedMesh;
	Binding.TargetMaterialSlotIndex = Proof.TargetMaterialSlotIndex;
	Binding.Sections = MoveTemp(Proof.Sections);
	Binding.ExpectedLodLayouts = MoveTemp(Proof.ExpectedLodLayouts);
	Binding.ImportedResolution = ElilToonAdditionalMaterialBindingStatus::Resolved;
}

#if WITH_EDITOR
void MergeImportedBindings(
	TArray<FlilToonAdditionalMaterialDrawBinding>& Bindings,
	TArray<FlilToonAdditionalMaterialDrawBinding>&& IncomingBindings)
{
	TArray<FlilToonAdditionalMaterialDrawBinding> Merged;
	for (FlilToonAdditionalMaterialDrawBinding& Existing : Bindings)
	{
		if (Existing.Source == ElilToonAdditionalMaterialBindingSource::Manual)
		{
			Merged.Add(MoveTemp(Existing));
		}
	}
	for (FlilToonAdditionalMaterialDrawBinding& Incoming : IncomingBindings)
	{
		Incoming.Source = ElilToonAdditionalMaterialBindingSource::UnityImport;
		if (Merged.ContainsByPredicate(
			[&Incoming](const FlilToonAdditionalMaterialDrawBinding& Candidate)
			{
				return Candidate.Source ==
						ElilToonAdditionalMaterialBindingSource::Manual &&
					Candidate.TargetMaterialSlotName ==
						Incoming.TargetMaterialSlotName;
			}))
		{
			continue;
		}
		const FlilToonAdditionalMaterialDrawBinding* Existing = nullptr;
		int32 IdentityMatchCount = 0;
		if (!Incoming.ImportIdentity.IsEmpty())
		{
			for (const FlilToonAdditionalMaterialDrawBinding& Candidate :
				 Bindings)
			{
				if (Candidate.Source ==
						ElilToonAdditionalMaterialBindingSource::UnityImport &&
					Candidate.ImportIdentity.Equals(
						Incoming.ImportIdentity,
						ESearchCase::CaseSensitive))
				{
					Existing = &Candidate;
					++IdentityMatchCount;
				}
			}
		}
		Existing = IdentityMatchCount == 1 ? Existing : nullptr;
		if (Existing && Existing->bKeepUEOverrideOnReimport &&
			Existing->bHasUEOverride)
		{
			Incoming.OverrideMaterials = Existing->OverrideMaterials;
			Incoming.bHasUEOverride = true;
			Incoming.bKeepUEOverrideOnReimport = true;
		}
		else
		{
			Incoming.OverrideMaterials.Reset();
			Incoming.bHasUEOverride = false;
			Incoming.bKeepUEOverrideOnReimport = Existing
				? Existing->bKeepUEOverrideOnReimport
				: false;
		}
		// The visibility override follows the same reimport policy as the materials.
		if (Existing && Existing->bKeepUEOverrideOnReimport &&
			Existing->bHasVisibilityOverride)
		{
			SetVisibilityOverride(Incoming, Existing->bVisibleOverride);
		}
		else
		{
			ClearVisibilityOverride(Incoming);
		}
		Merged.Add(MoveTemp(Incoming));
	}
	Bindings = MoveTemp(Merged);
}
#endif

const TArray<TObjectPtr<UMaterialInterface>>& GetEffectiveMaterials(
	const FlilToonAdditionalMaterialDrawBinding& Binding)
{
	return Binding.bHasUEOverride
		? Binding.OverrideMaterials
		: Binding.ImportedMaterials;
}

bool IsVisible(const FlilToonAdditionalMaterialDrawBinding& Binding)
{
	if (Binding.bHasVisibilityOverride)
	{
		return Binding.bVisibleOverride;
	}
	return Binding.Source != ElilToonAdditionalMaterialBindingSource::UnityImport ||
		Binding.bImportedRendererVisible;
}

void SetVisibilityOverride(FlilToonAdditionalMaterialDrawBinding& Binding, const bool bVisible)
{
	Binding.bHasVisibilityOverride = true;
	Binding.bVisibleOverride = bVisible;
}

void ClearVisibilityOverride(FlilToonAdditionalMaterialDrawBinding& Binding)
{
	Binding.bHasVisibilityOverride = false;
	Binding.bVisibleOverride = true;
}

ElilToonAdditionalMaterialBindingStatus Validate(
	const FlilToonAdditionalMaterialDrawBinding& Binding,
	const USkeletalMesh* Mesh)
{
	if (Binding.ImportedResolution !=
		ElilToonAdditionalMaterialBindingStatus::Resolved)
	{
		return Binding.ImportedResolution;
	}
	if (!Mesh || !Binding.ExpectedMesh)
	{
		return ElilToonAdditionalMaterialBindingStatus::Unresolved;
	}
	if (Binding.ExpectedMesh != Mesh || !Cast<USkeletalMesh>(Binding.ExpectedMesh.Get()))
	{
		return ElilToonAdditionalMaterialBindingStatus::Stale;
	}
	if (Binding.Source == ElilToonAdditionalMaterialBindingSource::UnityImport &&
		Binding.ImportIdentity.IsEmpty())
	{
		return ElilToonAdditionalMaterialBindingStatus::Unresolved;
	}
	if (Binding.TargetMaterialSlotName.IsNone() ||
		!Mesh->GetMaterials().IsValidIndex(Binding.TargetMaterialSlotIndex))
	{
		return ElilToonAdditionalMaterialBindingStatus::Unresolved;
	}
	const int32 SlotNameCount = CountSlotName(
		Mesh->GetMaterials(),
		Binding.TargetMaterialSlotName);
	if (SlotNameCount > 1)
	{
		return ElilToonAdditionalMaterialBindingStatus::Ambiguous;
	}
	if (SlotNameCount != 1 ||
		Mesh->GetMaterials()[Binding.TargetMaterialSlotIndex].MaterialSlotName !=
			Binding.TargetMaterialSlotName)
	{
		return ElilToonAdditionalMaterialBindingStatus::Stale;
	}

	const FSkeletalMeshRenderData* RenderData = Mesh->GetResourceForRendering();
	if (!RenderData || !RenderData->IsLODDataReady() ||
		Binding.ExpectedLodLayouts.Num() != RenderData->LODRenderData.Num() ||
		Binding.Sections.IsEmpty())
	{
		return ElilToonAdditionalMaterialBindingStatus::Stale;
	}

	TSet<uint64> ExpectedSectionKeys;
	for (const FlilToonAdditionalMaterialDrawSection& Target : Binding.Sections)
	{
		if (Target.ExpectedMaterialSlotIndex != Binding.TargetMaterialSlotIndex ||
			Target.ExpectedMaterialSlotName != Binding.TargetMaterialSlotName ||
			!RenderData->LODRenderData.IsValidIndex(Target.LODIndex) ||
			!AddSectionKey(ExpectedSectionKeys, Target.LODIndex, Target.SectionIndex))
		{
			return ElilToonAdditionalMaterialBindingStatus::Unresolved;
		}
		const FSkeletalMeshLODRenderData& LOD = RenderData->LODRenderData[Target.LODIndex];
		if (!LOD.RenderSections.IsValidIndex(Target.SectionIndex) ||
			LOD.RenderSections[Target.SectionIndex].bDisabled ||
			LOD.RenderSections[Target.SectionIndex].NumTriangles == 0 ||
			GetEffectiveSkeletalSlotIndex(*Mesh, LOD, Target.LODIndex, Target.SectionIndex) !=
				Binding.TargetMaterialSlotIndex)
		{
			return ElilToonAdditionalMaterialBindingStatus::Stale;
		}
	}

	TSet<uint64> ActualSectionKeys;
	for (int32 LODIndex = 0; LODIndex < RenderData->LODRenderData.Num(); ++LODIndex)
	{
		const FSkeletalMeshLODRenderData& LOD = RenderData->LODRenderData[LODIndex];
		const TArray<int32>& ExpectedLayout =
			Binding.ExpectedLodLayouts[LODIndex].EffectiveMaterialSlotIndicesBySection;
		if (ExpectedLayout.Num() != LOD.RenderSections.Num())
		{
			return ElilToonAdditionalMaterialBindingStatus::Stale;
		}
		bool bFoundTargetInLod = false;
		for (int32 SectionIndex = 0; SectionIndex < LOD.RenderSections.Num(); ++SectionIndex)
		{
			const int32 EffectiveSlot =
				GetEffectiveSkeletalSlotIndex(*Mesh, LOD, LODIndex, SectionIndex);
			if (ExpectedLayout[SectionIndex] != EffectiveSlot)
			{
				return ElilToonAdditionalMaterialBindingStatus::Stale;
			}
			const FSkelMeshRenderSection& Section = LOD.RenderSections[SectionIndex];
			if (EffectiveSlot == Binding.TargetMaterialSlotIndex &&
				!Section.bDisabled && Section.NumTriangles > 0)
			{
				bFoundTargetInLod = true;
				AddSectionKey(ActualSectionKeys, LODIndex, SectionIndex);
			}
		}
		if (Binding.Source == ElilToonAdditionalMaterialBindingSource::Manual &&
			!bFoundTargetInLod)
		{
			return ElilToonAdditionalMaterialBindingStatus::Stale;
		}
	}
	if (Binding.Source == ElilToonAdditionalMaterialBindingSource::UnityImport)
	{
		return ElilToonAdditionalMaterialBindingStatus::Resolved;
	}
	return ActualSectionKeys.Num() == ExpectedSectionKeys.Num() &&
		ActualSectionKeys.Includes(ExpectedSectionKeys) &&
		ExpectedSectionKeys.Includes(ActualSectionKeys)
		? ElilToonAdditionalMaterialBindingStatus::Resolved
		: ElilToonAdditionalMaterialBindingStatus::Stale;
}

ElilToonAdditionalMaterialBindingStatus Validate(
	const FlilToonAdditionalMaterialDrawBinding& Binding,
	const UStaticMesh* Mesh)
{
	if (Binding.ImportedResolution !=
		ElilToonAdditionalMaterialBindingStatus::Resolved)
	{
		return Binding.ImportedResolution;
	}
	if (!Mesh || !Binding.ExpectedMesh)
	{
		return ElilToonAdditionalMaterialBindingStatus::Unresolved;
	}
	if (Binding.ExpectedMesh != Mesh || !Cast<UStaticMesh>(Binding.ExpectedMesh.Get()))
	{
		return ElilToonAdditionalMaterialBindingStatus::Stale;
	}
	if (Binding.Source == ElilToonAdditionalMaterialBindingSource::UnityImport &&
		Binding.ImportIdentity.IsEmpty())
	{
		return ElilToonAdditionalMaterialBindingStatus::Unresolved;
	}
	if (Binding.TargetMaterialSlotName.IsNone() ||
		!Mesh->GetStaticMaterials().IsValidIndex(Binding.TargetMaterialSlotIndex))
	{
		return ElilToonAdditionalMaterialBindingStatus::Unresolved;
	}
	const int32 SlotNameCount = CountSlotName(
		Mesh->GetStaticMaterials(),
		Binding.TargetMaterialSlotName);
	if (SlotNameCount > 1)
	{
		return ElilToonAdditionalMaterialBindingStatus::Ambiguous;
	}
	if (SlotNameCount != 1 ||
		Mesh->GetStaticMaterials()[Binding.TargetMaterialSlotIndex].MaterialSlotName !=
			Binding.TargetMaterialSlotName)
	{
		return ElilToonAdditionalMaterialBindingStatus::Stale;
	}

	const FStaticMeshRenderData* RenderData = Mesh->GetRenderData();
	if (!RenderData || Binding.ExpectedLodLayouts.Num() != RenderData->LODResources.Num() ||
		Binding.Sections.IsEmpty())
	{
		return ElilToonAdditionalMaterialBindingStatus::Stale;
	}
	TSet<uint64> ExpectedSectionKeys;
	for (const FlilToonAdditionalMaterialDrawSection& Target : Binding.Sections)
	{
		if (Target.ExpectedMaterialSlotIndex != Binding.TargetMaterialSlotIndex ||
			Target.ExpectedMaterialSlotName != Binding.TargetMaterialSlotName ||
			!RenderData->LODResources.IsValidIndex(Target.LODIndex) ||
			!AddSectionKey(ExpectedSectionKeys, Target.LODIndex, Target.SectionIndex))
		{
			return ElilToonAdditionalMaterialBindingStatus::Unresolved;
		}
		const FStaticMeshLODResources& LOD = RenderData->LODResources[Target.LODIndex];
		if (!LOD.Sections.IsValidIndex(Target.SectionIndex) ||
			LOD.Sections[Target.SectionIndex].NumTriangles == 0 ||
			LOD.Sections[Target.SectionIndex].MaterialIndex != Binding.TargetMaterialSlotIndex)
		{
			return ElilToonAdditionalMaterialBindingStatus::Stale;
		}
	}

	TSet<uint64> ActualSectionKeys;
	for (int32 LODIndex = 0; LODIndex < RenderData->LODResources.Num(); ++LODIndex)
	{
		const FStaticMeshLODResources& LOD = RenderData->LODResources[LODIndex];
		const TArray<int32>& ExpectedLayout =
			Binding.ExpectedLodLayouts[LODIndex].EffectiveMaterialSlotIndicesBySection;
		if (ExpectedLayout.Num() != LOD.Sections.Num())
		{
			return ElilToonAdditionalMaterialBindingStatus::Stale;
		}
		bool bFoundTargetInLod = false;
		for (int32 SectionIndex = 0; SectionIndex < LOD.Sections.Num(); ++SectionIndex)
		{
			const FStaticMeshSection& Section = LOD.Sections[SectionIndex];
			if (ExpectedLayout[SectionIndex] != Section.MaterialIndex)
			{
				return ElilToonAdditionalMaterialBindingStatus::Stale;
			}
			if (Section.MaterialIndex == Binding.TargetMaterialSlotIndex &&
				Section.NumTriangles > 0)
			{
				bFoundTargetInLod = true;
				AddSectionKey(ActualSectionKeys, LODIndex, SectionIndex);
			}
		}
		if (Binding.Source == ElilToonAdditionalMaterialBindingSource::Manual &&
			!bFoundTargetInLod)
		{
			return ElilToonAdditionalMaterialBindingStatus::Stale;
		}
	}
	if (Binding.Source == ElilToonAdditionalMaterialBindingSource::UnityImport)
	{
		return ElilToonAdditionalMaterialBindingStatus::Resolved;
	}
	return ActualSectionKeys.Num() == ExpectedSectionKeys.Num() &&
		ActualSectionKeys.Includes(ExpectedSectionKeys) &&
		ExpectedSectionKeys.Includes(ActualSectionKeys)
		? ElilToonAdditionalMaterialBindingStatus::Resolved
		: ElilToonAdditionalMaterialBindingStatus::Stale;
}

bool CaptureManualProof(
	USkeletalMesh* Mesh,
	const FName SlotName,
	FlilToonAdditionalMaterialDrawBinding& OutBinding)
{
	OutBinding = FlilToonAdditionalMaterialDrawBinding();
	if (!Mesh || SlotName.IsNone() || CountSlotName(Mesh->GetMaterials(), SlotName) != 1)
	{
		return false;
	}
	const int32 SlotIndex = Mesh->GetMaterials().IndexOfByPredicate(
		[SlotName](const FSkeletalMaterial& Material)
		{
			return Material.MaterialSlotName == SlotName;
		});
	const FSkeletalMeshRenderData* RenderData = Mesh->GetResourceForRendering();
	if (!RenderData || !RenderData->IsLODDataReady() || SlotIndex == INDEX_NONE)
	{
		return false;
	}
	OutBinding.TargetMaterialSlotName = SlotName;
	OutBinding.TargetMaterialSlotIndex = SlotIndex;
	OutBinding.ExpectedMesh = Mesh;
	OutBinding.Source = ElilToonAdditionalMaterialBindingSource::Manual;
	OutBinding.bHasUEOverride = true;
	OutBinding.ExpectedLodLayouts.SetNum(RenderData->LODRenderData.Num());
	for (int32 LODIndex = 0; LODIndex < RenderData->LODRenderData.Num(); ++LODIndex)
	{
		const FSkeletalMeshLODRenderData& LOD = RenderData->LODRenderData[LODIndex];
		bool bFoundTarget = false;
		for (int32 SectionIndex = 0; SectionIndex < LOD.RenderSections.Num(); ++SectionIndex)
		{
			const int32 EffectiveSlot =
				GetEffectiveSkeletalSlotIndex(*Mesh, LOD, LODIndex, SectionIndex);
			OutBinding.ExpectedLodLayouts[LODIndex]
				.EffectiveMaterialSlotIndicesBySection.Add(EffectiveSlot);
			const FSkelMeshRenderSection& Section = LOD.RenderSections[SectionIndex];
			if (EffectiveSlot == SlotIndex && !Section.bDisabled && Section.NumTriangles > 0)
			{
				bFoundTarget = true;
				FlilToonAdditionalMaterialDrawSection& Target =
					OutBinding.Sections.AddDefaulted_GetRef();
				Target.LODIndex = LODIndex;
				Target.SectionIndex = SectionIndex;
				Target.ExpectedMaterialSlotIndex = SlotIndex;
				Target.ExpectedMaterialSlotName = SlotName;
			}
		}
		if (!bFoundTarget)
		{
			OutBinding = FlilToonAdditionalMaterialDrawBinding();
			return false;
		}
	}
	return Validate(OutBinding, Mesh) == ElilToonAdditionalMaterialBindingStatus::Resolved;
}

bool CaptureManualProof(
	UStaticMesh* Mesh,
	const FName SlotName,
	FlilToonAdditionalMaterialDrawBinding& OutBinding)
{
	OutBinding = FlilToonAdditionalMaterialDrawBinding();
	if (!Mesh || SlotName.IsNone() || CountSlotName(Mesh->GetStaticMaterials(), SlotName) != 1)
	{
		return false;
	}
	const int32 SlotIndex = Mesh->GetStaticMaterials().IndexOfByPredicate(
		[SlotName](const FStaticMaterial& Material)
		{
			return Material.MaterialSlotName == SlotName;
		});
	const FStaticMeshRenderData* RenderData = Mesh->GetRenderData();
	if (!RenderData || SlotIndex == INDEX_NONE)
	{
		return false;
	}
	OutBinding.TargetMaterialSlotName = SlotName;
	OutBinding.TargetMaterialSlotIndex = SlotIndex;
	OutBinding.ExpectedMesh = Mesh;
	OutBinding.Source = ElilToonAdditionalMaterialBindingSource::Manual;
	OutBinding.bHasUEOverride = true;
	OutBinding.ExpectedLodLayouts.SetNum(RenderData->LODResources.Num());
	for (int32 LODIndex = 0; LODIndex < RenderData->LODResources.Num(); ++LODIndex)
	{
		const FStaticMeshLODResources& LOD = RenderData->LODResources[LODIndex];
		bool bFoundTarget = false;
		for (int32 SectionIndex = 0; SectionIndex < LOD.Sections.Num(); ++SectionIndex)
		{
			const FStaticMeshSection& Section = LOD.Sections[SectionIndex];
			OutBinding.ExpectedLodLayouts[LODIndex]
				.EffectiveMaterialSlotIndicesBySection.Add(Section.MaterialIndex);
			if (Section.MaterialIndex == SlotIndex && Section.NumTriangles > 0)
			{
				bFoundTarget = true;
				FlilToonAdditionalMaterialDrawSection& Target =
					OutBinding.Sections.AddDefaulted_GetRef();
				Target.LODIndex = LODIndex;
				Target.SectionIndex = SectionIndex;
				Target.ExpectedMaterialSlotIndex = SlotIndex;
				Target.ExpectedMaterialSlotName = SlotName;
			}
		}
		if (!bFoundTarget)
		{
			OutBinding = FlilToonAdditionalMaterialDrawBinding();
			return false;
		}
	}
	return Validate(OutBinding, Mesh) == ElilToonAdditionalMaterialBindingStatus::Resolved;
}

bool IsUnambiguousImportedRebindProof(
	const FlilToonAdditionalMaterialDrawBinding& Proof)
{
	if (Proof.ExpectedLodLayouts.IsEmpty())
	{
		return false;
	}
	TArray<int32> TargetCountByLod;
	TargetCountByLod.SetNumZeroed(Proof.ExpectedLodLayouts.Num());
	for (const FlilToonAdditionalMaterialDrawSection& Target : Proof.Sections)
	{
		if (!TargetCountByLod.IsValidIndex(Target.LODIndex))
		{
			return false;
		}
		++TargetCountByLod[Target.LODIndex];
	}
	return TargetCountByLod.ContainsByPredicate(
		[](const int32 TargetCount)
		{
			return TargetCount != 1;
		}) == false;
}

FlilToonAdditionalMaterialDrawBindingInfo MakeInfo(
	const FlilToonAdditionalMaterialDrawBinding& Binding,
	const ElilToonAdditionalMaterialBindingStatus Status)
{
	FlilToonAdditionalMaterialDrawBindingInfo Info;
	Info.TargetMaterialSlotName = Binding.TargetMaterialSlotName;
	Info.EffectiveMaterials = GetEffectiveMaterials(Binding);
	Info.Source = Binding.Source;
	Info.Status = Status;
	Info.bHasUEOverride = Binding.bHasUEOverride;
	Info.bKeepUEOverrideOnReimport = Binding.bKeepUEOverrideOnReimport;
	Info.bVisible = IsVisible(Binding);
	Info.bHasVisibilityOverride = Binding.bHasVisibilityOverride;
	return Info;
}
}
