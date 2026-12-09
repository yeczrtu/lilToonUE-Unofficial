#pragma once

#include "CoreMinimal.h"
#include "UnityModelImporterNodeNames.h"
#include "UnityPackageImportContext.h"

bool IsUnityModelEntry(const FUnityPackageFileEntry& Entry);
/** xxh64 of "Type:<TypeName>-><RegisteredName>0" for fileIdsGeneration 2 (measured on Unity-imported FBX files). */
int64 MakeUnityModelImporterLocalFileId(const TCHAR* TypeName, const FString& RegisteredName);
/**
 * The name ModelImporter gives an FBX material: / \ : * ? " < > | become '_'. It names
 * the Material subasset, keys its fileID and matches Remapped Materials entries.
 */
FString MakeUnityModelImporterMaterialName(const FString& FbxMaterialName);
int64 AddUnityModelImporterObjectName(
	TMap<int64, FString>& ParsedNames,
	TMap<int64, FString>* ParsedPaths,
	const TCHAR* TypeName,
	const FString& RegisteredName,
	const FString& ObjectName);
void ParseUnityModelObjectNames(FlilToonUnityPackageImportContext& Context, const FUnityPackageFileEntry& Entry);
void ParseUnityModelMaterialRemaps(FlilToonUnityPackageImportContext& Context, const FUnityPackageFileEntry& Entry);
void ParseUnityModelImportSettings(FlilToonUnityPackageImportContext& Context, const FUnityPackageFileEntry& Entry);
/** Effective ModelImporter nodeNameCollisionStrategy for a model entry and its .meta. */
EUnityNodeNameCollisionStrategy ResolveUnityNodeNameCollisionStrategy(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPackageFileEntry& Entry);
