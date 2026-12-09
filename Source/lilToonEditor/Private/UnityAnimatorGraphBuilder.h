#pragma once

#include "CoreMinimal.h"
#include "lilToonUnityController.h"
#include "lilToonUnityGraphNodes.h"

class UAnimBlueprint;
class UBlendSpace;
class UMirrorDataTable;
struct FUnityAnimatorBoneBinding
{
	TArray<FString> AnimatorPaths;
	int32 HumanoidPart = INDEX_NONE;
	int32 HumanBone = INDEX_NONE;
};
/** Import-time data only; never serialized as a second executable graph. */
struct FUnityNativeAnimatorBuildData
{
	FlilToonAnimatorDefinition Definition;
	TArray<FlilToonUnityControllerMotion> Motions;
	/** Variants that additive layers play: the Skeleton reference pose composed with the Unity additive delta. */
	TArray<FlilToonUnityControllerMotion> AdditiveMotions;
	/** Variants that mirrored states play: Humanoid clips with the opposite Mirror, and their additive layer variants. */
	TArray<FlilToonUnityControllerMotion> MirrorMotions;
	TArray<FlilToonUnityControllerMotion> AdditiveMirrorMotions;
	TArray<FUnityAnimatorBoneBinding> Bones;
	TMap<FString, UBlendSpace*> BlendSpaces;
	UMirrorDataTable* MirrorTable = nullptr;
	TArray<FlilToonUnityWriteProfile> WriteProfiles;
	/** Write profile curve of each motion's sequence, keyed by the sequence path. */
	TMap<FString, FName> MotionProfiles;
	mutable TArray<FString> SourceNodeMappings;
};

bool BuildUnityAnimatorGraphs(UAnimBlueprint* Blueprint, UlilToonUnityController* Controller, const FUnityNativeAnimatorBuildData& Data, TArray<FString>& Diagnostics);
bool BuildUnityAnimatorFollowerGraph(UAnimBlueprint* Blueprint, TArray<FString>& Diagnostics);
bool ValidateUnityNativeAnimatorSource(const FlilToonAnimatorDefinition& Definition, TArray<FString>& Diagnostics);
/** Standard interpolation and no smoothing; works for assets and graph-owned BlendSpaces. */
bool ConfigureUnityNativeBlendSpace(UBlendSpace* Asset, const FlilToonUnityBlendTree& Tree, const TArray<FlilToonUnityControllerMotion>& Motions, bool bGraphSamples, TArray<FString>& Diagnostics, bool bAllowIncompleteAsset = false);
