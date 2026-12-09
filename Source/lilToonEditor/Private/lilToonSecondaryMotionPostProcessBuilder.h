#pragma once

#include "CoreMinimal.h"
#include "EdGraph/EdGraphPin.h"
#include "Templates/SubclassOf.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UAnimBlueprint;
class UAnimGraphNode_Root;
class UAnimInstance;
class UControlRigRuntimeAsset;
class UEdGraph;
class UEdGraphNode;
class USkeletalMesh;
class USkeletalMeshSocket;
class USkeleton;
class UlilToonSecondaryMotionAsset;

/** A new, uncompiled post-process AnimBP (parent UAnimInstance) for Skeleton in its own package; null with OutError on failure. */
UAnimBlueprint* CreateSecondaryMotionPostProcessAsset(const FString& LongPackageName, USkeleton& Skeleton, USkeletalMesh* PreviewMesh, FString& OutError);

/** The AnimBP's AnimGraph and its Output Pose; false with OutError when there is not exactly one of each. */
bool FindSecondaryMotionAnimGraph(const UAnimBlueprint& Blueprint, UEdGraph*& OutGraph, UAnimGraphNode_Root*& OutRoot, FString& OutError);

/** The node's first local or component space pose pin in Direction. */
UEdGraphPin* FindSecondaryMotionPosePin(const UEdGraphNode& Node, EEdGraphPinDirection Direction);

/** Compiles the AnimBP and tags its package as generated; false with OutError when it did not compile. */
bool CompileSecondaryMotionPostProcess(UAnimBlueprint& Blueprint, FString& OutError);

/**
 * Creates and compiles a post-process AnimBP, Input Pose -> Control Rig (Rig) -> Output Pose, and
 * tags its package as generated. Returns null with OutError on failure; a Blueprint that was
 * created but did not compile is returned in OutIncomplete for the caller to discard.
 */
UAnimBlueprint* CreateSecondaryMotionPostProcessBlueprint(const FString& LongPackageName, USkeleton& Skeleton, USkeletalMesh* PreviewMesh,
	UControlRigRuntimeAsset& Rig, UAnimBlueprint*& OutIncomplete, FString& OutError);

/** True for an AnimBP class compiled by CompileSecondaryMotionPostProcess (for any converter), which may be replaced. */
bool IsGeneratedSecondaryMotionPostProcess(const UClass* AnimClass);

/** What a mesh needs to run a secondary motion setup. */
struct FlilToonSecondaryMotionMeshNeeds
{
	/** The mesh evaluates at least one simulated bone, so the setup moves it. */
	bool bMoved = false;
	/** Simulated bones (including roots that the simulation turns) that the mesh evaluates. */
	int32 MovedBones = 0;
	/** Collider bones of those chains (and chain bones, when asked) that the mesh has but would not evaluate on its own. */
	TArray<FName> SocketBones;
	/** Collider bones of those chains that the mesh does not have; those colliders stay at the reference pose. */
	TArray<FName> MissingBones;
};

/**
 * Uses the mesh's LOD 0 required bones; a mesh without render data is treated as evaluating every bone.
 * With bChainBoneSockets, chain bones that the mesh has but does not evaluate, below bones it does,
 * also get sockets: KawaiiPhysics leaves unevaluated bones out, and the last skinned bone of a chain
 * then has no child to turn toward.
 */
FlilToonSecondaryMotionMeshNeeds GetSecondaryMotionMeshNeeds(const UlilToonSecondaryMotionAsset& Source, const USkeletalMesh& Mesh, bool bChainBoneSockets = false);

/** A mesh edit made by AssignSecondaryMotionPostProcess, kept so that it can be undone. */
struct FlilToonSecondaryMotionMeshEdit
{
	TWeakObjectPtr<USkeletalMesh> Mesh;
	TSubclassOf<UAnimInstance> PreviousPostProcess;
	TArray<TWeakObjectPtr<USkeletalMeshSocket>> AddedSockets;

	void Revert() const;
};

/** Name of the always-animated socket that makes a mesh evaluate a collider bone. */
FName GetSecondaryMotionSocketName(FName Bone);

/** Sets the mesh's post-process AnimBP and adds an always-animated socket per bone in SocketBones. */
FlilToonSecondaryMotionMeshEdit AssignSecondaryMotionPostProcess(USkeletalMesh& Mesh, UClass* AnimClass, const TArray<FName>& SocketBones);
