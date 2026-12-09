#pragma once

#include "CoreMinimal.h"
#include "UnityPackageImportContext.h"

bool ImportFbxAssets(
	FlilToonUnityPackageImportContext& Context,
	FlilToonImportProgress EnterProgress,
	float WorkBudget);
/**
 * Populate Unity ModelImporter local fileID aliases from the bounded raw-uFBX
 * metadata cache. This must run before prefab synthesis so animationless and
 * non-humanoid model nodes can still receive prefab overrides and attachments.
 */
bool PopulateUnityFbxModelObjectNames(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPackageFileEntry& Entry);
const FUnityFbxMaterialMap* FindOrBuildUnityFbxMaterialMap(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid);
const FUnityFbxMorphTargetMap* FindOrBuildUnityFbxMorphTargetMap(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid);
