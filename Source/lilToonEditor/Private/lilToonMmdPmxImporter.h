#pragma once

#include "CoreMinimal.h"

class UObject;
class UlilToonMmdImportReport;

struct FlilToonMmdPmxImportOptions
{
	bool bImportMorphTargets = true;
	bool bCreatePreviewBlueprint = true;
	bool bTranslateMaterials = true;
};

struct FlilToonMmdPmxImportResult
{
	UObject* PrimaryAsset = nullptr;
	UlilToonMmdImportReport* Report = nullptr;
	TArray<UObject*> CreatedAssets;
};

class FlilToonMmdPmxImporter
{
public:
	UObject* ImportPmx(
		const FString& Filename,
		UObject* InParent,
		FName InName,
		bool& bOutOperationCanceled,
		TArray<UObject*>& OutCreatedAssets,
		const FlilToonMmdPmxImportOptions& Options = FlilToonMmdPmxImportOptions());

	FlilToonMmdPmxImportResult ImportPmxToDestination(
		const FString& Filename,
		const FString& ImportParentPath,
		const FString& ImportName,
		const FlilToonMmdPmxImportOptions& Options = FlilToonMmdPmxImportOptions());
};
