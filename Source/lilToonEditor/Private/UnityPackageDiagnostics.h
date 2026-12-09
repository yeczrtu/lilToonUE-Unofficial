#pragma once

#include "CoreMinimal.h"
#include "UnityPackageImportContext.h"
#include "lilToonUnityPackageImportData.h"

#include <initializer_list>

void AddDiagnostic(
	FlilToonUnityPackageImportContext& Context,
	ElilToonUnityPackageDiagnosticSeverity Severity,
	const FString& Code,
	const FString& Message,
	const FString& UnityGuid = FString(),
	const FString& UnityPath = FString(),
	UObject* Asset = nullptr);

void AddDiagnosticWithActions(
	FlilToonUnityPackageImportContext& Context,
	ElilToonUnityPackageDiagnosticSeverity Severity,
	const FString& Code,
	const FString& Message,
	std::initializer_list<const TCHAR*> SuggestedActions,
	const FString& UnityGuid = FString(),
	const FString& UnityPath = FString(),
	UObject* Asset = nullptr);

void AddGeneratedAsset(
	FlilToonUnityPackageImportContext& Context,
	const FString& Role,
	const FString& UnityGuid,
	const FString& UnityPath,
	UObject* Asset);

/** UnityFileId and Role identify the Unity object a later import can resolve to Asset; 0 and empty for other products. */
void AddGuidMapping(
	FlilToonUnityPackageImportContext& Context,
	const FString& UnityGuid,
	const FString& UnityPath,
	const FString& SourceHash,
	UObject* Asset,
	int64 UnityFileId = 0,
	const FString& Role = FString());
