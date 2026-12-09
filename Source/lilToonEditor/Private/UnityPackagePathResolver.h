#pragma once

#include "CoreMinimal.h"
#include "UnityPackageImportContext.h"

FString MakeSafeObjectName(const FString& InName);
FString NormalizeMaterialLookupKey(const FString& InName);
FString MakeUniqueGeneratedPackagePath(const FString& Root, const FString& SubPath, const FString& Prefix, const FString& Name);
FString MakeLongPackagePath(const FString& Root, const FString& SubPath, const FString& Prefix, const FString& Name);
FString MakeSafeUnityPackageSubPathFromDirectory(const FString& UnityDirectory, const FString& FallbackSubPath, bool bAllowEmpty);
FString MakeUnitySourceSubPath(const FString& UnityPath, const FString& UnitySourceRoot, const FString& FallbackSubPath);
FString MakeUnitySourceSubPath(const FlilToonUnityPackageImportContext& Context, const FString& UnityPath, const FString& FallbackSubPath);
FString MakeUnitySourceSubPath(const FlilToonUnityPackageImportContext& Context, const FUnityPackageFileEntry& Entry, const FString& FallbackSubPath);
FString GetPackageObjectName(const FString& LongPackageName);
FString MakeDefaultDestinationRoot(const FString& Filename);
FString CombineDestinationRootWithUnitySourceRoot(const FString& ImportParentRoot, const FString& UnitySourceRoot, const FString& SourcePackagePath);
FString InferUnityPackageSourceRoot(const FlilToonUnityPackageImportContext& Context);
