#pragma once

#include "CoreMinimal.h"

class UAssetImportTask;
class UObject;
class USkeletalMesh;
class UStaticMesh;
struct FlilToonUnityPackageImportContext;
struct FUnityPackageFileEntry;

void ClearGeneratedAssetImportSourceFiles(UObject* Asset);
void ClearInterchangeAssetImportStandaloneObjects(UObject* Asset);
void ClearStandaloneFlagsInOwnedObjectTree(UObject* Root);
// Register the mesh's actual morph names on its skeleton, preserving existing curve metadata.
void RegisterImportedMorphTargetCurves(USkeletalMesh* SkeletalMesh);
// Unity keeps float normals, tangents and UVs. Build with a 16-bit tangent basis and
// 32-bit UVs instead of UE's 8-bit/FP16 defaults; rebuilds only when a setting changes.
void ApplyUnityMeshVertexPrecision(USkeletalMesh* SkeletalMesh);
void ApplyUnityMeshVertexPrecision(UStaticMesh* StaticMesh);
// A build served from the DDC drops morph targets without deltas and marks them garbage,
// but leaves them on the mesh under their names. The next build that misses the DDC finds
// them by name and fails check(IsValid(MorphTarget)). Move them off the mesh and report it.
void DetachDiscardedMorphTargets(
	FlilToonUnityPackageImportContext& Context,
	USkeletalMesh* SkeletalMesh,
	const FString& UnityGuid,
	const FString& UnityPath);
bool ConfigureUnityAssetImportTaskDestination(
	const FlilToonUnityPackageImportContext& Context,
	UAssetImportTask* Task,
	const FString& BaseDestinationName);
const FUnityPackageFileEntry* FindSourceEntryForImportTask(
	const FlilToonUnityPackageImportContext& Context,
	const UAssetImportTask* Task);
