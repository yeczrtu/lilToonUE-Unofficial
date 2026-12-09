#include "lilToonUnityPackageImporterInternal.h"
#include "UnityAnimationSequenceBuilder.h"
#include "UnityExternalReferences.h"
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
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "ObjectTools.h"
#include "PhysicsAssetUtils.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "ReferenceSkeleton.h"
#include "UObject/Package.h"
#include "lilToonCompiledMaterial.h"
#include "lilToonMaterialInstance.h"
#include "lilToonUEStandardMaterial.h"
#include "lilToonSkeletalMeshActor.h"
#include "lilToonSkeletalMeshComponent.h"
#include "lilToonStaticMeshComponent.h"
#include "lilToonUnityPackageImportData.h"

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

TArray<FString> BuildMaterialSlotSummary(const FlilToonUnityPackageImportContext& Context, const TArray<UMaterialInterface*>& Materials)
{
	TArray<FString> SlotSummary;
	SlotSummary.Reserve(Materials.Num());
	for (int32 SlotIndex = 0; SlotIndex < Materials.Num(); ++SlotIndex)
	{
		const UMaterialInterface* Material = Materials[SlotIndex];
		FString Summary = FString::Printf(
			TEXT("%d: %s"),
			SlotIndex,
			Material ? *Material->GetPathName() : TEXT("<missing>"));
		// An external material's content depends on whether its import came first.
		if (IsExternalUnityReferenceObject(Context, Material))
		{
			Summary += TEXT(" [external]");
		}
		else if (const UlilToonMaterialInstance* lilToonMaterial = UlilToonMaterialInstance::FindlilToonMaterial(Material))
		{
			const FlilToonMaterialDefinition& EffectiveParameters = lilToonMaterial->GetMaterialDefinitionRef();
			Summary += FString::Printf(
				TEXT(" [Blend=%s, AlphaMaskMode=%s, AlphaMask=%s]"),
				*GetEnumValueName(StaticEnum<ElilToonBlendMode>(), static_cast<int64>(EffectiveParameters.RenderState.BlendMode)),
				*GetEnumValueName(StaticEnum<ElilToonLayerAlphaMode>(), static_cast<int64>(EffectiveParameters.Main.AlphaMaskMode)),
				EffectiveParameters.Main.AlphaMask ? *EffectiveParameters.Main.AlphaMask->GetPathName() : TEXT("<none>"));
		}
		SlotSummary.Add(MoveTemp(Summary));
	}
	return SlotSummary;
}

void PopulateRendererBindingSourceSummary(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData* RendererData,
	FlilToonUnityPackageRendererBindingSummary& Summary)
{
	Summary.UnitySourceRoot = Context.UnitySourceRoot;
	if (!RendererData)
	{
		return;
	}

	Summary.bSynthesizedFromModelPrefab = RendererData->bSynthesizedFromModelPrefab;
	Summary.UnityRendererFileId = RendererData->UnityFileId;
	if (RendererData->Source)
	{
		Summary.UnityPrefabGuid = RendererData->Source->UnityGuid;
		Summary.UnityPrefabPath = RendererData->Source->UnityPath;
	}

	Summary.SourceModelGuid = RendererData->Mesh.Guid;
	if (Summary.SourceModelGuid.IsEmpty())
	{
		Summary.SourceModelGuid = RendererData->CorrespondingSourceObject.Guid;
	}
	if (!Summary.SourceModelGuid.IsEmpty())
	{
		if (FUnityPackageFileEntry* const* ModelEntry = Context.EntriesByGuid.Find(Summary.SourceModelGuid))
		{
			Summary.SourceModelPath = (*ModelEntry)->UnityPath;
		}
	}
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

		// Another import's material or a placeholder is already finalized and must not be edited.
		if (!Context.FinalizedRenderMaterials.Contains(Material) && !IsExternalUnityReferenceObject(Context, Material))
		{
			::lilToon::Editor::FinalizeUEStandardMaterialInterfaceForRendering(Material);
			Context.FinalizedRenderMaterials.Add(Material);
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

TArray<UMaterialInterface*> MakeUEStandardMaterialArray(
	FlilToonUnityPackageImportContext& Context,
	const TArray<UMaterialInterface*>& Materials)
{
	TArray<UMaterialInterface*> UEStandardMaterials;
	UEStandardMaterials.Reserve(Materials.Num());

	for (UMaterialInterface* Material : Materials)
	{
		UMaterialInterface* UEStandardMaterial = Material;
		if (const UlilToonMaterialInstance* lilToonMaterial = UlilToonMaterialInstance::FindlilToonMaterial(Material))
		{
			if (UMaterialInterface** FoundMaterial =
				Context.UEStandardMaterialsBylilToonMaterial.Find(const_cast<UlilToonMaterialInstance*>(lilToonMaterial)))
			{
				UEStandardMaterial = *FoundMaterial;
			}
			else if (UMaterialInterface* ExternalUEStandardMaterial = FindExternalUEStandardMaterial(Context, lilToonMaterial))
			{
				Context.UEStandardMaterialsBylilToonMaterial.Add(const_cast<UlilToonMaterialInstance*>(lilToonMaterial), ExternalUEStandardMaterial);
				UEStandardMaterial = ExternalUEStandardMaterial;
			}
		}
		UEStandardMaterials.Add(UEStandardMaterial);
	}

	return UEStandardMaterials;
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
	for (const TPair<FString, USkeletalMesh*>& Pair : Context.SerializedMeshesByRenderer)
	{
		if (Pair.Value)
		{
			SkeletalMeshes.AddUnique(Pair.Value);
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
			MakeUEStandardMaterialArray(Context, ResolveCanonicalSkeletalMeshAssetMaterials(Context, SkeletalMesh)),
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

		// Another import's material or a placeholder is already finalized and must not be edited.
		if (!Context.FinalizedRenderMaterials.Contains(Material) && !IsExternalUnityReferenceObject(Context, Material))
		{
			::lilToon::Editor::FinalizeUEStandardMaterialInterfaceForRendering(Material);
			Context.FinalizedRenderMaterials.Add(Material);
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

static int32 GetUnityIDMaskUVChannel(ElilToonIDMaskSource Source)
{
	const int32 Value = static_cast<int32>(Source);
	return Value < 4 ? Value : Value - 1;
}

// ID Mask reads one value per vertex in the vertex stage. An input the renderer
// cannot read is not applied at render time; report it on the component that would show the difference.
static void ReportlilToonIDMaskInputAvailability(
	FlilToonUnityPackageImportContext& Context,
	const TArray<UMaterialInterface*>& Materials,
	UObject* Mesh,
	int32 MeshUVChannelCount,
	bool bSkinned,
	const FString& ReportLabel,
	const FUnityPrefabRendererData* RendererData)
{
	const FString UnityGuid = RendererData && RendererData->Source ? RendererData->Source->UnityGuid : FString();
	const FString UnityPath = RendererData && RendererData->Source ? RendererData->Source->UnityPath : FString();
	for (int32 SlotIndex = 0; SlotIndex < Materials.Num(); ++SlotIndex)
	{
		const UlilToonMaterialInstance* lilToonMaterial = UlilToonMaterialInstance::FindlilToonMaterial(Materials[SlotIndex]);
		if (!lilToonMaterial)
		{
			continue;
		}
		const FlilToonMaterialDefinition& Definition = lilToonMaterial->GetMaterialDefinitionRef();
		const FlilToonDissolveMaterialParameters& Dissolve = Definition.Dissolve;
		const bool bEnabled = Dissolve.bIDMaskCompile ||
			Dissolve.bIDMask1 || Dissolve.bIDMask2 || Dissolve.bIDMask3 || Dissolve.bIDMask4 ||
			Dissolve.bIDMask5 || Dissolve.bIDMask6 || Dissolve.bIDMask7 || Dissolve.bIDMask8 ||
			Dissolve.bIDMaskPrior1 || Dissolve.bIDMaskPrior2 || Dissolve.bIDMaskPrior3 || Dissolve.bIDMaskPrior4 ||
			Dissolve.bIDMaskPrior5 || Dissolve.bIDMaskPrior6 || Dissolve.bIDMaskPrior7 || Dissolve.bIDMaskPrior8;
		// Upstream compiles ID Mask out of the Lite shaders.
		if (!bEnabled || Definition.Import.ShaderProfile == ElilToonShaderProfile::Lite)
		{
			continue;
		}

		const ElilToonIDMaskSource Source = Dissolve.IDMaskFrom;
		const FString Key = FString::Printf(
			TEXT("%s|%s|%d"),
			*Mesh->GetPathName(),
			*lilToonMaterial->GetPathName(),
			static_cast<int32>(Source));
		if (Context.ReportedIDMaskInputAvailability.Contains(Key))
		{
			continue;
		}
		Context.ReportedIDMaskInputAvailability.Add(Key);

		const FString SourceName = GetEnumValueName(StaticEnum<ElilToonIDMaskSource>(), static_cast<int64>(Source));
		const FString Subject = FString::Printf(
			TEXT("%s: slot %d '%s' ID Mask source %s on %s"),
			*ReportLabel,
			SlotIndex,
			*lilToonMaterial->GetName(),
			*SourceName,
			*Mesh->GetName());
		const bool bVertexID = Source == ElilToonIDMaskSource::VertexID;
		const int32 Channel = GetUnityIDMaskUVChannel(Source);
		// Static meshes draw non-Gem/Fur slots with the UE Standard material graph, which clips
		// UV0..UV3 per pixel and reads neither UV4..UV7 nor the render vertex index.
		if (!bSkinned && !lilToonMaterial->GetCompiledMaterialSnapshot()->GetDescriptor().RequiresDedicatedStaticRaster())
		{
			if (bVertexID || Channel >= 4)
			{
				AddDiagnostic(
					Context,
					ElilToonUnityPackageDiagnosticSeverity::Warning,
					TEXT("IDMaskStaticGraphInputUnavailable"),
					Subject + TEXT(": this static mesh slot is drawn by the UE Standard material graph, which reads UV0..UV3 only, so ID Mask is not applied (nothing is hidden; ID-driven dissolve keeps its defaults)."),
					UnityGuid,
					UnityPath,
					Mesh);
			}
			else if (MeshUVChannelCount > 0 && Channel >= MeshUVChannelCount)
			{
				AddDiagnostic(
					Context,
					ElilToonUnityPackageDiagnosticSeverity::Warning,
					TEXT("IDMaskUVChannelUnavailable"),
					Subject + FString::Printf(
						TEXT(": the imported mesh has %d UV channel(s); the UE Standard material graph that draws this static mesh slot reads the last channel again in their place, so ID Mask uses those values."),
						MeshUVChannelCount),
					UnityGuid,
					UnityPath,
					Mesh);
			}
			else
			{
				AddDiagnostic(
					Context,
					ElilToonUnityPackageDiagnosticSeverity::Info,
					TEXT("IDMaskStaticGraphPerPixel"),
					Subject + TEXT(": this static mesh slot is drawn by the UE Standard material graph, which clips ID Mask per pixel; a primitive that crosses an ID boundary is cut at the interpolated UV instead of being removed whole as in Unity."),
					UnityGuid,
					UnityPath,
					Mesh);
			}
			continue;
		}
		// The dedicated raster reads VertexID as UE's render vertex index.
		if (bVertexID)
		{
			continue;
		}

		FString Reason;
		if (bSkinned && Channel >= 4)
		{
			Reason = TEXT("UE skeletal meshes carry UV0..UV3 only");
		}
		else if (MeshUVChannelCount > 0 && Channel >= MeshUVChannelCount)
		{
			Reason = FString::Printf(TEXT("the imported mesh has %d UV channel(s)"), MeshUVChannelCount);
		}
		if (!Reason.IsEmpty())
		{
			AddDiagnosticWithActions(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("IDMaskUVChannelUnavailable"),
				Subject + TEXT(": ") + Reason + TEXT(", so ID Mask is not applied (nothing is hidden; ID-driven dissolve keeps its defaults)."),
				{
					TEXT("Store the IDs in a UV channel the mesh carries (UV0..UV3 on skeletal meshes) and select it as the ID Mask source.")
				},
				UnityGuid,
				UnityPath,
				Mesh);
		}
		else if (Channel >= 4)
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Info,
				TEXT("IDMaskUVRequiresManualVertexFetch"),
				Subject + TEXT(": UV4..UV7 are read through manual vertex fetch; platforms without it do not apply ID Mask."),
				UnityGuid,
				UnityPath,
				Mesh);
		}
	}
}

namespace
{
// The physics asset for Options.bCreateQueryCollision: the mesh's own one when it has one, else one
// generated once per mesh with the engine's default body parameters and saved beside the mesh. A
// generated one is not set on the mesh, so other components of the mesh keep no physics asset.
UPhysicsAsset* ResolveQueryCollisionPhysicsAsset(FlilToonUnityPackageImportContext& Context, USkeletalMesh* SkeletalMesh)
{
	if (UPhysicsAsset* Existing = SkeletalMesh->GetPhysicsAsset())
	{
		return Existing;
	}
	if (UPhysicsAsset* const* Cached = Context.QueryCollisionPhysicsAssets.Find(SkeletalMesh))
	{
		return *Cached;
	}
	const FString PackagePath = MakeUniqueGeneratedPackagePath(
		FPackageName::GetLongPackagePath(SkeletalMesh->GetOutermost()->GetName()),
		FString(),
		FString(),
		SkeletalMesh->GetName() + TEXT("_PhysicsAsset"));
	UPhysicsAsset* PhysicsAsset = NewObject<UPhysicsAsset>(
		CreatePackage(*PackagePath),
		*GetPackageObjectName(PackagePath),
		RF_Public | RF_Standalone | RF_Transactional);
	FText Error;
	const bool bCreated = FPhysicsAssetUtils::CreateFromSkeletalMesh(
		PhysicsAsset, SkeletalMesh, FPhysAssetCreateParams(), Error, false, false);
	if (!bCreated || PhysicsAsset->SkeletalBodySetups.IsEmpty())
	{
		ObjectTools::DeleteObjectsUnchecked({ PhysicsAsset });
		Context.QueryCollisionPhysicsAssets.Add(SkeletalMesh, nullptr);
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("QueryCollisionPhysicsAssetFailed"),
			FString::Printf(TEXT("%s: no physics asset could be generated, so its components keep no collision. %s"),
				*SkeletalMesh->GetName(), *Error.ToString()),
			FString(),
			FString(),
			SkeletalMesh);
		return nullptr;
	}
	PhysicsAsset->SetPreviewMesh(SkeletalMesh);
	FAssetRegistryModule::AssetCreated(PhysicsAsset);
	PhysicsAsset->MarkPackageDirty();
	AddGeneratedAsset(Context, TEXT("QueryCollisionPhysicsAsset"), FString(), FString(), PhysicsAsset);
	Context.QueryCollisionPhysicsAssets.Add(SkeletalMesh, PhysicsAsset);
	return PhysicsAsset;
}

void ApplyQueryCollision(FlilToonUnityPackageImportContext& Context, UlilToonSkeletalMeshComponent* Component, USkeletalMesh* SkeletalMesh)
{
	if (!Context.Options.bCreateQueryCollision)
	{
		return;
	}
	UPhysicsAsset* PhysicsAsset = ResolveQueryCollisionPhysicsAsset(Context, SkeletalMesh);
	if (!PhysicsAsset)
	{
		return;
	}
	if (PhysicsAsset != SkeletalMesh->GetPhysicsAsset())
	{
		Component->SetPhysicsAsset(PhysicsAsset);
	}
	// Object-type queries find the bodies; every channel ignores them, so visibility, camera and
	// pawn traces, overlaps and movement are unchanged.
	Component->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	Component->SetCollisionObjectType(ECC_WorldDynamic);
	Component->SetCollisionResponseToAllChannels(ECR_Ignore);
	// Keep the bounds the component has without a physics asset: the mesh bounds moved by the root
	// bone, the same expression CalcMeshBound uses for fixed bounds. Physics asset bounds would follow
	// the coarse capsules and leave hair and skirts outside.
	Component->bComponentUseFixedSkelBounds = true;
}
}

void ConfigurePreviewComponent(
	FlilToonUnityPackageImportContext& Context,
	UlilToonSkeletalMeshComponent* Component,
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
	if (const auto* InitialPose = Context.SerializedMeshInitialPoses.Find(SkeletalMesh))
	{
		OutInitialBonePoses = *InitialPose;
		bApplyPrefabTransform = true;
	}
	else
	{
		OutInitialBonePoses = ResolveUnityImportedReferencePoseOverrides(
			Context,
			SkeletalMesh,
			RendererData,
			ReportLabel);
	}

	Component->SetRenderPath(ElilToonRenderPath::DedicatedReference);
	ApplyUnityPrefabTransformToPreviewComponent(
		Component,
		RendererData,
		bApplyPrefabTransform,
		TransformOriginRenderer);
	Component->SetVisibility(bVisible, true);
	Component->SetHiddenInGame(!bVisible);
	ApplyQueryCollision(Context, Component, SkeletalMesh);

	for (int32 SlotIndex = 0; SlotIndex < Materials.Num(); ++SlotIndex)
	{
		if (Materials[SlotIndex])
		{
			Component->SetMaterial(SlotIndex, Materials[SlotIndex]);
		}
	}
	const FSkeletalMeshModel* ImportedModel = SkeletalMesh->GetImportedModel();
	ReportlilToonIDMaskInputAvailability(
		Context,
		Materials,
		SkeletalMesh,
		ImportedModel && ImportedModel->LODModels.Num() > 0 ? static_cast<int32>(ImportedModel->LODModels[0].NumTexCoords) : 0,
		true,
		ReportLabel,
		RendererData);

	if (Context.Report)
	{
		FlilToonUnityPackageRendererBindingSummary Summary;
		Summary.RendererLabel = ReportLabel;
		Summary.bSkinned = true;
		Summary.bVisible = bVisible;
		Summary.MeshPath = FSoftObjectPath(SkeletalMesh);
		PopulateRendererBindingSourceSummary(Context, RendererData, Summary);
		if (RendererData && RendererData->bHasLocalTransform)
		{
			Summary.bHasUnityLocalTransform = true;
			Summary.UnityLocalPosition = RendererData->LocalPosition;
			Summary.UnityLocalRotation = RendererData->LocalRotation;
			Summary.UnityLocalScale = RendererData->LocalScale;
		}
		Summary.MaterialSlots = BuildMaterialSlotSummary(Context, Materials);
		Context.Report->RendererBindingSummaries.Add(MoveTemp(Summary));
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
	UlilToonStaticMeshComponent* Component,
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
		MakeUEStandardMaterialArray(Context, ResolveCanonicalStaticMeshAssetMaterials(Context, StaticMesh, RendererData)),
		ReportLabel,
		RendererData); }

	for (int32 SlotIndex = 0; SlotIndex < Materials.Num(); ++SlotIndex)
	{
		if (Materials[SlotIndex])
		{
			Component->SetMaterial(SlotIndex, Materials[SlotIndex]);
		}
	}
	ReportlilToonIDMaskInputAvailability(
		Context,
		Materials,
		StaticMesh,
		StaticMesh->GetNumUVChannels(0),
		false,
		ReportLabel,
		RendererData);

	if (Context.Report)
	{
		FlilToonUnityPackageRendererBindingSummary Summary;
		Summary.RendererLabel = ReportLabel;
		Summary.bSkinned = false;
		Summary.bVisible = bVisible;
		Summary.MeshPath = FSoftObjectPath(StaticMesh);
		PopulateRendererBindingSourceSummary(Context, RendererData, Summary);
		if (RendererData && RendererData->bHasLocalTransform)
		{
			Summary.bHasUnityLocalTransform = true;
			Summary.UnityLocalPosition = RendererData->LocalPosition;
			Summary.UnityLocalRotation = RendererData->LocalRotation;
			Summary.UnityLocalScale = RendererData->LocalScale;
		}
		Summary.MaterialSlots = BuildMaterialSlotSummary(Context, Materials);
		Context.Report->RendererBindingSummaries.Add(MoveTemp(Summary));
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

UNiagaraSystem* FindNiagaraSystemForUnityParticle(
	FlilToonUnityPackageImportContext& Context,
	const FUnityParticleSystemData& ParticleSystem)
{
	const FString ParticleKey = MakeUnityParticleSystemKey(ParticleSystem);
	return ParticleKey.IsEmpty() ? nullptr : Context.NiagaraSystemsByParticleKey.FindRef(ParticleKey);
}

void ConfigurePreviewNiagaraComponent(
	FlilToonUnityPackageImportContext& Context,
	UNiagaraComponent* Component,
	UNiagaraSystem* NiagaraSystem,
	const FUnityParticleSystemData& ParticleSystem,
	const FString& ReportLabel)
{
	if (!Component || !NiagaraSystem)
	{
		return;
	}

	const bool bVisible = ParticleSystem.bActive && ParticleSystem.bRendererEnabled;
	const bool bAutoActivate = ParticleSystem.bPlayOnAwake && bVisible;
	Component->SetAsset(NiagaraSystem);
	Component->SetAutoActivate(bAutoActivate);
	Component->SetActiveFlag(bAutoActivate);
	Component->SetComponentTickEnabled(bAutoActivate);
	Component->SetForceSolo(true);
	Component->SetPreviewLODDistance(true, 0.0f, 100000.0f);
	Component->SetVisibility(bVisible, true);
	Component->SetHiddenInGame(!bVisible);

	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Info,
		TEXT("NiagaraParticleComponentBound"),
		FString::Printf(TEXT("%s: %s"), *ReportLabel, *NiagaraSystem->GetName()),
		ParticleSystem.Source ? ParticleSystem.Source->UnityGuid : FString(),
		ParticleSystem.Source ? ParticleSystem.Source->UnityPath : FString(),
		NiagaraSystem);
}

}
