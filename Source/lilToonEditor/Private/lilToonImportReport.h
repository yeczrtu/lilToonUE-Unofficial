#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "lilToonImportReport.generated.h"

UENUM(BlueprintType)
enum class ElilToonUnityPackageDiagnosticSeverity : uint8
{
	Info,
	Warning,
	Error,
	Critical
};

/** One message of an import. */
USTRUCT(BlueprintType)
struct FlilToonUnityPackageDiagnostic
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Diagnostic")
	ElilToonUnityPackageDiagnosticSeverity Severity = ElilToonUnityPackageDiagnosticSeverity::Info;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Diagnostic")
	FName Code;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Diagnostic")
	FString Message;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Diagnostic")
	FString UnityGuid;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Diagnostic")
	FString UnityPath;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Diagnostic")
	FSoftObjectPath AssetPath;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Diagnostic")
	TArray<FString> SuggestedActions;
};

USTRUCT(BlueprintType)
struct FlilToonUnityPackageGeneratedAsset
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Asset")
	FString Role;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Asset")
	FString UnityPath;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Asset")
	FSoftObjectPath AssetPath;
};

/** A converted material and what it uses that the renderer does not draw. */
USTRUCT(BlueprintType)
struct FlilToonUnityPackageMaterialSummary
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Material")
	FString UnityMaterialName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Material")
	FString UnityShaderPath;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Material")
	FSoftObjectPath AssetPath;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Material")
	TArray<FString> DroppedFeatures;
};

/** What one .unitypackage import made, and what it could not bring over. */
UCLASS(BlueprintType)
class UlilToonUnityPackageImportReport : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Import")
	FString SourcePackage;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Import")
	FString SourcePackageHash;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Import")
	FString DestinationRoot;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Import")
	FDateTime ImportedAtUtc;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Import")
	TArray<FlilToonUnityPackageMaterialSummary> Materials;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Import")
	TArray<FlilToonUnityPackageDiagnostic> Diagnostics;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Import")
	TArray<FString> MissingDependencies;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Import")
	TArray<FlilToonUnityPackageGeneratedAsset> GeneratedAssets;
};
