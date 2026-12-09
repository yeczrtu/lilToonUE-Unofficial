#pragma once

#include "CoreMinimal.h"

class UAnimBlueprint;
class USkeletalMesh;
class USkeletalMeshComponent;
struct FlilToonUnityPackageImportContext;

/** What a Unity Prefab or Scene sets on one skinned renderer before any animation runs. */
struct FUnityComponentInitialState
{
	/** Bone-local transforms of the bones the Prefab moved away from the mesh's reference pose. */
	TMap<FName, FTransform> BonePoses;
	/** Blend-shape weights by UE morph target name. */
	TMap<FName, float> MorphWeights;

	bool IsEmpty() const { return BonePoses.IsEmpty() && MorphWeights.IsEmpty(); }
};

/** An initial-state AnimBP built in this import; Blueprint is null when its build failed. */
struct FUnityInitialStateAnimation
{
	FUnityComponentInitialState State;
	UAnimBlueprint* Blueprint = nullptr;
};

/**
 * Makes Component play an ordinary UE AnimBP that evaluates State. Components of one
 * import whose mesh and state are identical share the AnimBP. An empty state assigns
 * nothing: the component keeps the mesh's reference pose.
 */
UAnimBlueprint* AssignUnityInitialStateAnimation(
	FlilToonUnityPackageImportContext& Context,
	USkeletalMeshComponent* Component,
	const FUnityComponentInitialState& State,
	const FString& AssetBaseName,
	const FString& SourceGuid,
	const FString& SourcePath,
	const FString& SourceHash);
