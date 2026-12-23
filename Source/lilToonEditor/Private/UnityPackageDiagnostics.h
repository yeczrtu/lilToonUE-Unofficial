#pragma once

#include "CoreMinimal.h"
#include "UnityPackageImportContext.h"
#include "lilToonImportReport.h"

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

