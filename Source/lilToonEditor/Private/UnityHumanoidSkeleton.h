#pragma once

#include "CoreMinimal.h"
#include "Rig/IKRigDefinition.h"

class USkeletalMesh;
struct FlilToonUnityPackageImportContext;

struct FUnityHumanoidLimb
{
	const TCHAR* Chain;
	const TCHAR* Upper;
	const TCHAR* Lower;
	const TCHAR* End;
	const TCHAR* Goal;
	bool bArm;
};

/** Exact mesh-local mapping and unmodified reference pose shared by humanoid asset builders. */
struct FUnityHumanoidSkeletonPlan
{
	TMap<FString, int32> BoneIndices;
	TArray<FBoneChain> Chains;
	TArray<FTransform> LocalPose;
	TArray<FTransform> GlobalPose;
	TMap<FName, FVector> PreferredAngles;
	FVector Forward = FVector::ForwardVector;
};

TConstArrayView<FUnityHumanoidLimb> GetUnityHumanoidLimbs();
bool BuildUnityHumanoidSkeletonPlan(
	const FlilToonUnityPackageImportContext& Context, const FString& SourceGuid,
	const USkeletalMesh& Mesh, FUnityHumanoidSkeletonPlan& OutPlan, FString& OutReason);
