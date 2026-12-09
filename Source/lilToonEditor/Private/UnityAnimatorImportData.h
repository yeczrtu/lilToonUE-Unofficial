#pragma once

#include "lilToonUnityController.h"

class USkeleton;
class UAnimBlueprint;
class UAnimationAsset;
class UBlendSpace;
struct FUnityAnimationClipData;
struct FlilToonUnityPackageImportContext;

struct FUnityAnimatorImportedMotion
{
	TObjectPtr<USkeleton> Skeleton = nullptr;
	FlilToonUnityControllerMotion Motion;
	bool bUnconvertedPose = false;
};

/** Exact source identity and Skeleton, shared by clips, BlendTrees and Controllers. */
struct FUnityAnimatorImportData
{
	TMap<FString, TArray<FUnityAnimatorImportedMotion>> Motions;
	/** Additive layer variants of the same motions. */
	TMap<FString, TArray<FUnityAnimatorImportedMotion>> AdditiveMotions;
	/** State Mirror variants of Humanoid motions, and their additive layer variants. */
	TMap<FString, TArray<FUnityAnimatorImportedMotion>> MirrorMotions;
	TMap<FString, TArray<FUnityAnimatorImportedMotion>> AdditiveMirrorMotions;
	TArray<TObjectPtr<UlilToonUnityController>> Controllers;
	TMap<FString, TObjectPtr<UBlendSpace>> BlendSpaces;
	TMap<FString, TObjectPtr<UAnimBlueprint>> FollowerBlueprints;
	TMap<FString, TObjectPtr<UAnimSequence>> PreparedSequences;
	TSet<UAnimSequence*> FinalizedPropertySequences;
	TMap<FString, TMap<FString, TArray<FlilToonUnityStateWrite>>> MaterialCandidatesBySkeleton;
	void AddReferencedObjects(FReferenceCollector& Collector);
};

void RegisterUnityAnimatorMotion(FlilToonUnityPackageImportContext& Context, const FUnityAnimationClipData& Clip,
	USkeleton* Skeleton, UAnimationAsset* Animation, UlilToonUnityStatePreset* Preset,
	const TArray<FString>& Unresolved, TConstArrayView<int32> WrittenBones = {}, TConstArrayView<FName> WrittenMorphs = {},
	const TMap<int32, uint8>& WrittenBoneChannels = {});
