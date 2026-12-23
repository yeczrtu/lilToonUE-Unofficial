#include "lilToonUnityPackageImporterInternal.h"
#include "UnityFbxAssetImporter.h"
#include "UnityImportedReferencePose.h"
#include "UnityInitialStateAnimationBuilder.h"
#include "UnityMaterialSlotResolver.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackageImporterLog.h"
#include "UnityPackagePathResolver.h"
#include "UnityPrefabEffectiveState.h"
#include "UnityPrefabParser.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Animation/AnimSequence.h"
#include "Animation/MorphTarget.h"
#include "Animation/Skeleton.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ObjectTools.h"
#include "PhysicsAssetUtils.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "ReferenceSkeleton.h"
#include "UObject/Package.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "lilToonImportReport.h"

#include "lilToonUnityPackageImporterPrefabInternal.h"

namespace UE::lilToon::UnityPackage::Private
{
bool IsRootAnimatorAvatarRenderer(const FUnityPrefabRendererData& Renderer)
{
	return !Renderer.AnimatorAvatarGuid.IsEmpty() &&
		Renderer.Mesh.Guid.Equals(Renderer.AnimatorAvatarGuid, ESearchCase::IgnoreCase);
}

bool HasIdentityPrefabTransform(const FUnityPrefabRendererData& Renderer)
{
	if (!Renderer.bHasPrefabTransform)
	{
		return true;
	}
	const bool bIdentityRotation =
		FMath::IsNearlyZero(Renderer.PrefabRotation.X) &&
		FMath::IsNearlyZero(Renderer.PrefabRotation.Y) &&
		FMath::IsNearlyZero(Renderer.PrefabRotation.Z) &&
		FMath::IsNearlyEqual(FMath::Abs(Renderer.PrefabRotation.W), 1.0);
	return Renderer.PrefabPosition.IsNearlyZero() &&
		Renderer.PrefabScale.Equals(FVector::OneVector, UE_KINDA_SMALL_NUMBER) &&
		bIdentityRotation;
}

int32 GetRendererPathDepth(const FString& RendererPath)
{
	int32 Depth = 0;
	for (const TCHAR Character : RendererPath)
	{
		if (Character == TEXT('/'))
		{
			++Depth;
		}
	}
	return Depth;
}

bool IsBetterPrimaryRenderer(const FUnityPrefabRendererData& Candidate, const FUnityPrefabRendererData& Current)
{
	if (Candidate.IsVisible() != Current.IsVisible())
	{
		return Candidate.IsVisible();
	}
	if (IsRootAnimatorAvatarRenderer(Candidate) != IsRootAnimatorAvatarRenderer(Current))
	{
		return IsRootAnimatorAvatarRenderer(Candidate);
	}
	const bool bSameModelPlacement =
		!Candidate.Mesh.Guid.IsEmpty() &&
		Candidate.Mesh.Guid.Equals(Current.Mesh.Guid, ESearchCase::IgnoreCase) &&
		!Candidate.PrefabInstanceIdentity.IsEmpty() &&
		Candidate.PrefabInstanceIdentity.Equals(
			Current.PrefabInstanceIdentity,
			ESearchCase::IgnoreCase);
	if (bSameModelPlacement &&
		Candidate.bSynthesizedFromModelPrefab !=
			Current.bSynthesizedFromModelPrefab)
	{
		// A ModelPrefab carrier owns the combined SkeletalMesh component transform.
		// A stripped Renderer row owns only one FBX node's slots/morphs; selecting it
		// as primary applies that node-local transform to the entire combined mesh.
		return Candidate.bSynthesizedFromModelPrefab;
	}
	if (HasIdentityPrefabTransform(Candidate) != HasIdentityPrefabTransform(Current))
	{
		return HasIdentityPrefabTransform(Candidate);
	}
	if (Candidate.Score != Current.Score)
	{
		return Candidate.Score > Current.Score;
	}
	const int32 CandidateDepth = GetRendererPathDepth(Candidate.RendererPath);
	const int32 CurrentDepth = GetRendererPathDepth(Current.RendererPath);
	if (CandidateDepth != CurrentDepth)
	{
		return CandidateDepth < CurrentDepth;
	}
	const int32 PathCompare = Candidate.RendererPath.Compare(Current.RendererPath, ESearchCase::IgnoreCase);
	if (PathCompare != 0)
	{
		return PathCompare < 0;
	}
	return Candidate.UnityFileId < Current.UnityFileId;
}

FUnityPrefabRendererData* FindPrimaryRendererForPrefab(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const TSet<const FUnityPrefabRendererData*>* EligibleRenderers)
{
	auto MakeModelPlacementKey = [](const FUnityPrefabRendererData& Renderer)
	{
		return Renderer.Mesh.Guid.IsEmpty() || Renderer.PrefabInstanceIdentity.IsEmpty()
			? FString()
			: Renderer.Mesh.Guid.ToLower() + TEXT("|") +
				Renderer.PrefabInstanceIdentity.ToLower();
	};
	TSet<FString> ModelPlacementCarriers;
	for (const FUnityPrefabRendererData* Renderer : Renderers)
	{
		if (Renderer && Renderer->bSynthesizedFromModelPrefab)
		{
			const FString Key = MakeModelPlacementKey(*Renderer);
			if (!Key.IsEmpty())
			{
				ModelPlacementCarriers.Add(Key);
			}
		}
	}

	FUnityPrefabRendererData* BestRenderer = nullptr;
	for (FUnityPrefabRendererData* Renderer : Renderers)
	{
		if (!Renderer || !IsPreviewSkeletalRenderer(*Renderer) ||
			!HasSkeletalMeshSelectionIdentity(*Renderer) ||
			(EligibleRenderers && !EligibleRenderers->Contains(Renderer)))
		{
			continue;
		}
		if (!Renderer->bSynthesizedFromModelPrefab &&
			Renderer->bModelPrefabRendererSection &&
			ModelPlacementCarriers.Contains(MakeModelPlacementKey(*Renderer)))
		{
			// The carrier is the only row with placement-level transform/visibility.
			// This row remains available to material and morph consumers below.
			continue;
		}
		const bool bHasImportProduct = Renderer->bSynthesizedFromModelPrefab
			? !GatherSkeletalMeshesForRenderer(Context, Renderer).IsEmpty()
			: FindBestSkeletalMesh(Context, Renderer) != nullptr;
		if (!bHasImportProduct)
		{
			continue;
		}
		if (!BestRenderer ||
			IsBetterPrimaryRenderer(*Renderer, *BestRenderer))
		{
			BestRenderer = Renderer;
		}
	}
	return BestRenderer;
}

void ApplyResolvedMaterialsToSkeletalMeshAsset(
	FlilToonUnityPackageImportContext& Context,
	USkeletalMesh* SkeletalMesh,
	const TArray<UMaterialInterface*>& Materials,
	const FString& ReportLabel,
	const FUnityPrefabRendererData* RendererData = nullptr)
{
	if (!SkeletalMesh || Materials.Num() == 0)
	{
		return;
	}

	TArray<FSkeletalMaterial> SkeletalMaterials = SkeletalMesh->GetMaterials();
	const int32 SlotCount = FMath::Min(SkeletalMaterials.Num(), Materials.Num());
	if (SlotCount <= 0)
	{
		return;
	}

	TArray<UMaterialInterface*>& PreviouslyAssignedMaterials =
		Context.AssignedSkeletalMeshAssetMaterials.FindOrAdd(SkeletalMesh);
	if (PreviouslyAssignedMaterials.Num() < SkeletalMaterials.Num())
	{
		PreviouslyAssignedMaterials.SetNum(SkeletalMaterials.Num());
	}

	bool bChanged = false;
	int32 AssignedSlotCount = 0;
	int32 ChangedSlotCount = 0;
	int32 ConflictSlotCount = 0;
	FString FirstConflict;

	for (int32 SlotIndex = 0; SlotIndex < SlotCount; ++SlotIndex)
	{
		UMaterialInterface* Material = Materials[SlotIndex];
		if (!Material)
		{
			continue;
		}

		UMaterialInterface*& PreviouslyAssignedMaterial = PreviouslyAssignedMaterials[SlotIndex];
		if (PreviouslyAssignedMaterial && PreviouslyAssignedMaterial != Material)
		{
			++ConflictSlotCount;
			if (FirstConflict.IsEmpty())
			{
				FirstConflict = FString::Printf(
					TEXT("slot %d: keeping %s, skipped %s"),
					SlotIndex,
					*PreviouslyAssignedMaterial->GetPathName(),
					*Material->GetPathName());
			}
			continue;
		}

		PreviouslyAssignedMaterial = Material;
		++AssignedSlotCount;
		if (SkeletalMaterials[SlotIndex].MaterialInterface != Material)
		{
			SkeletalMaterials[SlotIndex].MaterialInterface = Material;
			bChanged = true;
			++ChangedSlotCount;
		}
	}

	if (bChanged)
	{
		SkeletalMesh->Modify();
		SkeletalMesh->SetMaterials(SkeletalMaterials);
		SkeletalMesh->PostEditChange();
		SkeletalMesh->MarkPackageDirty();
	}

	const FString UnityGuid = RendererData && RendererData->Source ? RendererData->Source->UnityGuid : FString();
	const FString UnityPath = RendererData && RendererData->Source ? RendererData->Source->UnityPath : FString();
	if (AssignedSlotCount > 0)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Info,
			bChanged ? TEXT("SkeletalMeshAssetMaterialsAssigned") : TEXT("SkeletalMeshAssetMaterialsAlreadyAssigned"),
			FString::Printf(
				TEXT("%s: assigned %d UE Standard material slots to SkeletalMesh asset %s (%d changed)."),
				*ReportLabel,
				AssignedSlotCount,
				*SkeletalMesh->GetName(),
				ChangedSlotCount),
			UnityGuid,
			UnityPath,
			SkeletalMesh);
	}

	if (ConflictSlotCount > 0)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("SkeletalMeshAssetMaterialConflict"),
			FString::Printf(
				TEXT("%s: skipped %d conflicting UE Standard material slot assignments for shared SkeletalMesh asset %s (%s). Component overrides still use the prefab-specific lilToon materials."),
				*ReportLabel,
				ConflictSlotCount,
				*SkeletalMesh->GetName(),
				*FirstConflict),
			UnityGuid,
			UnityPath,
			SkeletalMesh);
	}
}

void AssignCanonicalSkeletalMeshAssetMaterials(FlilToonUnityPackageImportContext& Context)
{
	TArray<USkeletalMesh*> SkeletalMeshes;
	for (const TPair<FString, TArray<USkeletalMesh*>>& Pair : Context.SkeletalMeshesByGuid)
	{
		for (USkeletalMesh* SkeletalMesh : Pair.Value)
		{
			if (SkeletalMesh)
			{
				SkeletalMeshes.AddUnique(SkeletalMesh);
			}
		}
	}
	SkeletalMeshes.Sort([](const USkeletalMesh& A, const USkeletalMesh& B)
	{
		return A.GetPathName() < B.GetPathName();
	});
	for (USkeletalMesh* SkeletalMesh : SkeletalMeshes)
	{
		ApplyResolvedMaterialsToSkeletalMeshAsset(
			Context,
			SkeletalMesh,
			ResolveCanonicalSkeletalMeshAssetMaterials(Context, SkeletalMesh),
			SkeletalMesh->GetName());
	}
}

void ApplyResolvedMaterialsToStaticMeshAsset(
	FlilToonUnityPackageImportContext& Context,
	UStaticMesh* StaticMesh,
	const TArray<UMaterialInterface*>& Materials,
	const FString& ReportLabel,
	const FUnityPrefabRendererData* RendererData = nullptr)
{
	if (!StaticMesh || Materials.Num() == 0)
	{
		return;
	}

	TArray<FStaticMaterial>& StaticMaterials = StaticMesh->GetStaticMaterials();
	const int32 SlotCount = FMath::Min(StaticMaterials.Num(), Materials.Num());
	if (SlotCount <= 0)
	{
		return;
	}

	TArray<UMaterialInterface*>& PreviouslyAssignedMaterials =
		Context.AssignedStaticMeshAssetMaterials.FindOrAdd(StaticMesh);
	if (PreviouslyAssignedMaterials.Num() < StaticMaterials.Num())
	{
		PreviouslyAssignedMaterials.SetNum(StaticMaterials.Num());
	}

	bool bChanged = false;
	int32 AssignedSlotCount = 0;
	int32 ChangedSlotCount = 0;
	int32 ConflictSlotCount = 0;
	FString FirstConflict;

	for (int32 SlotIndex = 0; SlotIndex < SlotCount; ++SlotIndex)
	{
		UMaterialInterface* Material = Materials[SlotIndex];
		if (!Material)
		{
			continue;
		}

		UMaterialInterface*& PreviouslyAssignedMaterial = PreviouslyAssignedMaterials[SlotIndex];
		if (PreviouslyAssignedMaterial && PreviouslyAssignedMaterial != Material)
		{
			++ConflictSlotCount;
			if (FirstConflict.IsEmpty())
			{
				FirstConflict = FString::Printf(
					TEXT("slot %d: keeping %s, skipped %s"),
					SlotIndex,
					*PreviouslyAssignedMaterial->GetPathName(),
					*Material->GetPathName());
			}
			continue;
		}

		PreviouslyAssignedMaterial = Material;
		++AssignedSlotCount;
		if (StaticMaterials[SlotIndex].MaterialInterface != Material)
		{
			StaticMaterials[SlotIndex].MaterialInterface = Material;
			bChanged = true;
			++ChangedSlotCount;
		}
	}

	if (bChanged)
	{
		StaticMesh->Modify();
		StaticMesh->PostEditChange();
		StaticMesh->MarkPackageDirty();
	}

	const FString UnityGuid = RendererData && RendererData->Source ? RendererData->Source->UnityGuid : FString();
	const FString UnityPath = RendererData && RendererData->Source ? RendererData->Source->UnityPath : FString();
	if (AssignedSlotCount > 0)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Info,
			bChanged ? TEXT("StaticMeshAssetMaterialsAssigned") : TEXT("StaticMeshAssetMaterialsAlreadyAssigned"),
			FString::Printf(
				TEXT("%s: assigned %d UE Standard material slots to StaticMesh asset %s (%d changed)."),
				*ReportLabel,
				AssignedSlotCount,
				*StaticMesh->GetName(),
				ChangedSlotCount),
			UnityGuid,
			UnityPath,
			StaticMesh);
	}

	if (ConflictSlotCount > 0)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("StaticMeshAssetMaterialConflict"),
			FString::Printf(
				TEXT("%s: skipped %d conflicting UE Standard material slot assignments for shared StaticMesh asset %s (%s). Component overrides still use the prefab-specific lilToon materials."),
				*ReportLabel,
				ConflictSlotCount,
				*StaticMesh->GetName(),
				*FirstConflict),
			UnityGuid,
			UnityPath,
			StaticMesh);
	}
}

void ConfigurePreviewComponent(
	FlilToonUnityPackageImportContext& Context,
	USkeletalMeshComponent* Component,
	USkeletalMesh* SkeletalMesh,
	const TArray<UMaterialInterface*>& Materials,
	bool bVisible,
	const FString& ReportLabel,
	TMap<FName, FTransform>& OutInitialBonePoses,
	const FUnityPrefabRendererData* RendererData,
	bool bApplyPrefabTransform,
	const FUnityPrefabRendererData* TransformOriginRenderer)
{
	OutInitialBonePoses.Reset();
	if (!Component || !SkeletalMesh)
	{
		return;
	}

	Component->SetSkeletalMesh(SkeletalMesh, false);
	OutInitialBonePoses = ResolveUnityImportedReferencePoseOverrides(
		Context,
		SkeletalMesh,
		RendererData,
		ReportLabel);

	ApplyUnityPrefabTransformToPreviewComponent(
		Component,
		RendererData,
		bApplyPrefabTransform,
		TransformOriginRenderer);
	Component->SetVisibility(bVisible, true);
	Component->SetHiddenInGame(!bVisible);

	for (int32 SlotIndex = 0; SlotIndex < Materials.Num(); ++SlotIndex)
	{
		if (Materials[SlotIndex])
		{
			Component->SetMaterial(SlotIndex, Materials[SlotIndex]);
		}
	}

	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Info,
		TEXT("RendererComponentBound"),
		FString::Printf(TEXT("%s: %s (%d material slots)"), *ReportLabel, *SkeletalMesh->GetName(), Materials.Num()),
		FString(),
		FString(),
		SkeletalMesh);

	if (!bVisible)
	{
		const FString UnityGuid = RendererData && RendererData->Source ? RendererData->Source->UnityGuid : FString();
		const FString UnityPath = RendererData && RendererData->Source ? RendererData->Source->UnityPath : FString();
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("RendererComponentHiddenByInactiveRenderer"),
			FString::Printf(
				TEXT("%s: %s is hidden because the Unity SkinnedMeshRenderer GameObject is inactive."),
				*ReportLabel,
				*SkeletalMesh->GetName()),
			UnityGuid,
			UnityPath,
			SkeletalMesh);
	}
}

void ConfigurePreviewStaticComponent(
	FlilToonUnityPackageImportContext& Context,
	UStaticMeshComponent* Component,
	UStaticMesh* StaticMesh,
	const TArray<UMaterialInterface*>& Materials,
	bool bVisible,
	const FString& ReportLabel,
	const FUnityPrefabRendererData* RendererData,
	bool bApplyPrefabTransform,
	const FUnityPrefabRendererData* TransformOriginRenderer,
	bool bAssignMeshDefaults)
{
	if (!Component || !StaticMesh)
	{
		return;
	}

	Component->SetStaticMesh(StaticMesh);
	ApplyUnityPrefabTransformToPreviewComponent(
		Component,
		RendererData,
		bApplyPrefabTransform,
		TransformOriginRenderer);
	Component->SetVisibility(bVisible, true);
	Component->SetHiddenInGame(!bVisible);
	if (bAssignMeshDefaults) { ApplyResolvedMaterialsToStaticMeshAsset(
		Context,
		StaticMesh,
		ResolveCanonicalStaticMeshAssetMaterials(Context, StaticMesh, RendererData),
		ReportLabel,
		RendererData); }

	for (int32 SlotIndex = 0; SlotIndex < Materials.Num(); ++SlotIndex)
	{
		if (Materials[SlotIndex])
		{
			Component->SetMaterial(SlotIndex, Materials[SlotIndex]);
		}
	}

	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Info,
		TEXT("StaticRendererComponentBound"),
		FString::Printf(TEXT("%s: %s (%d material slots)"), *ReportLabel, *StaticMesh->GetName(), Materials.Num()),
		FString(),
		FString(),
		StaticMesh);
}

}
