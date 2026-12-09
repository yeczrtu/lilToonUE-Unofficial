#pragma once

#include "UnityPackageImportContext.h"
#include "lilToonUnityStateComponent.h"

struct FUnityAnimationAnimatorOwner;

void AppendUnityAnimatorRootTransformTarget(const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer, const FUnityAnimationAnimatorOwner& Owner,
	FName ComponentName, const FTransform& ComponentTransform, TArray<FlilToonUnityStateTarget>& OutTargets);

void AppendUnitySkeletalStateTargets(FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers, USkeletalMesh* Mesh,
	FName ComponentName, TArray<FlilToonUnityStateTarget>& OutTargets);

void AppendUnityComponentTransformTarget(const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer, FName ComponentName, const FTransform& ComponentTransform,
	TArray<FlilToonUnityStateTarget>& OutTargets);

void AppendUnitySceneTransformHierarchy(const FlilToonUnityPackageImportContext& Context,
	UBlueprint* Blueprint, USceneComponent* RootComponent, const FString& PrefabGuid,
	const TSet<FString>& RequestedPaths, TArray<FlilToonUnityStateTarget>& OutTargets);

bool CanBindUnityStateWrite(const FlilToonUnityStateWrite& Write, const FlilToonUnityStateTarget& Target);
void AppendUnityStaticStateTarget(const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer, FName ComponentName, const TArray<UMaterialInterface*>& Materials,
	TArray<FlilToonUnityStateTarget>& OutTargets);
void FinalizeUnityStatePresetBindings(FlilToonUnityPackageImportContext& Context, const TArray<class UBlueprint*>& Blueprints);
