#pragma once
#include "UnityPackageImportContext.h"

class UlilToonUnityStatePreset;
struct FlilToonUnityControllerMotion;

UlilToonUnityStatePreset* CreateUnityStatePreset(FlilToonUnityPackageImportContext& Context,
	const FUnityAnimationClipData& Clip, const TArray<USkeletalMesh*>& Targets, TArray<FString>& OutUnresolved);

void BuildUnityAnimatorPropertyTracks(FlilToonUnityPackageImportContext& Context, const FUnityAnimationClipData& Clip,
	const TArray<USkeletalMesh*>& Targets, FlilToonUnityControllerMotion& Motion);
