#pragma once

#include "CoreMinimal.h"
#include "UnityPackageImportContext.h"
#include "Rig/IKRigDefinition.h"

class USkeletalMesh;

/** Validated, side-effect-free input to asset creation. Indices belong to the mesh, not its shared Skeleton. */
struct FUnityHumanoidRetargetPlan
{
	TMap<FString, int32> BoneIndices;
	TArray<FBoneChain> Chains;
	TArray<FTransform> APose;
	TMap<FName, FVector> PreferredAngles;
};

bool BuildUnityHumanoidRetargetPlan(
	const FlilToonUnityPackageImportContext& Context, const FString& SourceGuid,
	const USkeletalMesh& Mesh, FUnityHumanoidRetargetPlan& OutPlan, FString& OutReason);

/** Commit stage. Unsupported models are diagnosed and skipped; cancellation/creation errors return false. */
bool CreateUnityHumanoidRetargetAssets(
	FlilToonUnityPackageImportContext& Context, FlilToonImportProgress EnterProgress, float WorkBudget);
