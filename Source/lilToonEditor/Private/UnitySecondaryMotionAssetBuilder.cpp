#include "UnitySecondaryMotionAssetBuilder.h"

#include "Animation/AnimBlueprint.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "ControlRigRuntimeAsset.h"
#include "Engine/SkeletalMesh.h"
#include "lilToonKawaiiPhysicsSchema.h"
#include "lilToonSecondaryMotion.h"
#include "lilToonSecondaryMotionControlRigBuilder.h"
#include "lilToonSecondaryMotionKawaiiPhysicsBuilder.h"
#include "lilToonSecondaryMotionPostProcessBuilder.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackageImporterLog.h"
#include "UnityPackagePathResolver.h"
#include "UnitySecondaryMotionResolver.h"
#include "UObject/Package.h"

namespace
{
ElilToonUnityPackageDiagnosticSeverity ToDiagnosticSeverity(EMessageSeverity::Type Severity)
{
	switch (Severity)
	{
	case EMessageSeverity::Error: return ElilToonUnityPackageDiagnosticSeverity::Error;
	case EMessageSeverity::Warning:
	case EMessageSeverity::PerformanceWarning: return ElilToonUnityPackageDiagnosticSeverity::Warning;
	default: return ElilToonUnityPackageDiagnosticSeverity::Info;
	}
}

/** Converts a committed secondary motion asset into CR_<name> next to it; null when conversion failed. */
UControlRigRuntimeAsset* CreateControlRig(FlilToonUnityPackageImportContext& Context, UlilToonSecondaryMotionAsset& Asset, const FString& Name,
	const FString& UnityGuid, const FString& UnityPath, const FString& SourceHash)
{
	const FString PackageName = MakeUniqueGeneratedPackagePath(FPackageName::GetLongPackagePath(Asset.GetOutermost()->GetName()), FString(), TEXT("CR_"), Name);
	TOptional<FUnityImportStepTimer> AssetTimer(InPlace, TEXT("SecondaryMotion.RigAsset"));
	UControlRigRuntimeAsset* Rig = CreateSecondaryMotionControlRigAsset(PackageName);
	AssetTimer.Reset();
	Context.TrackCreatedAsset(Rig);
	FlilToonSecondaryMotionControlRigResult Result;
	TOptional<FUnityImportStepTimer> BuildTimer(InPlace, TEXT("SecondaryMotion.RigBuild"));
	const bool bBuilt = Rig && BuildSecondaryMotionControlRig(Asset, *Rig, Result);
	BuildTimer.Reset();
	for (const FlilToonSecondaryMotionConversionMessage& Message : Result.Messages)
	{
		AddDiagnostic(Context, ToDiagnosticSeverity(Message.Severity), Message.Code, Message.Text, UnityGuid, UnityPath, &Asset);
	}
	if (!bBuilt)
	{
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("SecondaryMotionControlRigSkipped"),
			TEXT("The secondary motion asset was kept, but no Control Rig was generated from it."), UnityGuid, UnityPath, &Asset);
		Context.DiscardIncompleteAsset(Rig);
		return nullptr;
	}
	FAssetRegistryModule::AssetCreated(Rig);
	Rig->MarkPackageDirty();
	AddGeneratedAsset(Context, TEXT("SecondaryMotionControlRig"), UnityGuid, UnityPath, Rig);
	AddGuidMapping(Context, UnityGuid, UnityPath, SourceHash, Rig);
	Asset.GeneratedControlRig = FSoftObjectPath(Rig);
	Asset.MarkPackageDirty();
	AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("SecondaryMotionControlRigCreated"),
		FString::Printf(TEXT("Created a ControlRigDynamics rig with %d solver(s), %d chain(s), %d particle(s), %d collider(s), %d confiner(s) and %d link(s)."),
			Result.Solvers, Result.Chains, Result.Particles, Result.Colliders, Result.Confiners, Result.Constraints), UnityGuid, UnityPath, Rig);
	return Rig;
}

/** Wraps the rig in ABP_<name>, a post-process AnimBP next to the asset; null when it did not compile. */
UAnimBlueprint* CreatePostProcess(FlilToonUnityPackageImportContext& Context, UlilToonSecondaryMotionAsset& Asset, UControlRigRuntimeAsset& Rig,
	const FString& Name, const FString& UnityGuid, const FString& UnityPath, const FString& SourceHash)
{
	USkeleton* Skeleton = Asset.Skeleton.LoadSynchronous();
	if (!Skeleton) { return nullptr; }
	const FString PackageName = MakeUniqueGeneratedPackagePath(FPackageName::GetLongPackagePath(Asset.GetOutermost()->GetName()), FString(), TEXT("ABP_"), Name);
	UAnimBlueprint* Incomplete = nullptr;
	FString Error;
	TOptional<FUnityImportStepTimer> Timer(InPlace, TEXT("SecondaryMotion.AnimBP"));
	UAnimBlueprint* Blueprint = CreateSecondaryMotionPostProcessBlueprint(PackageName, *Skeleton, Asset.PreviewMesh.LoadSynchronous(), Rig, Incomplete, Error);
	Timer.Reset();
	if (!Blueprint)
	{
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("SecondaryMotionPostProcessSkipped"),
			Error + TEXT(" The Control Rig was kept; no mesh was changed."), UnityGuid, UnityPath, &Rig);
		Context.TrackCreatedAsset(Incomplete);
		Context.DiscardIncompleteAsset(Incomplete);
		return nullptr;
	}
	FAssetRegistryModule::AssetCreated(Blueprint);
	Blueprint->MarkPackageDirty();
	AddGeneratedAsset(Context, TEXT("SecondaryMotionPostProcessAnimBlueprint"), UnityGuid, UnityPath, Blueprint);
	AddGuidMapping(Context, UnityGuid, UnityPath, SourceHash, Blueprint);
	Asset.GeneratedPostProcessAnimBlueprint = FSoftObjectPath(Blueprint);
	Asset.MarkPackageDirty();
	return Blueprint;
}

/** Builds ABP_<name>_KawaiiPhysics, a post-process AnimBP of KawaiiPhysics nodes next to the asset; null when it was not built. */
UAnimBlueprint* CreateKawaiiPhysics(FlilToonUnityPackageImportContext& Context, UlilToonSecondaryMotionAsset& Asset, const FString& Name,
	const FString& UnityGuid, const FString& UnityPath, const FString& SourceHash)
{
	USkeleton* Skeleton = Asset.Skeleton.LoadSynchronous();
	if (!Skeleton) { return nullptr; }
	const FString PackageName = MakeUniqueGeneratedPackagePath(FPackageName::GetLongPackagePath(Asset.GetOutermost()->GetName()), FString(), TEXT("ABP_"),
		GetSecondaryMotionKawaiiPhysicsName(Name));
	FString Error;
	TOptional<FUnityImportStepTimer> Timer(InPlace, TEXT("SecondaryMotion.KawaiiPhysics"));
	UAnimBlueprint* Blueprint = CreateSecondaryMotionPostProcessAsset(PackageName, *Skeleton, Asset.PreviewMesh.LoadSynchronous(), Error);
	Context.TrackCreatedAsset(Blueprint);
	FlilToonSecondaryMotionKawaiiPhysicsResult Result;
	const bool bBuilt = Blueprint && BuildSecondaryMotionKawaiiPhysicsBlueprint(Asset, *Blueprint, Result);
	Timer.Reset();
	for (const FlilToonSecondaryMotionConversionMessage& Message : Result.Messages)
	{
		AddDiagnostic(Context, ToDiagnosticSeverity(Message.Severity), Message.Code, Message.Text, UnityGuid, UnityPath, &Asset);
	}
	if (!bBuilt)
	{
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("SecondaryMotionKawaiiPhysicsSkipped"),
			(Error.IsEmpty() ? FString() : Error + TEXT(" ")) + TEXT("The secondary motion asset was kept, but no KawaiiPhysics AnimBP was generated from it; no mesh was changed."),
			UnityGuid, UnityPath, &Asset);
		Context.DiscardIncompleteAsset(Blueprint);
		return nullptr;
	}
	FAssetRegistryModule::AssetCreated(Blueprint);
	Blueprint->MarkPackageDirty();
	AddGeneratedAsset(Context, TEXT("SecondaryMotionKawaiiPhysicsAnimBlueprint"), UnityGuid, UnityPath, Blueprint);
	AddGuidMapping(Context, UnityGuid, UnityPath, SourceHash, Blueprint);
	Asset.GeneratedKawaiiPhysicsAnimBlueprint = FSoftObjectPath(Blueprint);
	Asset.MarkPackageDirty();
	AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("SecondaryMotionKawaiiPhysicsCreated"),
		FString::Printf(TEXT("Created %d KawaiiPhysics node(s) for %d chain(s), with %d simulated bone(s), %d collision limit(s) and %d bone constraint(s)."),
			Result.Nodes, Result.Chains, Result.Bones, Result.Limits, Result.BoneConstraints), UnityGuid, UnityPath, Blueprint);
	return Blueprint;
}

/** Same ranking as the preview Blueprints: the best renderer, plus 1000 per renderer of an avatar prefab. */
int32 ScorePrefab(const FlilToonUnityPackageImportContext& Context, const FString& PrefabGuid)
{
	int32 Score = 0;
	for (const FUnityPrefabRendererData& Renderer : Context.PrefabRenderers)
	{
		if (!Renderer.Source || !Renderer.Source->UnityGuid.Equals(PrefabGuid, ESearchCase::IgnoreCase)) { continue; }
		Score = FMath::Max(Score, Renderer.Score) + (Renderer.bPrefabHasAvatarDescriptor ? 1000 : 0);
	}
	return Score;
}

struct FPostProcessCandidate
{
	UlilToonSecondaryMotionAsset* Asset = nullptr;
	UAnimBlueprint* Blueprint = nullptr;
	FString UnityGuid;
	FString UnityPath;
	int32 Score = 0;
	int32 SummaryIndex = INDEX_NONE;
	ElilToonSecondaryMotionConverter Converter = ElilToonSecondaryMotionConverter::ControlRigDynamics;
};

/**
 * Gives each target mesh one post-process AnimBP. A mesh moved by several prefabs or scenes
 * (variants, outfits, sample scenes) gets the setup that moves most of its bones, then a prefab's
 * over a scene's, then the primary prefab's. A post-process AnimBP that was not generated is kept.
 * Runs after every rig and AnimBP compiled, so that a failure never leaves a mesh half edited.
 */
void AssignPostProcessBlueprints(FlilToonUnityPackageImportContext& Context, const TArray<FPostProcessCandidate>& Candidates)
{
	TMap<USkeletalMesh*, TArray<TPair<int32, FlilToonSecondaryMotionMeshNeeds>>> ByMesh;
	TArray<int32> MovedMeshes;
	MovedMeshes.Init(0, Candidates.Num());
	for (int32 Index = 0; Index < Candidates.Num(); ++Index)
	{
		for (const TSoftObjectPtr<USkeletalMesh>& Target : Candidates[Index].Asset->TargetMeshes)
		{
			USkeletalMesh* Mesh = Target.LoadSynchronous();
			if (!Mesh) { continue; }
			const bool bChainBoneSockets = Candidates[Index].Converter == ElilToonSecondaryMotionConverter::KawaiiPhysics;
			FlilToonSecondaryMotionMeshNeeds Needs = GetSecondaryMotionMeshNeeds(*Candidates[Index].Asset, *Mesh, bChainBoneSockets);
			if (Needs.bMoved) { ByMesh.FindOrAdd(Mesh).Emplace(Index, MoveTemp(Needs)); }
		}
	}
	TArray<USkeletalMesh*> Meshes;
	ByMesh.GenerateKeyArray(Meshes);
	Meshes.Sort([](const USkeletalMesh& A, const USkeletalMesh& B) { return A.GetPathName() < B.GetPathName(); });
	for (USkeletalMesh* Mesh : Meshes)
	{
		TArray<TPair<int32, FlilToonSecondaryMotionMeshNeeds>>& Options = ByMesh[Mesh];
		Options.StableSort([&Candidates](const TPair<int32, FlilToonSecondaryMotionMeshNeeds>& A, const TPair<int32, FlilToonSecondaryMotionMeshNeeds>& B)
		{
			if (A.Value.MovedBones != B.Value.MovedBones) { return A.Value.MovedBones > B.Value.MovedBones; }
			// A Scene often just places a prefab; on a tie the prefab's own setup wins.
			const bool bPrefabA = Candidates[A.Key].UnityPath.EndsWith(TEXT(".prefab"), ESearchCase::IgnoreCase);
			const bool bPrefabB = Candidates[B.Key].UnityPath.EndsWith(TEXT(".prefab"), ESearchCase::IgnoreCase);
			return bPrefabA != bPrefabB ? bPrefabA : Candidates[A.Key].Score > Candidates[B.Key].Score;
		});
		const FPostProcessCandidate& Chosen = Candidates[Options[0].Key];
		const FlilToonSecondaryMotionMeshNeeds& Needs = Options[0].Value;
		UClass* Existing = Mesh->GetPostProcessAnimBlueprint();
		if (Existing && !IsGeneratedSecondaryMotionPostProcess(Existing))
		{
			const FString Hint = Chosen.Converter == ElilToonSecondaryMotionConverter::KawaiiPhysics
				? FString::Printf(TEXT("Copy the KawaiiPhysics nodes of %s into it"), *Chosen.Blueprint->GetName())
				: FString::Printf(TEXT("Add a Control Rig node running %s to it"), *Chosen.Asset->GeneratedControlRig.GetAssetName());
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("SecondaryMotionPostProcessConflict"),
				FString::Printf(TEXT("%s already uses post-process AnimBP %s, which was kept. %s for secondary motion."),
					*Mesh->GetName(), *Existing->GetName(), *Hint), Chosen.UnityGuid, Chosen.UnityPath, Mesh);
			continue;
		}
		if (Options.Num() > 1)
		{
			TArray<FString> Others;
			// Package paths: a Scene and a prefab of the same name produce AnimBPs of the same name.
			for (int32 Index = 1; Index < Options.Num(); ++Index) { Others.Add(Candidates[Options[Index].Key].Blueprint->GetPackage()->GetName()); }
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("SecondaryMotionMeshShared"),
				FString::Printf(TEXT("%s is moved by %d prefabs or scenes; it uses %s, which moves %d of its bones. Not assigned: %s."),
					*Mesh->GetName(), Options.Num(), *Chosen.Blueprint->GetPackage()->GetName(), Needs.MovedBones, *FString::Join(Others, TEXT(", "))), Chosen.UnityGuid, Chosen.UnityPath, Mesh);
		}
		if (!Needs.MissingBones.IsEmpty())
		{
			TArray<FString> Names;
			for (const FName Bone : Needs.MissingBones) { Names.Add(Bone.ToString()); }
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("SecondaryMotionColliderBoneMissing"),
				FString::Printf(TEXT("%s does not have collider bone(s) %s; those colliders stay at the reference pose on this mesh."),
					*Mesh->GetName(), *FString::Join(Names, TEXT(", "))), Chosen.UnityGuid, Chosen.UnityPath, Mesh);
		}
		const FlilToonSecondaryMotionMeshEdit Edit = AssignSecondaryMotionPostProcess(*Mesh, Chosen.Blueprint->GeneratedClass, Needs.SocketBones);
		Context.RollbackActions.Add([Edit]() { Edit.Revert(); });
		++MovedMeshes[Options[0].Key];
		const FString Sockets = Edit.AddedSockets.IsEmpty() ? FString() : FString::Printf(TEXT(", with %d always-animated collider socket(s)"), Edit.AddedSockets.Num());
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("SecondaryMotionPostProcessAssigned"),
			FString::Printf(TEXT("%s now runs %s as its post-process AnimBP%s."), *Mesh->GetName(), *Chosen.Blueprint->GetName(), *Sockets),
			Chosen.UnityGuid, Chosen.UnityPath, Mesh);
	}
	for (int32 Index = 0; Index < Candidates.Num(); ++Index)
	{
		const FPostProcessCandidate& Candidate = Candidates[Index];
		if (MovedMeshes[Index] == 0)
		{
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("SecondaryMotionPostProcessUnassigned"),
				FString::Printf(TEXT("%s was not assigned: no target mesh evaluates its bones, or each one went to another prefab."), *Candidate.Blueprint->GetName()),
				Candidate.UnityGuid, Candidate.UnityPath, Candidate.Blueprint);
		}
		if (Context.Report && Context.Report->SecondaryMotionSummaries.IsValidIndex(Candidate.SummaryIndex))
		{
			Context.Report->SecondaryMotionSummaries[Candidate.SummaryIndex].AssignedMeshes = MovedMeshes[Index];
		}
	}
}
}

bool ImportUnitySecondaryMotionAssets(FlilToonUnityPackageImportContext& Context, FlilToonImportProgress EnterProgress)
{
	TArray<FUnitySecondaryMotionPlan> Plans;
	TArray<FUnitySecondaryMotionMessage> Messages;
	{
		FUnityImportStepTimer Timer(TEXT("SecondaryMotion.Plans"));
		BuildUnitySecondaryMotionPlans(Context, Plans, Messages);
	}
	for (const FUnitySecondaryMotionMessage& Message : Messages)
	{
		AddDiagnostic(Context, Message.Severity, Message.Code, Message.Message, Message.UnityGuid, Message.UnityPath);
	}
	TMap<FString, int32> PlansPerPrefab;
	for (const FUnitySecondaryMotionPlan& Plan : Plans) { ++PlansPerPrefab.FindOrAdd(Plan.PrefabGuid); }
	TArray<FPostProcessCandidate> Candidates;
	const ElilToonSecondaryMotionConverter Converter = Context.Options.SecondaryMotionConverter;
	bool bConvert = Context.Options.bCreateSecondaryMotionControlRig;
	FString Unavailable;
	if (bConvert && !Plans.IsEmpty() && Converter == ElilToonSecondaryMotionConverter::KawaiiPhysics && !lilToon::KawaiiPhysics::IsAvailable(&Unavailable))
	{
		// Reported once; the data assets can be converted from their context menu once KawaiiPhysics is enabled.
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("SecondaryMotionKawaiiPhysicsUnavailable"),
			Unavailable + TEXT(" Only the secondary motion data assets were created; convert them to KawaiiPhysics from their context menu once it is available."));
		bConvert = false;
	}

	for (FUnitySecondaryMotionPlan& Plan : Plans)
	{
		const FString PrefabName = FPaths::GetBaseFilename(Plan.PrefabPath);
		if (!EnterProgress(0.f, FText::FromString(TEXT("Creating secondary motion: ") + PrefabName))) { return false; }
		const FUnityPackageFileEntry* const* Entry = Context.EntriesByGuid.Find(Plan.PrefabGuid);

		// Fill and validate a transient object first; only a valid result becomes a package.
		UlilToonSecondaryMotionAsset* Asset = NewObject<UlilToonSecondaryMotionAsset>(GetTransientPackage());
		Asset->Skeleton = Plan.Skeleton;
		for (USkeletalMesh* Mesh : Plan.Meshes) { Asset->TargetMeshes.Add(Mesh); }
		Asset->PreviewMesh = Plan.Meshes.IsEmpty() ? nullptr : Plan.Meshes[0];
		Asset->SourceAssetGuid = Plan.PrefabGuid;
		Asset->SourceAssetPath = Plan.PrefabPath;
		Asset->Sources = MoveTemp(Plan.Sources);
		Asset->Chains = MoveTemp(Plan.Chains);
		Asset->Colliders = MoveTemp(Plan.Colliders);
		Asset->Links = MoveTemp(Plan.Links);
		Asset->Unsupported = MoveTemp(Plan.Unsupported);
		Asset->ImportedContentHash = Asset->ComputeContentHash();
		TArray<FText> Errors;
		if (!Asset->Validate(Errors))
		{
			TArray<FString> Lines;
			for (const FText& Error : Errors) { Lines.Add(Error.ToString()); }
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Error, TEXT("SecondaryMotionAssetInvalid"),
				TEXT("The resolved secondary motion setup was not saved: ") + FString::Join(Lines, TEXT(" ")), Plan.PrefabGuid, Plan.PrefabPath);
			Asset->MarkAsGarbage();
			continue;
		}

		FString Name = PrefabName + TEXT("_SecondaryMotion");
		if (PlansPerPrefab[Plan.PrefabGuid] > 1) { Name += TEXT("_") + Plan.Skeleton->GetName(); }
		const FString SourceSubPath = Entry && *Entry ? MakeUnitySourceSubPath(Context, **Entry, FString()) : FString();
		const FString SubPath = SourceSubPath.IsEmpty() ? TEXT("SecondaryMotion") : SourceSubPath / TEXT("SecondaryMotion");
		const FString PackageName = MakeLongPackagePath(Context.DestinationRoot, SubPath, TEXT("DA_"), Name);
		UPackage* Package = CreatePackage(*PackageName);
		Asset->Rename(*GetPackageObjectName(PackageName), Package, REN_DontCreateRedirectors | REN_NonTransactional);
		Asset->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
		Asset->PostEditChange();
		FAssetRegistryModule::AssetCreated(Asset);
		Package->MarkPackageDirty();
		AddGeneratedAsset(Context, TEXT("SecondaryMotion"), Plan.PrefabGuid, Plan.PrefabPath, Asset);
		const FString SourceHash = Entry && *Entry ? (*Entry)->AssetHash : FString();
		AddGuidMapping(Context, Plan.PrefabGuid, Plan.PrefabPath, SourceHash, Asset);

		int32 SimulatedBones = 0;
		for (const FlilToonSecondaryMotionChain& Chain : Asset->Chains)
		{
			for (const FlilToonSecondaryMotionChainBone& Bone : Chain.Bones) { SimulatedBones += !Bone.Parent.IsNone() ? 1 : 0; }
		}
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("SecondaryMotionImported"),
			FString::Printf(TEXT("Saved %d chain(s) (%d moving element(s)), %d collider(s) and %d link(s) for skeleton %s from %d component(s)."),
				Asset->Chains.Num(), SimulatedBones, Asset->Colliders.Num(), Asset->Links.Num(), *Plan.Skeleton->GetName(), Asset->Sources.Num()),
			Plan.PrefabGuid, Plan.PrefabPath, Asset);
		if (Context.Report)
		{
			FlilToonUnityPackageSecondaryMotionSummary& Summary = Context.Report->SecondaryMotionSummaries.AddDefaulted_GetRef();
			Summary.UnityGuid = Plan.PrefabGuid;
			Summary.UnityPath = Plan.PrefabPath;
			Summary.Asset = FSoftObjectPath(Asset);
			Summary.Skeleton = Plan.Skeleton->GetPathName();
			Summary.SourceComponents = Asset->Sources.Num();
			Summary.Chains = Asset->Chains.Num();
			Summary.SimulatedBones = SimulatedBones;
			Summary.Colliders = Asset->Colliders.Num();
			Summary.Links = Asset->Links.Num();
			Summary.UnsupportedSettings = Asset->Unsupported.Num();
			Summary.SkippedComponents = Plan.SkippedComponents;
		}

		if (bConvert)
		{
			UControlRigRuntimeAsset* Rig = nullptr;
			UAnimBlueprint* Blueprint = nullptr;
			if (Converter == ElilToonSecondaryMotionConverter::KawaiiPhysics)
			{
				if (!EnterProgress(0.f, FText::FromString(TEXT("Creating secondary motion KawaiiPhysics AnimBP: ") + PrefabName))) { return false; }
				Blueprint = CreateKawaiiPhysics(Context, *Asset, Name, Plan.PrefabGuid, Plan.PrefabPath, SourceHash);
			}
			else
			{
				if (!EnterProgress(0.f, FText::FromString(TEXT("Creating secondary motion Control Rig: ") + PrefabName))) { return false; }
				Rig = CreateControlRig(Context, *Asset, Name, Plan.PrefabGuid, Plan.PrefabPath, SourceHash);
				Blueprint = Rig ? CreatePostProcess(Context, *Asset, *Rig, Name, Plan.PrefabGuid, Plan.PrefabPath, SourceHash) : nullptr;
			}
			const int32 SummaryIndex = Context.Report ? Context.Report->SecondaryMotionSummaries.Num() - 1 : INDEX_NONE;
			if (Context.Report)
			{
				FlilToonUnityPackageSecondaryMotionSummary& Summary = Context.Report->SecondaryMotionSummaries.Last();
				Summary.Converter = GetSecondaryMotionConverterName(Converter);
				Summary.ControlRig = FSoftObjectPath(Rig);
				Summary.PostProcessAnimBlueprint = FSoftObjectPath(Blueprint);
			}
			if (Blueprint) { Candidates.Add({Asset, Blueprint, Plan.PrefabGuid, Plan.PrefabPath, ScorePrefab(Context, Plan.PrefabGuid), SummaryIndex, Converter}); }
		}
	}
	// Meshes are edited last, once every rig and AnimBP has compiled.
	if (!Candidates.IsEmpty())
	{
		if (!EnterProgress(0.f, FText::FromString(TEXT("Assigning secondary motion to meshes")))) { return false; }
		FUnityImportStepTimer Timer(TEXT("SecondaryMotion.Assign"));
		AssignPostProcessBlueprints(Context, Candidates);
	}
	return true;
}
