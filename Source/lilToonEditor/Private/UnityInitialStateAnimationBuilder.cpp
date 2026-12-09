#include "UnityInitialStateAnimationBuilder.h"
#include "lilToonUnityAnimationImportData.h"

#include "UnityPackageDiagnostics.h"
#include "UnityPackageImportContext.h"
#include "UnityPackagePathResolver.h"

#include "Animation/AnimBlueprint.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimData/CurveIdentifier.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AnimationGraphSchema.h"
#include "AnimGraphNode_Root.h"
#include "AnimGraphNode_LayeredBoneBlend.h"
#include "AnimGraphNode_SequenceEvaluator.h"
#include "AnimGraphNode_Slot.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/SkeletalMeshComponent.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNodeUtils.h"
#include "Engine/SkeletalMesh.h"
#include "Factories/AnimBlueprintFactory.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
bool AreSameInitialStates(const FUnityComponentInitialState& A, const FUnityComponentInitialState& B)
{
	if (A.BonePoses.Num() != B.BonePoses.Num() || A.MorphWeights.Num() != B.MorphWeights.Num())
	{
		return false;
	}
	for (const TPair<FName, FTransform>& Bone : A.BonePoses)
	{
		const FTransform* Other = B.BonePoses.Find(Bone.Key);
		if (!Other || !Other->Equals(Bone.Value, 0.0))
		{
			return false;
		}
	}
	for (const TPair<FName, float>& Morph : A.MorphWeights)
	{
		const float* Other = B.MorphWeights.Find(Morph.Key);
		if (!Other || *Other != Morph.Value)
		{
			return false;
		}
	}
	return true;
}

UAnimBlueprint* CreateUnityInitialStateAnimationBlueprint(
	FlilToonUnityPackageImportContext& Context,
	USkeletalMesh* Mesh,
	const FUnityComponentInitialState& State,
	const FString& AssetBaseName,
	const FString& SourceGuid,
	const FString& SourcePath,
	const FString& SourceHash)
{
	TArray<UObject*> IncompleteProducts;
	auto Fail = [&](const FString& Message, UObject* Asset = nullptr) -> UAnimBlueprint*
	{
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Error,
			TEXT("InitialStateAnimationCreateFailed"),
			AssetBaseName + TEXT(": ") + Message + TEXT(" The component keeps the mesh's reference pose and zero morph weights."),
			SourceGuid, SourcePath, Asset);
		for (UObject* Product : IncompleteProducts) { Context.DiscardIncompleteAsset(Product); }
		return nullptr;
	};
	if (!Mesh->GetSkeleton())
	{
		return Fail(TEXT("Initial-state animation requires a skeletal mesh with a skeleton."));
	}

	// Only the bones the Prefab moved get a track; UE evaluates every other bone at the
	// mesh's reference pose, which is the Prefab's pose for them.
	const FReferenceSkeleton& RefSkeleton = Mesh->GetRefSkeleton();
	TArray<TPair<int32, FTransform>> BoneTracks;
	BoneTracks.Reserve(State.BonePoses.Num());
	for (const TPair<FName, FTransform>& Bone : State.BonePoses)
	{
		BoneTracks.Emplace(RefSkeleton.FindRawBoneIndex(Bone.Key), Bone.Value);
	}
	BoneTracks.Sort([](const TPair<int32, FTransform>& A, const TPair<int32, FTransform>& B) { return A.Key < B.Key; });
	TArray<FName> MorphNames;
	State.MorphWeights.GenerateKeyArray(MorphNames);
	MorphNames.Sort(FNameLexicalLess());

	const FString SubPath = MakeUnitySourceSubPath(Context, SourcePath, FString()) / TEXT("Animations");
	const FString SequencePackageName = MakeLongPackagePath(
		Context.DestinationRoot, SubPath, TEXT("A_"), AssetBaseName + TEXT("_InitialState"));
	UPackage* SequencePackage = CreatePackage(*SequencePackageName);
	UAnimSequence* Sequence = CreateLilToonUnityAnimationSequence(SequencePackage,
		FName(*GetPackageObjectName(SequencePackageName)), RF_Public | RF_Standalone | RF_Transactional);
	// Track allocations before any later failure, including when no report was supplied.
	Context.TrackCreatedAsset(Sequence); IncompleteProducts.Add(Sequence);
	Sequence->SetSkeleton(Mesh->GetSkeleton());
	Sequence->SetPreviewMesh(Mesh);
	Sequence->SetRetargetSourceAsset(Mesh);
	Sequence->UpdateRetargetSourceAssetData();
	Sequence->bEnableRootMotion = false;
	Sequence->bForceRootLock = false;

	IAnimationDataController& Controller = Sequence->GetController();
	Controller.InitializeModel();
	bool bDataWritten = true;
	{
		IAnimationDataController::FScopedBracket Bracket(Controller,
			NSLOCTEXT("lilToonUE", "UnityInitialStateAnimation", "Create Unity prefab initial state"), false);
		Controller.SetFrameRate(FFrameRate(30, 1), false);
		Controller.SetNumberOfFrames(FFrameNumber(1), false);
		for (const TPair<int32, FTransform>& Track : BoneTracks)
		{
			const FName BoneName = RefSkeleton.GetBoneName(Track.Key);
			const FTransform& Transform = Track.Value;
			const TArray<FVector3f> Positions = {FVector3f(Transform.GetTranslation()), FVector3f(Transform.GetTranslation())};
			const TArray<FQuat4f> Rotations = {FQuat4f(Transform.GetRotation()), FQuat4f(Transform.GetRotation())};
			const TArray<FVector3f> Scales = {FVector3f(Transform.GetScale3D()), FVector3f(Transform.GetScale3D())};
			bDataWritten &= Controller.AddBoneCurve(BoneName, false);
			bDataWritten &= Controller.SetBoneTrackKeys(BoneName, Positions, Rotations, Scales, false);
		}
		for (const FName MorphName : MorphNames)
		{
			const FAnimationCurveIdentifier CurveId(MorphName, ERawCurveTrackTypes::RCT_Float);
			bDataWritten &= Controller.AddCurve(CurveId, AACF_DefaultCurve, false);
			// These weights have already been expanded to UE morph frames and normalized.
			FRichCurveKey Start(0.0f, State.MorphWeights[MorphName]);
			FRichCurveKey End(1.0f / 30.0f, State.MorphWeights[MorphName]);
			Start.InterpMode = End.InterpMode = RCIM_Constant;
			bDataWritten &= Controller.SetCurveKeys(CurveId, {Start, End}, false);
			Mesh->GetSkeleton()->AccumulateCurveMetaData(MorphName, false, true);
		}
		// Set the target sampling rate before the bracket closes, as for imported clips.
		Controller.NotifyPopulated();
	}
	if (!bDataWritten)
	{
		return Fail(TEXT("Failed to write initial-state animation data."), Sequence);
	}
	// Closing the bracket started compression; PostEditChange would discard and restart it.
	FAssetRegistryModule::AssetCreated(Sequence);
	SequencePackage->MarkPackageDirty();
	AddGeneratedAsset(Context, TEXT("InitialStateAnimationSequence"), SourceGuid, SourcePath, Sequence);
	AddGuidMapping(Context, SourceGuid, SourcePath, SourceHash, Sequence);
	IncompleteProducts.Remove(Sequence); // A later AnimBP failure must retain this completed sequence.

	const FString BlueprintPackageName = MakeLongPackagePath(
		Context.DestinationRoot, SubPath, TEXT("ABP_"), AssetBaseName + TEXT("_InitialState"));
	UPackage* BlueprintPackage = CreatePackage(*BlueprintPackageName);
	TStrongObjectPtr<UAnimBlueprintFactory> Factory(NewObject<UAnimBlueprintFactory>());
	Factory->ParentClass = UAnimInstance::StaticClass();
	Factory->TargetSkeleton = Mesh->GetSkeleton();
	Factory->PreviewSkeletalMesh = Mesh;
	UAnimBlueprint* Blueprint = Cast<UAnimBlueprint>(Factory->FactoryCreateNew(
		UAnimBlueprint::StaticClass(), BlueprintPackage, *GetPackageObjectName(BlueprintPackageName),
		RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
	if (!Blueprint)
	{
		return Fail(TEXT("Failed to create initial-state AnimBP."), Sequence);
	}
	Context.TrackCreatedAsset(Blueprint); IncompleteProducts.Insert(Blueprint, 0);

	UEdGraph* AnimGraph = nullptr;
	for (UEdGraph* Graph : Blueprint->FunctionGraphs)
	{
		if (Graph && Graph->GetFName() == TEXT("AnimGraph") && Graph->GetSchema()->IsA<UAnimationGraphSchema>())
		{
			AnimGraph = Graph;
			break;
		}
	}
	TArray<UAnimGraphNode_Root*> Roots;
	if (AnimGraph)
	{
		AnimGraph->GetNodesOfClass(Roots);
	}
	if (Roots.Num() != 1)
	{
		return Fail(TEXT("Initial-state AnimBP has no unique AnimGraph output."), Blueprint);
	}
	// Initial state -> default slot -> curve fill -> Output Pose.
	auto AddEvaluator = [&](const int32 OffsetX, const int32 OffsetY)
	{
		FGraphNodeCreator<UAnimGraphNode_SequenceEvaluator> NodeCreator(*AnimGraph);
		UAnimGraphNode_SequenceEvaluator* Evaluator = NodeCreator.CreateNode();
		Evaluator->SetAnimationAsset(Sequence);
		Evaluator->Node.SetExplicitTime(0.0f);
		Evaluator->Node.SetShouldLoop(false);
		Evaluator->NodePosX = Roots[0]->NodePosX + OffsetX;
		Evaluator->NodePosY = Roots[0]->NodePosY + OffsetY;
		Evaluator->NodeComment = TEXT("Initial pose and blend shapes of the Unity Prefab");
		Evaluator->bCommentBubbleVisible = true;
		NodeCreator.Finalize();
		return Evaluator;
	};
	UAnimGraphNode_SequenceEvaluator* Evaluator = AddEvaluator(-1000, 0);
	UAnimGraphNode_SequenceEvaluator* FillSource = AddEvaluator(-1000, 300);
	// With an AnimBP on the component, Sequencer plays its Animation tracks through the
	// AnimBP's default slot instead of replacing the AnimInstance. Montages use it too.
	FGraphNodeCreator<UAnimGraphNode_Slot> SlotCreator(*AnimGraph);
	UAnimGraphNode_Slot* Slot = SlotCreator.CreateNode();
	Slot->Node.SlotName = FAnimSlotGroup::DefaultSlotName;
	Slot->NodePosX = Roots[0]->NodePosX - 650;
	Slot->NodePosY = Roots[0]->NodePosY;
	Slot->NodeComment = TEXT("Sequencer Animation tracks and montages play here");
	Slot->bCommentBubbleVisible = true;
	SlotCreator.Finalize();
	// At full weight the slot outputs the animation alone. Without bone filters this node
	// leaves the bones to it and only adds the curves the animation does not have, so
	// blend shapes such as body shrinks keep their Prefab value.
	FGraphNodeCreator<UAnimGraphNode_LayeredBoneBlend> FillCreator(*AnimGraph);
	UAnimGraphNode_LayeredBoneBlend* Fill = FillCreator.CreateNode();
	Fill->Node.CurveBlendOption = ECurveBlendOption::DoNotOverride;
	Fill->NodePosX = Roots[0]->NodePosX - 350;
	Fill->NodePosY = Roots[0]->NodePosY;
	Fill->NodeComment = TEXT("Curves only: blend shapes the animation does not drive keep their initial value");
	Fill->bCommentBubbleVisible = true;
	FillCreator.Finalize();
	const UEdGraphSchema* Schema = AnimGraph->GetSchema();
	auto Connect = [Schema](UEdGraphNode* From, UEdGraphNode* To, const TCHAR* InputName)
	{
		UEdGraphPin* Output = From->FindPin(TEXT("Pose"), EGPD_Output);
		UEdGraphPin* Input = To->FindPin(InputName, EGPD_Input);
		return Output && Input && Schema->TryCreateConnection(Output, Input);
	};
	if (!Connect(Evaluator, Slot, TEXT("Source")) || !Connect(Slot, Fill, TEXT("BasePose")) ||
		!Connect(FillSource, Fill, TEXT("BlendPoses_0")) || !Connect(Fill, Roots[0], TEXT("Result")))
	{
		return Fail(TEXT("Failed to connect the initial-state AnimGraph."), Blueprint);
	}
	// The full compile regenerates the skeleton class too; a structural modification would
	// first compile it on its own. Garbage is left to the editor's next collection.
	FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
	Blueprint->Status = BS_Dirty;
	FCompilerResultsLog CompilerLog;
	FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection, &CompilerLog);
	if (CompilerLog.NumErrors > 0 || Blueprint->Status == BS_Error || !Blueprint->GeneratedClass)
	{
		return Fail(TEXT("Initial-state AnimBP compilation failed; see the compiler log."), Blueprint);
	}
	FAssetRegistryModule::AssetCreated(Blueprint);
	BlueprintPackage->MarkPackageDirty();
	AddGeneratedAsset(Context, TEXT("InitialStateAnimationBlueprint"), SourceGuid, SourcePath, Blueprint);
	AddGuidMapping(Context, SourceGuid, SourcePath, SourceHash, Blueprint);
	AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info,
		TEXT("InitialStateAnimationCreated"),
		FString::Printf(TEXT("%s: created initial-state AnimBP for %s with %d bone overrides and %d morph defaults."),
			*AssetBaseName, *Mesh->GetName(), State.BonePoses.Num(), State.MorphWeights.Num()),
		SourceGuid, SourcePath, Blueprint);
	return Blueprint;
}
}

UAnimBlueprint* AssignUnityInitialStateAnimation(
	FlilToonUnityPackageImportContext& Context,
	USkeletalMeshComponent* Component,
	const FUnityComponentInitialState& ResolvedState,
	const FString& AssetBaseName,
	const FString& SourceGuid,
	const FString& SourcePath,
	const FString& SourceHash)
{
	USkeletalMesh* Mesh = Component ? Component->GetSkeletalMeshAsset() : nullptr;
	if (!Mesh)
	{
		return nullptr;
	}

	// Keep what the mesh can play. A zero weight is the mesh's own default.
	FUnityComponentInitialState State;
	TArray<FString> Skipped;
	for (const TPair<FName, FTransform>& Bone : ResolvedState.BonePoses)
	{
		if (Mesh->GetRefSkeleton().FindRawBoneIndex(Bone.Key) == INDEX_NONE || Bone.Value.ContainsNaN())
		{
			Skipped.Add(Bone.Key.ToString());
			continue;
		}
		State.BonePoses.Add(Bone.Key, Bone.Value);
	}
	for (const TPair<FName, float>& Morph : ResolvedState.MorphWeights)
	{
		if (!FMath::IsFinite(Morph.Value) || !Mesh->FindMorphTarget(Morph.Key))
		{
			Skipped.Add(Morph.Key.ToString());
			continue;
		}
		if (!FMath::IsNearlyZero(Morph.Value))
		{
			State.MorphWeights.Add(Morph.Key, Morph.Value);
		}
	}
	if (!Skipped.IsEmpty())
	{
		Skipped.Sort();
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("InitialStateEntrySkipped"),
			FString::Printf(TEXT("%s: %d initial bone or morph values do not match %s or are not finite and were skipped: %s"),
				*AssetBaseName, Skipped.Num(), *Mesh->GetName(), *FString::Join(Skipped, TEXT(", "))),
			SourceGuid, SourcePath, Mesh);
	}
	if (State.IsEmpty())
	{
		return nullptr;
	}

	TArray<FUnityInitialStateAnimation>& Animations = Context.InitialStateAnimationsByMesh.FindOrAdd(Mesh);
	FUnityInitialStateAnimation* Animation = Animations.FindByPredicate(
		[&State](const FUnityInitialStateAnimation& Candidate) { return AreSameInitialStates(Candidate.State, State); });
	if (!Animation)
	{
		// A failed build is kept too, so that it is reported once.
		Animation = &Animations.AddDefaulted_GetRef();
		Animation->State = State;
		Animation->Blueprint = CreateUnityInitialStateAnimationBlueprint(
			Context, Mesh, State, AssetBaseName, SourceGuid, SourcePath, SourceHash);
	}
	else if (Animation->Blueprint)
	{
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info,
			TEXT("InitialStateAnimationShared"),
			FString::Printf(TEXT("%s: uses %s, whose mesh and initial state are identical."),
				*AssetBaseName, *Animation->Blueprint->GetName()),
			SourceGuid, SourcePath, Animation->Blueprint);
	}
	if (!Animation->Blueprint)
	{
		return nullptr;
	}

	// The component is a Blueprint template or not registered yet, so this only stores the
	// class: UE creates the AnimInstance when the component registers.
	Component->SetAnimInstanceClass(Animation->Blueprint->GeneratedClass);
	return Animation->Blueprint;
}
