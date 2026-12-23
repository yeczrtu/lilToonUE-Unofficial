#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "lilToonImportReport.generated.h"

UENUM()
enum class ElilToonUnityPackageDiagnosticSeverity : uint8
{
	Info,
	Warning,
	Error,
	Critical
};

/** One message of an import. */
USTRUCT()
struct FlilToonUnityPackageDiagnostic
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Diagnostic")
	ElilToonUnityPackageDiagnosticSeverity Severity = ElilToonUnityPackageDiagnosticSeverity::Info;

	UPROPERTY(VisibleAnywhere, Category = "Diagnostic")
	FName Code;

	UPROPERTY(VisibleAnywhere, Category = "Diagnostic")
	FString Message;

	UPROPERTY(VisibleAnywhere, Category = "Diagnostic")
	FString UnityGuid;

	UPROPERTY(VisibleAnywhere, Category = "Diagnostic")
	FString UnityPath;

	UPROPERTY(VisibleAnywhere, Category = "Diagnostic")
	FSoftObjectPath AssetPath;

	UPROPERTY(VisibleAnywhere, Category = "Diagnostic")
	TArray<FString> SuggestedActions;
};

USTRUCT()
struct FlilToonUnityPackageGeneratedAsset
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Asset")
	FString Role;

	UPROPERTY(VisibleAnywhere, Category = "Asset")
	FString UnityPath;

	UPROPERTY(VisibleAnywhere, Category = "Asset")
	FSoftObjectPath AssetPath;
};

/** A converted material and what it uses that the renderer does not draw. */
USTRUCT()
struct FlilToonUnityPackageMaterialSummary
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Material")
	FString UnityMaterialName;

	UPROPERTY(VisibleAnywhere, Category = "Material")
	FString UnityShaderPath;

	UPROPERTY(VisibleAnywhere, Category = "Material")
	FSoftObjectPath AssetPath;

	UPROPERTY(VisibleAnywhere, Category = "Material")
	TArray<FString> DroppedFeatures;
};

/** What one .unitypackage import made, and what it could not bring over. */
UCLASS()
class UlilToonUnityPackageImportReport : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, Category = "Import")
	FString SourcePackage;

	UPROPERTY(VisibleAnywhere, Category = "Import")
	FString SourcePackageHash;

	UPROPERTY(VisibleAnywhere, Category = "Import")
	FString DestinationRoot;

	UPROPERTY(VisibleAnywhere, Category = "Import")
	FDateTime ImportedAtUtc;

	UPROPERTY(VisibleAnywhere, Category = "Import")
	TArray<FlilToonUnityPackageMaterialSummary> Materials;

	UPROPERTY(VisibleAnywhere, Category = "Import")
	TArray<FlilToonUnityPackageDiagnostic> Diagnostics;

	UPROPERTY(VisibleAnywhere, Category = "Import")
	TArray<FString> MissingDependencies;

	UPROPERTY(VisibleAnywhere, Category = "Import")
	TArray<FlilToonUnityPackageGeneratedAsset> GeneratedAssets;
};
