#include "lilToonSecondaryMotionPostProcessBuilder.h"

#include "AnimGraphNode_ControlRig.h"
#include "AnimGraphNode_LinkedInputPose.h"
#include "AnimGraphNode_Root.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimInstance.h"
#include "Animation/Skeleton.h"
#include "AnimationGraphSchema.h"
#include "ControlRigRuntimeAsset.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNodeUtils.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Factories/AnimBlueprintFactory.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "lilToonSecondaryMotion.h"
#include "Misc/PackageName.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
/** Package metadata that marks a generated post-process AnimBP; such a Blueprint may be replaced on re-import. */
const TCHAR* GeneratedKey = TEXT("lilToon.GeneratedPostProcess");
const TCHAR* GeneratedValue = TEXT("SecondaryMotion");
}

UAnimBlueprint* CreateSecondaryMotionPostProcessAsset(const FString& LongPackageName, USkeleton& Skeleton, USkeletalMesh* PreviewMesh, FString& OutError)
{
	UPackage* Package = CreatePackage(*LongPackageName);
	TStrongObjectPtr<UAnimBlueprintFactory> Factory(NewObject<UAnimBlueprintFactory>());
	Factory->ParentClass = UAnimInstance::StaticClass();
	Factory->TargetSkeleton = &Skeleton;
	Factory->PreviewSkeletalMesh = PreviewMesh;
	UAnimBlueprint* Blueprint = Cast<UAnimBlueprint>(Factory->FactoryCreateNew(UAnimBlueprint::StaticClass(), Package,
		FName(*FPackageName::GetLongPackageAssetName(LongPackageName)), RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
	if (!Blueprint) { OutError = TEXT("Could not create the post-process AnimBP."); }
	return Blueprint;
}

bool FindSecondaryMotionAnimGraph(const UAnimBlueprint& Blueprint, UEdGraph*& OutGraph, UAnimGraphNode_Root*& OutRoot, FString& OutError)
{
	OutGraph = nullptr;
	OutRoot = nullptr;
	for (UEdGraph* Graph : Blueprint.FunctionGraphs)
	{
		if (Graph && Graph->GetFName() == TEXT("AnimGraph") && Graph->GetSchema()->IsA<UAnimationGraphSchema>()) { OutGraph = Graph; break; }
	}
	TArray<UAnimGraphNode_Root*> Roots;
	if (OutGraph) { OutGraph->GetNodesOfClass(Roots); }
	if (Roots.Num() != 1)
	{
		OutError = TEXT("The post-process AnimBP has no unique Output Pose.");
		return false;
	}
	OutRoot = Roots[0];
	return true;
}

UEdGraphPin* FindSecondaryMotionPosePin(const UEdGraphNode& Node, EEdGraphPinDirection Direction)
{
	for (UEdGraphPin* Pin : Node.Pins)
	{
		if (Pin && Pin->Direction == Direction && UAnimationGraphSchema::IsPosePin(Pin->PinType)) { return Pin; }
	}
	return nullptr;
}

bool CompileSecondaryMotionPostProcess(UAnimBlueprint& Blueprint, FString& OutError)
{
	// The full compile regenerates the skeleton class too; a structural modification would
	// first compile it on its own. Garbage is left to the editor's next collection.
	FBlueprintEditorUtils::MarkBlueprintAsModified(&Blueprint);
	Blueprint.Status = BS_Dirty;
	FCompilerResultsLog CompilerLog;
	FKismetEditorUtilities::CompileBlueprint(&Blueprint, EBlueprintCompileOptions::SkipGarbageCollection, &CompilerLog);
	if (CompilerLog.NumErrors > 0 || Blueprint.Status == BS_Error || !Blueprint.GeneratedClass)
	{
		OutError = TEXT("The post-process AnimBP did not compile.");
		return false;
	}
	Blueprint.GetOutermost()->GetMetaData().SetValue(&Blueprint, GeneratedKey, GeneratedValue);
	return true;
}

UAnimBlueprint* CreateSecondaryMotionPostProcessBlueprint(const FString& LongPackageName, USkeleton& Skeleton, USkeletalMesh* PreviewMesh,
	UControlRigRuntimeAsset& Rig, UAnimBlueprint*& OutIncomplete, FString& OutError)
{
	OutIncomplete = nullptr;
	UAnimBlueprint* Blueprint = CreateSecondaryMotionPostProcessAsset(LongPackageName, Skeleton, PreviewMesh, OutError);
	if (!Blueprint) { return nullptr; }
	OutIncomplete = Blueprint;

	UEdGraph* AnimGraph = nullptr;
	UAnimGraphNode_Root* Root = nullptr;
	if (!FindSecondaryMotionAnimGraph(*Blueprint, AnimGraph, Root, OutError)) { return nullptr; }

	FGraphNodeCreator<UAnimGraphNode_LinkedInputPose> InputCreator(*AnimGraph);
	UAnimGraphNode_LinkedInputPose* Input = InputCreator.CreateNode();
	Input->NodePosX = Root->NodePosX - 700;
	Input->NodePosY = Root->NodePosY;
	InputCreator.Finalize();

	FGraphNodeCreator<UAnimGraphNode_ControlRig> RigCreator(*AnimGraph);
	UAnimGraphNode_ControlRig* RigNode = RigCreator.CreateNode();
	// The anim node keeps its rig reference private; set it before the node allocates its pins.
	const FStructProperty* NodeProperty = FindFProperty<FStructProperty>(UAnimGraphNode_ControlRig::StaticClass(), TEXT("Node"));
	const FStructProperty* ReferenceProperty = NodeProperty ? FindFProperty<FStructProperty>(NodeProperty->Struct, TEXT("ControlRigAssetReference")) : nullptr;
	if (!ReferenceProperty || ReferenceProperty->Struct->GetFName() != TEXT("ControlRigAssetStrongReference"))
	{
		OutError = TEXT("The Control Rig anim node has no rig reference to set.");
		return nullptr;
	}
	*ReferenceProperty->ContainerPtrToValuePtr<FControlRigAssetStrongReference>(&RigNode->Node) = Rig.GetControlRigAssetReference();
	RigNode->NodePosX = Root->NodePosX - 350;
	RigNode->NodePosY = Root->NodePosY;
	RigCreator.Finalize();

	UEdGraphPin* InputPose = Input->FindPin(TEXT("Pose"), EGPD_Output);
	UEdGraphPin* RigSource = RigNode->FindPin(TEXT("Source"), EGPD_Input);
	UEdGraphPin* RigPose = RigNode->FindPin(TEXT("Pose"), EGPD_Output);
	UEdGraphPin* Result = Root->FindPin(TEXT("Result"), EGPD_Input);
	const UEdGraphSchema* Schema = AnimGraph->GetSchema();
	if (!InputPose || !RigSource || !RigPose || !Result || !Schema->TryCreateConnection(InputPose, RigSource) || !Schema->TryCreateConnection(RigPose, Result))
	{
		OutError = TEXT("Could not connect Input Pose, Control Rig and Output Pose.");
		return nullptr;
	}
	if (!CompileSecondaryMotionPostProcess(*Blueprint, OutError)) { return nullptr; }
	OutIncomplete = nullptr;
	return Blueprint;
}

bool IsGeneratedSecondaryMotionPostProcess(const UClass* AnimClass)
{
	const UObject* Blueprint = AnimClass ? AnimClass->ClassGeneratedBy.Get() : nullptr;
	return Blueprint && Blueprint->GetOutermost()->GetMetaData().HasValue(Blueprint, GeneratedKey);
}

FlilToonSecondaryMotionMeshNeeds GetSecondaryMotionMeshNeeds(const UlilToonSecondaryMotionAsset& Source, const USkeletalMesh& Mesh, bool bChainBoneSockets)
{
	FlilToonSecondaryMotionMeshNeeds Needs;
	const FReferenceSkeleton& RefSkeleton = Mesh.GetRefSkeleton();
	TSet<int32> Required;
	const FSkeletalMeshRenderData* RenderData = Mesh.GetResourceForRendering();
	const bool bAllBones = !RenderData || RenderData->LODRenderData.IsEmpty();
	if (!bAllBones)
	{
		for (const FBoneIndexType Bone : RenderData->LODRenderData[0].RequiredBones) { Required.Add(Bone); }
	}
	auto Evaluated = [&](FName Bone)
	{
		const int32 Index = RefSkeleton.FindBoneIndex(Bone);
		return Index != INDEX_NONE && (bAllBones || Required.Contains(Index));
	};
	for (const FlilToonSecondaryMotionChain& Chain : Source.Chains)
	{
		if (!Chain.bEnabled) { continue; }
		// A root with a single simulated child is turned toward it, so it moves the mesh as well.
		int32 RootChildren = 0;
		for (const FlilToonSecondaryMotionChainBone& Bone : Chain.Bones) { RootChildren += Bone.Parent == Chain.RootBone ? 1 : 0; }
		int32 Moved = 0;
		for (const FlilToonSecondaryMotionChainBone& Bone : Chain.Bones)
		{
			Moved += !Bone.bVirtualTip && (!Bone.Parent.IsNone() || RootChildren == 1) && Evaluated(Bone.Bone) ? 1 : 0;
		}
		if (Moved == 0) { continue; }
		Needs.bMoved = true;
		Needs.MovedBones += Moved;
		if (bChainBoneSockets)
		{
			for (const FlilToonSecondaryMotionChainBone& Bone : Chain.Bones)
			{
				const bool bBelowEvaluated = !Bone.Parent.IsNone() && Evaluated(Bone.Parent);
				if (!Bone.bVirtualTip && bBelowEvaluated && !Evaluated(Bone.Bone) && RefSkeleton.FindBoneIndex(Bone.Bone) != INDEX_NONE)
				{
					Needs.SocketBones.AddUnique(Bone.Bone);
				}
			}
		}
		for (const TArray<FName>* Ids : {&Chain.Colliders, &Chain.InsideColliders})
		{
			for (const FName Id : *Ids)
			{
				const FlilToonSecondaryMotionCollider* Collider = Source.FindCollider(Id);
				if (!Collider || Evaluated(Collider->Bone)) { continue; }
				(RefSkeleton.FindBoneIndex(Collider->Bone) == INDEX_NONE ? Needs.MissingBones : Needs.SocketBones).AddUnique(Collider->Bone);
			}
		}
	}
	return Needs;
}

void FlilToonSecondaryMotionMeshEdit::Revert() const
{
	USkeletalMesh* Target = Mesh.Get();
	if (!Target) { return; }
	Target->Modify();
	Target->SetPostProcessAnimBlueprint(PreviousPostProcess);
	for (const TWeakObjectPtr<USkeletalMeshSocket>& Socket : AddedSockets)
	{
		if (Socket.IsValid()) { Target->GetMeshOnlySocketList().Remove(Socket.Get()); }
	}
	Target->RebuildSocketMap();
	Target->MarkPackageDirty();
}

FName GetSecondaryMotionSocketName(FName Bone)
{
	return FName(TEXT("lilToonSM_") + Bone.ToString());
}

FlilToonSecondaryMotionMeshEdit AssignSecondaryMotionPostProcess(USkeletalMesh& Mesh, UClass* AnimClass, const TArray<FName>& SocketBones)
{
	FlilToonSecondaryMotionMeshEdit Edit;
	Edit.Mesh = &Mesh;
	Edit.PreviousPostProcess = Mesh.GetPostProcessAnimBlueprint();
	Mesh.Modify();
	Mesh.SetPostProcessAnimBlueprint(AnimClass);
	for (const FName Bone : SocketBones)
	{
		const FName SocketName = GetSecondaryMotionSocketName(Bone);
		if (Mesh.FindSocket(SocketName)) { continue; }
		// An always-animated socket makes the mesh evaluate a collider bone it does not skin.
		USkeletalMeshSocket* Socket = NewObject<USkeletalMeshSocket>(&Mesh, NAME_None, RF_Transactional);
		Socket->SocketName = SocketName;
		Socket->BoneName = Bone;
		Socket->bForceAlwaysAnimated = true;
		Mesh.AddSocket(Socket);
		if (Mesh.GetMeshOnlySocketList().Contains(Socket)) { Edit.AddedSockets.Add(Socket); }
	}
	Mesh.RebuildSocketMap();
	Mesh.MarkPackageDirty();
	return Edit;
}
