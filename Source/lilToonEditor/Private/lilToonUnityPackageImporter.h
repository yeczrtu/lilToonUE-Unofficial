#pragma once

#include "CoreMinimal.h"

class UObject;
class UPackage;
class UlilToonUnityPackageImportReport;

struct FlilToonUnityPackageImportOptions
{
	FString DestinationRoot;
	bool bImportMorphTargets = true;
	bool bTranslateMaterials = true;
	bool bCreatePreviewBlueprint = true;
	/** Unity project folders searched for shaders the package does not bundle. */
	TArray<FString> UnityShaderSearchDirectories;
	/**
	 * Binds material and texture references whose GUID is not in the package to
	 * an earlier import's asset, or to a placeholder below UnityReferenceRoot that a
	 * later import replaces with a redirector. The factory takes this from project settings.
	 */
	bool bResolveReferencesAcrossImports = false;
	FString UnityReferenceRoot;
};

class FlilToonUnityPackageImporter;

namespace UE::lilToon::UnityPackage
{
struct FImportPlan;

enum class EImportStatus : uint8
{
	Succeeded,
	PartiallySucceeded,
	Canceled,
	Failed
};

/** Immutable inputs to a single import attempt. */
struct FImportRequest
{
	FString SourcePackagePath;
	UObject* ImportParent = nullptr;
	FName ImportName = NAME_None;
	FlilToonUnityPackageImportOptions Options;
};

/** Explicit outcome; callers no longer have to infer failure from a report asset. */
struct FImportResult
{
	EImportStatus Status = EImportStatus::Failed;
	UObject* PrimaryAsset = nullptr;
	UlilToonUnityPackageImportReport* Report = nullptr;
	TArray<UObject*> CreatedAssets;
	/** Placeholder and redirector packages below the Unity reference root that this import created or changed. */
	TArray<UPackage*> ModifiedReferencePackages;
	FString Error;
	/** True when a rollback could not delete every asset this import created. */
	bool bMayHaveModifiedExistingAssets = false;

	bool IsSuccess() const { return Status == EImportStatus::Succeeded || Status == EImportStatus::PartiallySucceeded; }
	bool WasCanceled() const { return Status == EImportStatus::Canceled; }
};

}

class FlilToonUnityPackageImporter
{
public:
	UE::lilToon::UnityPackage::FImportResult ImportUnityPackage(
		const UE::lilToon::UnityPackage::FImportRequest& Request);
};
