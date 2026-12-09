#pragma once

#include "UnityPackageImportContext.h"

class UWorld;

struct FUnitySceneNode
{
	int64 TransformFileId = 0;
	int64 ParentFileId = 0;
	FString Identity;
	FString Name;
	FTransform LocalTransform;
	FTransform WorldTransform;
	bool bValid = false;
};

struct FUnitySceneData
{
	FUnityPackageFileEntry* Source = nullptr;
	TMap<int64, FUnitySceneNode> Nodes;
	/** Exact scene Transform -> generated bone identity, captured while building YAML skins. */
	TMap<USkeletalMesh*, TMap<int64, FName>> SerializedBoneNames;
};

void ParseUnityScene(FlilToonUnityPackageImportContext& Context, FUnityPackageFileEntry& Entry);
void ResolveUnitySceneHierarchies(FlilToonUnityPackageImportContext& Context);
void PrepareUnityHierarchyMaterialSlots(FlilToonUnityPackageImportContext& Context);
TArray<UWorld*> CreateUnitySceneLevels(FlilToonUnityPackageImportContext& Context,
	FlilToonImportProgress Progress, float WorkBudget, bool& bCanceled);
