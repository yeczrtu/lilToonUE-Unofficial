#include "UnityHumanoidRetargetBuilder.h"
#include "UnityHumanoidSkeleton.h"

#include "UnityPackageDiagnostics.h"
#include "UnityPackagePathResolver.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "lilToonUnityAnimationImportData.h"
#include "Animation/Skeleton.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/PackageName.h"
#include "Rig/IKRigProcessor.h"
#include "Rig/Solvers/IKRigFullBodyIK.h"
#include "RigEditor/IKRigController.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

bool BuildUnityHumanoidRetargetPlan(
	const FlilToonUnityPackageImportContext& Context, const FString& SourceGuid,
	const USkeletalMesh& Mesh, FUnityHumanoidRetargetPlan& OutPlan, FString& OutReason)
{
	OutPlan = {};
	FUnityHumanoidSkeletonPlan Skeleton;
	if (!BuildUnityHumanoidSkeletonPlan(Context, SourceGuid, Mesh, Skeleton, OutReason)) { return false; }
	OutPlan.BoneIndices = Skeleton.BoneIndices;
	OutPlan.Chains = Skeleton.Chains;
	OutPlan.PreferredAngles = Skeleton.PreferredAngles;
	OutPlan.APose = Skeleton.LocalPose;
	const auto& Global = Skeleton.GlobalPose;
	const FVector Up = (Global[Skeleton.BoneIndices[TEXT("Head")]].GetLocation() - Global[Skeleton.BoneIndices[TEXT("Hips")]].GetLocation()).GetSafeNormal();
	const FVector Across = Global[Skeleton.BoneIndices[TEXT("RightUpperArm")]].GetLocation() - Global[Skeleton.BoneIndices[TEXT("LeftUpperArm")]].GetLocation();
	const FVector Right = FVector::VectorPlaneProject(Across, Up).GetSafeNormal();
	for (const FUnityHumanoidLimb& Limb : GetUnityHumanoidLimbs())
	{
		if (!Limb.bArm) { continue; }
		const int32 Upper = Skeleton.BoneIndices[Limb.Upper], Lower = Skeleton.BoneIndices[Limb.Lower];
		const FVector Proximal = (Global[Lower].GetLocation() - Global[Upper].GetLocation()).GetSafeNormal();
		const double Side = FString(Limb.Chain).StartsWith(TEXT("Left")) ? -1.0 : 1.0;
		const FVector TargetDirection = (Side * Right - Up).GetSafeNormal();
		const FQuat Rotation = FQuat::FindBetweenNormals(Proximal, TargetDirection) * Global[Upper].GetRotation();
		const int32 Parent = Mesh.GetRefSkeleton().GetParentIndex(Upper);
		OutPlan.APose[Upper].SetRotation((Global[Parent].GetRotation().Inverse() * Rotation).GetNormalized());
	}
	return true;
}

namespace
{
bool ConfigureRig(UIKRigDefinition* Rig, USkeletalMesh* Mesh, const FUnityHumanoidRetargetPlan& Plan)
{
	UIKRigController* Controller = UIKRigController::GetController(Rig);
	const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
	const FName Hips = Ref.GetBoneName(Plan.BoneIndices[TEXT("Hips")]);
	if (!Controller || !Controller->SetSkeletalMesh(Mesh) || !Controller->SetRetargetRoot(Hips) ||
		!Controller->SetRootMotionBone(Ref.GetBoneName(0))) { return false; }
	const int32 SolverIndex = Controller->AddSolver(FIKRigFullBodyIKSolver::StaticStruct());
	if (SolverIndex == INDEX_NONE || !Controller->SetStartBone(Hips, SolverIndex)) { return false; }
	for (const FBoneChain& Chain : Plan.Chains)
	{
		if (!Chain.IKGoalName.IsNone())
		{
			if (Controller->AddNewGoal(Chain.IKGoalName, Chain.EndBone.BoneName) != Chain.IKGoalName ||
				!Controller->ConnectGoalToSolver(Chain.IKGoalName, SolverIndex)) { return false; }
		}
		if (Controller->AddRetargetChain(Chain.ChainName, Chain.StartBone.BoneName, Chain.EndBone.BoneName, Chain.IKGoalName) != Chain.ChainName)
		{ return false; }
	}
	// UE draws goal cubes through the full bone transform, including FBX unit scale.
	// Compensate in viewport settings so resetting goals keeps the correction and
	// the reference transforms used by the solver remain untouched.
	const TArray<UIKRigEffectorGoal*> Goals = Controller->GetAllGoals();
	double MaxGoalScale = 0.0;
	for (const UIKRigEffectorGoal* Goal : Goals)
	{
		MaxGoalScale = FMath::Max(MaxGoalScale, Goal->InitialTransform.GetScale3D().GetAbsMax());
	}
	Rig->GoalSize = FMath::Max(0.01f, static_cast<float>(Rig->GoalSize / MaxGoalScale));
	for (UIKRigEffectorGoal* Goal : Goals)
	{
		Goal->SizeMultiplier = static_cast<float>(MaxGoalScale / Goal->InitialTransform.GetScale3D().GetAbsMax());
	}
	UIKRigFBIKController* Solver = Cast<UIKRigFBIKController>(Controller->GetSolverController(SolverIndex));
	if (!Solver) { return false; }
	FIKRigFBIKSettings SolverSettings = Solver->GetSolverSettings();
	SolverSettings.RootBehavior = EPBIKRootBehavior::Free;
	SolverSettings.GlobalPullChainAlpha = 0.0f;
	SolverSettings.SubIterations = 10;
	Solver->SetSolverSettings(SolverSettings);
	for (const FUnityHumanoidLimb& Limb : GetUnityHumanoidLimbs())
	{
		FIKRigFBIKGoalSettings GoalSettings = Solver->GetGoalSettings(Limb.Goal);
		int32 Depth = 0;
		for (int32 Index = Plan.BoneIndices[Limb.End]; Index != Plan.BoneIndices[Limb.Upper]; Index = Ref.GetParentIndex(Index)) { ++Depth; }
		GoalSettings.ChainDepth = Depth;
		Solver->SetGoalSettings(Limb.Goal, GoalSettings);
	}
	for (const auto& Pair : Plan.PreferredAngles)
	{
		if (!Controller->AddBoneSetting(Pair.Key, SolverIndex)) { return false; }
		FIKRigFBIKBoneSettings BoneSettings = Solver->GetBoneSettings(Pair.Key);
		BoneSettings.bUsePreferredAngles = true;
		BoneSettings.PreferredAngles = Pair.Value;
		Solver->SetBoneSettings(Pair.Key, BoneSettings);
	}
	for (const TCHAR* Human : {TEXT("Hips"), TEXT("LeftShoulder"), TEXT("RightShoulder"), TEXT("LeftFoot"), TEXT("RightFoot")})
	{
		const int32* Index = Plan.BoneIndices.Find(Human);
		if (!Index) { continue; }
		const FName Name = Ref.GetBoneName(*Index);
		if (!Controller->AddBoneSetting(Name, SolverIndex)) { return false; }
		FIKRigFBIKBoneSettings BoneSettings = Solver->GetBoneSettings(Name);
		BoneSettings.RotationStiffness = FString(Human).EndsWith(TEXT("Foot")) ? 0.85f : 0.95f;
		Solver->SetBoneSettings(Name, BoneSettings);
	}
	FIKRigProcessor Processor;
	Processor.Initialize(Rig, Mesh, FIKRigGoalContainer());
	return Processor.IsInitialized();
}

bool PopulatePose(UAnimSequence* Sequence, USkeletalMesh* Mesh, const TArray<FTransform>& LocalPose)
{
	if (!Mesh->GetSkeleton()) { return false; }
	Sequence->SetSkeleton(Mesh->GetSkeleton());
	Sequence->SetPreviewMesh(Mesh);
	Sequence->SetRetargetSourceAsset(Mesh);
	Sequence->UpdateRetargetSourceAssetData();
	IAnimationDataController& Controller = Sequence->GetController();
	Controller.InitializeModel();
	bool bWritten = true;
	{
		IAnimationDataController::FScopedBracket Bracket(Controller, NSLOCTEXT("lilToonUE", "APose", "Create humanoid A pose"), false);
		Controller.SetFrameRate(FFrameRate(30, 1), false);
		Controller.SetNumberOfFrames(FFrameNumber(1), false);
		for (int32 Index = 0; Index < LocalPose.Num(); ++Index)
		{
			const FName Name = Mesh->GetRefSkeleton().GetBoneName(Index);
			const FTransform& Transform = LocalPose[Index];
			bWritten &= Controller.AddBoneCurve(Name, false);
			bWritten &= Controller.SetBoneTrackKeys(Name,
				{FVector3f(Transform.GetTranslation()), FVector3f(Transform.GetTranslation())},
				{FQuat4f(Transform.GetRotation()), FQuat4f(Transform.GetRotation())},
				{FVector3f(Transform.GetScale3D()), FVector3f(Transform.GetScale3D())}, false);
		}
		Controller.NotifyPopulated();
	}
	if (!bWritten) { return false; }
	return true;
}
}

bool CreateUnityHumanoidRetargetAssets(
	FlilToonUnityPackageImportContext& Context, FlilToonImportProgress EnterProgress, float WorkBudget)
{
	if (!Context.Options.bCreateHumanoidRetargetAssets) { return true; }
	TArray<FString> Guids;
	Context.SkeletalMeshesByGuid.GenerateKeyArray(Guids);
	Guids.Sort();
	TSet<USkeletalMesh*> Seen;
	for (const FString& Guid : Guids)
	{
		if (!EnterProgress(WorkBudget / FMath::Max(1, Guids.Num()), FText::FromString(TEXT("Creating humanoid retarget assets")))) { return false; }
		const FUnityModelImportSettings* Settings = Context.ModelImportSettingsByGuid.Find(Guid);
		if (!Settings || !Settings->bHasAnimationType || Settings->AnimationType != 3) { continue; }
		const FUnityPackageFileEntry* const* EntryPtr = Context.EntriesByGuid.Find(Guid);
		const FUnityPackageFileEntry* Entry = EntryPtr ? *EntryPtr : nullptr;
		TArray<USkeletalMesh*> Meshes = Context.SkeletalMeshesByGuid[Guid];
		Meshes.Remove(nullptr);
		Meshes.Sort([](const USkeletalMesh& A, const USkeletalMesh& B) { return A.GetPathName() < B.GetPathName(); });
		for (USkeletalMesh* Mesh : Meshes)
		{
			if (Seen.Contains(Mesh)) { continue; }
			Seen.Add(Mesh);
			if (!EnterProgress(0.f, FText::FromString(Mesh->GetName()))) { return false; }
			const FString SourcePath = Entry ? Entry->UnityPath : FString();
			FUnityHumanoidRetargetPlan Plan;
			FString Reason;
			if (!BuildUnityHumanoidRetargetPlan(Context, Guid, *Mesh, Plan, Reason))
			{
				AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("HumanoidRetargetSkipped"), Reason, Guid, SourcePath, Mesh);
				continue;
			}
			auto Fail = [&](const FString& Message)
			{
				AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Critical, TEXT("HumanoidRetargetCreateFailed"), Message, Guid, SourcePath, Mesh);
				return false;
			};
			const FString Folder = FPackageName::GetLongPackagePath(Mesh->GetOutermost()->GetName()) / TEXT("Retargeting");
			const FString RigPath = MakeUniqueGeneratedPackagePath(Folder, FString(), TEXT("IK_"), Mesh->GetName());
			UIKRigDefinition* Rig = NewObject<UIKRigDefinition>(CreatePackage(*RigPath), *GetPackageObjectName(RigPath), RF_Public | RF_Standalone | RF_Transactional);
			Context.TrackCreatedAsset(Rig);
			if (!ConfigureRig(Rig, Mesh, Plan)) { Fail(TEXT("Failed to initialize the humanoid IK Rig.")); Context.DiscardIncompleteAsset(Rig); continue; }
			if (!EnterProgress(0.f, FText::FromString(TEXT("Creating A pose")))) { return false; }
			const FString PosePath = MakeUniqueGeneratedPackagePath(Folder, FString(), TEXT("A_"), Mesh->GetName() + TEXT("_APose"));
			UAnimSequence* Pose = CreateLilToonUnityAnimationSequence(CreatePackage(*PosePath), FName(*GetPackageObjectName(PosePath)), RF_Public | RF_Standalone | RF_Transactional);
			auto* Info = CastChecked<UlilToonUnityAnimationImportData>(Pose->GetAssetUserDataOfClass(UlilToonUnityAnimationImportData::StaticClass())); Info->SourceGuid = Guid; Info->SourcePath = SourcePath; Info->bConstantPose = true; Info->SourceDuration = 1.f / 30;
			Info->ConversionNotes.Add(TEXT("Generated retarget reference A pose; not a source AnimationClip."));
			Context.TrackCreatedAsset(Pose);
			if (!PopulatePose(Pose, Mesh, Plan.APose)) { Fail(TEXT("Failed to populate the humanoid A-pose asset.")); Context.DiscardIncompleteAsset(Pose); Context.DiscardIncompleteAsset(Rig); continue; }
			for (UObject* Asset : {static_cast<UObject*>(Rig), static_cast<UObject*>(Pose)})
			{
				// The pose's bracket already started its compression; PostEditChange would restart it.
				if (Asset == Rig) { Asset->PostEditChange(); }
				FAssetRegistryModule::AssetCreated(Asset);
				Asset->MarkPackageDirty();
				AddGeneratedAsset(Context, Asset == Rig ? TEXT("HumanoidIKRig") : TEXT("HumanoidAPose"), Guid, SourcePath, Asset);
				AddGuidMapping(Context, Guid, SourcePath, Entry ? Entry->AssetHash : FString(), Asset);
			}
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("HumanoidRetargetCreated"),
				TEXT("Created a retarget-ready IK Rig with four limb goals and a generic 45-degree APose. Create an IK Retargeter manually and import APose; mannequin-specific adjustments may be needed."), Guid, SourcePath, Rig);
		}
	}
	return EnterProgress(0.f, FText::FromString(TEXT("Humanoid retarget assets complete")));
}
