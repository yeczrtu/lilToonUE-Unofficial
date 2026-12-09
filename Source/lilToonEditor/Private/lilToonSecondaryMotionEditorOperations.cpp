#include "lilToonSecondaryMotionEditorOperations.h"

#include "Animation/AnimBlueprint.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "ControlRigRuntimeAsset.h"
#include "Engine/SkeletalMesh.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "lilToonSecondaryMotion.h"
#include "lilToonSecondaryMotionKawaiiPhysicsBuilder.h"
#include "lilToonSecondaryMotionPostProcessBuilder.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "ObjectTools.h"
#include "ScopedTransaction.h"
#include "UnityPackagePathResolver.h"
#include "UObject/Package.h"

namespace
{
void AddMessage(FlilToonSecondaryMotionOperationResult& Result, EMessageSeverity::Type Severity, const TCHAR* Code, const FString& Text)
{
	Result.Messages.Add({Severity, Code, Text});
}

/** Folder and base name for generated assets: next to the data asset, without its DA_ prefix. */
void GetOutputNames(const UlilToonSecondaryMotionAsset& Asset, FString& OutFolder, FString& OutBaseName)
{
	OutFolder = FPackageName::GetLongPackagePath(Asset.GetOutermost()->GetName());
	OutBaseName = Asset.GetName();
	OutBaseName.RemoveFromStart(TEXT("DA_"));
}

void Discard(UObject* Object)
{
	if (IsValid(Object))
	{
		Object->ClearFlags(RF_Public | RF_Standalone);
		Object->MarkAsGarbage();
	}
}

/**
 * The generated KawaiiPhysics AnimBP that converting rebuilds in place: only one made for the
 * asset's current skeleton. One made for an earlier skeleton is returned in OutOtherSkeleton
 * and kept as it is, for the meshes of that skeleton that run it.
 */
UAnimBlueprint* FindRebuildableKawaiiPhysicsBlueprint(const UlilToonSecondaryMotionAsset& Asset, UAnimBlueprint** OutOtherSkeleton = nullptr)
{
	UAnimBlueprint* Blueprint = Cast<UAnimBlueprint>(Asset.GeneratedKawaiiPhysicsAnimBlueprint.TryLoad());
	if (Blueprint && Blueprint->TargetSkeleton != Asset.Skeleton.LoadSynchronous())
	{
		if (OutOtherSkeleton) { *OutOtherSkeleton = Blueprint; }
		return nullptr;
	}
	return Blueprint;
}
}

UControlRigRuntimeAsset* FindEditedSecondaryMotionControlRig(const UlilToonSecondaryMotionAsset& Asset)
{
	UControlRigRuntimeAsset* Rig = Cast<UControlRigRuntimeAsset>(Asset.GeneratedControlRig.TryLoad());
	return Rig && IsSecondaryMotionControlRigEdited(*Rig) ? Rig : nullptr;
}

FlilToonSecondaryMotionOperationResult ConvertSecondaryMotionAsset(UlilToonSecondaryMotionAsset& Asset)
{
	FlilToonSecondaryMotionOperationResult Result;
	// A scratch rig takes any failure, so that an existing rig is only rebuilt once the conversion works.
	UControlRigRuntimeAsset* Scratch = CreateSecondaryMotionControlRigAsset(
		TEXT("/Temp/lilToonSecondaryMotion/CR_") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	if (!Scratch)
	{
		AddMessage(Result, EMessageSeverity::Error, TEXT("SecondaryMotionConvertFailed"), TEXT("Could not create a Control Rig."));
		return Result;
	}
	FlilToonSecondaryMotionControlRigResult Trial;
	const bool bWorks = BuildSecondaryMotionControlRig(Asset, *Scratch, Trial);
	Discard(Scratch);
	if (!bWorks)
	{
		Result.Messages = MoveTemp(Trial.Messages);
		return Result;
	}

	FString Folder, BaseName;
	GetOutputNames(Asset, Folder, BaseName);
	UControlRigRuntimeAsset* Rig = Cast<UControlRigRuntimeAsset>(Asset.GeneratedControlRig.TryLoad());
	const bool bNewRig = !Rig;
	if (bNewRig) { Rig = CreateSecondaryMotionControlRigAsset(MakeUniqueGeneratedPackagePath(Folder, FString(), TEXT("CR_"), BaseName)); }
	FlilToonSecondaryMotionControlRigResult Built;
	if (!Rig || !BuildSecondaryMotionControlRig(Asset, *Rig, Built))
	{
		Result.Messages = MoveTemp(Built.Messages);
		AddMessage(Result, EMessageSeverity::Error, TEXT("SecondaryMotionConvertFailed"), TEXT("The Control Rig could not be rebuilt."));
		if (bNewRig) { Discard(Rig); }
		return Result;
	}
	Result.Messages = MoveTemp(Built.Messages);
	if (bNewRig) { FAssetRegistryModule::AssetCreated(Rig); }
	Rig->MarkPackageDirty();
	AddMessage(Result, EMessageSeverity::Info, TEXT("SecondaryMotionControlRigCreated"),
		FString::Printf(TEXT("%s %s: %d solver(s), %d chain(s), %d particle(s), %d collider(s), %d confiner(s), %d link(s)."),
			bNewRig ? TEXT("Created") : TEXT("Rebuilt"), *Rig->GetName(), Built.Solvers, Built.Chains, Built.Particles, Built.Colliders, Built.Confiners, Built.Constraints));

	UAnimBlueprint* Blueprint = Cast<UAnimBlueprint>(Asset.GeneratedPostProcessAnimBlueprint.TryLoad());
	if (Blueprint)
	{
		// The rig changed under the AnimBP; recompile it so that its node picks up the new rig.
		FKismetEditorUtilities::CompileBlueprint(Blueprint);
	}
	else if (USkeleton* Skeleton = Asset.Skeleton.LoadSynchronous())
	{
		UAnimBlueprint* Incomplete = nullptr;
		FString Error;
		Blueprint = CreateSecondaryMotionPostProcessBlueprint(MakeUniqueGeneratedPackagePath(Folder, FString(), TEXT("ABP_"), BaseName),
			*Skeleton, Asset.PreviewMesh.LoadSynchronous(), *Rig, Incomplete, Error);
		if (Blueprint)
		{
			FAssetRegistryModule::AssetCreated(Blueprint);
			Blueprint->MarkPackageDirty();
			AddMessage(Result, EMessageSeverity::Info, TEXT("SecondaryMotionPostProcessCreated"), TEXT("Created ") + Blueprint->GetName() + TEXT("."));
		}
		else
		{
			Discard(Incomplete);
			AddMessage(Result, EMessageSeverity::Warning, TEXT("SecondaryMotionPostProcessSkipped"), Error);
		}
	}
	Asset.Modify();
	Asset.GeneratedControlRig = FSoftObjectPath(Rig);
	Asset.GeneratedPostProcessAnimBlueprint = FSoftObjectPath(Blueprint);
	Asset.MarkPackageDirty();
	Result.bSucceeded = true;
	Result.Rig = Rig;
	Result.Blueprint = Blueprint;
	return Result;
}

UAnimBlueprint* FindEditedSecondaryMotionKawaiiPhysicsBlueprint(const UlilToonSecondaryMotionAsset& Asset)
{
	UAnimBlueprint* Blueprint = FindRebuildableKawaiiPhysicsBlueprint(Asset);
	return Blueprint && IsSecondaryMotionKawaiiPhysicsEdited(*Blueprint) ? Blueprint : nullptr;
}

FlilToonSecondaryMotionOperationResult ConvertSecondaryMotionAssetToKawaiiPhysics(UlilToonSecondaryMotionAsset& Asset)
{
	FlilToonSecondaryMotionOperationResult Result;
	USkeleton* Skeleton = Asset.Skeleton.LoadSynchronous();
	if (!Skeleton)
	{
		AddMessage(Result, EMessageSeverity::Error, TEXT("SecondaryMotionConvertFailed"), TEXT("The target skeleton could not be loaded."));
		return Result;
	}
	USkeletalMesh* PreviewMesh = Asset.PreviewMesh.LoadSynchronous();
	FString Error;
	// A scratch AnimBP takes any failure, so that an existing one is only rebuilt once the conversion works.
	UAnimBlueprint* Scratch = CreateSecondaryMotionPostProcessAsset(
		TEXT("/Temp/lilToonSecondaryMotion/ABP_") + FGuid::NewGuid().ToString(EGuidFormats::Digits), *Skeleton, PreviewMesh, Error);
	if (!Scratch)
	{
		AddMessage(Result, EMessageSeverity::Error, TEXT("SecondaryMotionConvertFailed"), Error);
		return Result;
	}
	FlilToonSecondaryMotionKawaiiPhysicsResult Trial;
	const bool bWorks = BuildSecondaryMotionKawaiiPhysicsBlueprint(Asset, *Scratch, Trial);
	Discard(Scratch);
	if (!bWorks)
	{
		Result.Messages = MoveTemp(Trial.Messages);
		return Result;
	}

	FString Folder, BaseName;
	GetOutputNames(Asset, Folder, BaseName);
	UAnimBlueprint* OtherSkeleton = nullptr;
	UAnimBlueprint* Blueprint = FindRebuildableKawaiiPhysicsBlueprint(Asset, &OtherSkeleton);
	const bool bNew = !Blueprint;
	if (bNew)
	{
		Blueprint = CreateSecondaryMotionPostProcessAsset(MakeUniqueGeneratedPackagePath(Folder, FString(), TEXT("ABP_"), GetSecondaryMotionKawaiiPhysicsName(BaseName)),
			*Skeleton, PreviewMesh, Error);
	}
	FlilToonSecondaryMotionKawaiiPhysicsResult Built;
	if (!Blueprint || !BuildSecondaryMotionKawaiiPhysicsBlueprint(Asset, *Blueprint, Built))
	{
		Result.Messages = MoveTemp(Built.Messages);
		AddMessage(Result, EMessageSeverity::Error, TEXT("SecondaryMotionConvertFailed"), TEXT("The KawaiiPhysics AnimBP could not be rebuilt. ") + Error);
		if (bNew) { Discard(Blueprint); }
		return Result;
	}
	Result.Messages = MoveTemp(Built.Messages);
	if (OtherSkeleton)
	{
		AddMessage(Result, EMessageSeverity::Info, TEXT("SecondaryMotionKawaiiPhysicsSkeletonChanged"),
			FString::Printf(TEXT("%s was made for skeleton %s, not %s; it was left unchanged for the meshes that run it, and %s was created instead."),
				*OtherSkeleton->GetName(), OtherSkeleton->TargetSkeleton ? *OtherSkeleton->TargetSkeleton->GetName() : TEXT("(none)"), *Skeleton->GetName(),
				*Blueprint->GetName()));
	}
	if (bNew) { FAssetRegistryModule::AssetCreated(Blueprint); }
	Blueprint->MarkPackageDirty();
	AddMessage(Result, EMessageSeverity::Info, TEXT("SecondaryMotionKawaiiPhysicsCreated"),
		FString::Printf(TEXT("%s %s: %d KawaiiPhysics node(s) for %d chain(s), %d simulated bone(s), %d collision limit(s), %d bone constraint(s)."),
			bNew ? TEXT("Created") : TEXT("Rebuilt"), *Blueprint->GetName(), Built.Nodes, Built.Chains, Built.Bones, Built.Limits, Built.BoneConstraints));
	Asset.Modify();
	Asset.GeneratedKawaiiPhysicsAnimBlueprint = FSoftObjectPath(Blueprint);
	Asset.MarkPackageDirty();
	Result.bSucceeded = true;
	Result.Blueprint = Blueprint;
	return Result;
}

TArray<USkeletalMesh*> FindForeignPostProcessMeshes(const UlilToonSecondaryMotionAsset& Asset, ElilToonSecondaryMotionConverter Converter)
{
	TArray<USkeletalMesh*> Meshes;
	const UAnimBlueprint* Blueprint = Cast<UAnimBlueprint>(Asset.GetGeneratedPostProcess(Converter).TryLoad());
	const bool bChainBoneSockets = Converter == ElilToonSecondaryMotionConverter::KawaiiPhysics;
	for (const TSoftObjectPtr<USkeletalMesh>& Target : Asset.TargetMeshes)
	{
		USkeletalMesh* Mesh = Target.LoadSynchronous();
		UClass* Existing = Mesh ? Mesh->GetPostProcessAnimBlueprint() : nullptr;
		if (Existing && (!Blueprint || Existing != Blueprint->GeneratedClass) && !IsGeneratedSecondaryMotionPostProcess(Existing)
			&& GetSecondaryMotionMeshNeeds(Asset, *Mesh, bChainBoneSockets).bMoved)
		{
			Meshes.Add(Mesh);
		}
	}
	return Meshes;
}

FlilToonSecondaryMotionOperationResult AssignSecondaryMotionAsset(UlilToonSecondaryMotionAsset& Asset, bool bReplaceForeign, ElilToonSecondaryMotionConverter Converter)
{
	FlilToonSecondaryMotionOperationResult Result;
	UAnimBlueprint* Blueprint = Cast<UAnimBlueprint>(Asset.GetGeneratedPostProcess(Converter).TryLoad());
	const bool bChainBoneSockets = Converter == ElilToonSecondaryMotionConverter::KawaiiPhysics;
	if (!Blueprint || !Blueprint->GeneratedClass)
	{
		AddMessage(Result, EMessageSeverity::Error, TEXT("SecondaryMotionPostProcessMissing"),
			Asset.GetName() + (bChainBoneSockets ? TEXT(" has no KawaiiPhysics AnimBP; convert it to KawaiiPhysics first.")
				: TEXT(" has no post-process AnimBP; convert it to Control Rig Dynamics first.")));
		return Result;
	}
	const FScopedTransaction Transaction(NSLOCTEXT("lilToonUE", "AssignSecondaryMotionTransaction", "Assign Secondary Motion"));
	for (const TSoftObjectPtr<USkeletalMesh>& Target : Asset.TargetMeshes)
	{
		USkeletalMesh* Mesh = Target.LoadSynchronous();
		if (!Mesh) { continue; }
		const FlilToonSecondaryMotionMeshNeeds Needs = GetSecondaryMotionMeshNeeds(Asset, *Mesh, bChainBoneSockets);
		if (!Needs.bMoved)
		{
			AddMessage(Result, EMessageSeverity::Info, TEXT("SecondaryMotionMeshNotMoved"), Mesh->GetName() + TEXT(" evaluates none of the simulated bones; left unchanged."));
			continue;
		}
		UClass* Existing = Mesh->GetPostProcessAnimBlueprint();
		if (Existing && Existing != Blueprint->GeneratedClass && !IsGeneratedSecondaryMotionPostProcess(Existing) && !bReplaceForeign)
		{
			AddMessage(Result, EMessageSeverity::Warning, TEXT("SecondaryMotionPostProcessConflict"),
				FString::Printf(TEXT("%s keeps its post-process AnimBP %s."), *Mesh->GetName(), *Existing->GetName()));
			continue;
		}
		const FlilToonSecondaryMotionMeshEdit Edit = AssignSecondaryMotionPostProcess(*Mesh, Blueprint->GeneratedClass, Needs.SocketBones);
		++Result.AssignedMeshes;
		AddMessage(Result, EMessageSeverity::Info, TEXT("SecondaryMotionPostProcessAssigned"),
			FString::Printf(TEXT("%s now runs %s (%d socket(s) added)."), *Mesh->GetName(), *Blueprint->GetName(), Edit.AddedSockets.Num()));
	}
	Result.bSucceeded = true;
	Result.Blueprint = Blueprint;
	return Result;
}
