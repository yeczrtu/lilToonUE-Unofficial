#pragma once

#include "CoreMinimal.h"

DECLARE_LOG_CATEGORY_EXTERN(LoglilToonMmdPmxImporter, Log, All);

#include "lilToonMmdPmxImporter.h"
#include "lilToonMmdPmxParser.h"
#include "lilToonMaterialDefinition.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceConstant.h"
#include "lilToonMaterialInstance.h"
#include "lilToonMmdImportData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "UObject/Package.h"

namespace lilToon::MmdImport::Private
{
struct FlilToonMmdImportedTexture
{
	TObjectPtr<UTexture2D> Texture = nullptr;
	FString SourcePath;
	bool bHasAlpha = false;
	bool bHasCutoutAlpha = false;
	bool bHasTranslucentAlpha = false;
};

struct FlilToonMmdMaterialAssets
{
	TObjectPtr<UlilToonMaterialInstance> lilToonMaterial = nullptr;
	TObjectPtr<UMaterialInstanceConstant> UEStandardMaterial = nullptr;
};

FString NormalizePackageRoot(FString Root);

FString MakeFixedGeneratedPackagePath(const FString& Root, const FString& SubPath, const FString& Prefix, const FString& Name);

FString MakeAssetObjectPath(const FString& PackageName);

template <typename T>
T* LoadOrCreateAsset(const FString& PackageName, bool* bOutCreated = nullptr)
{
	if (bOutCreated) *bOutCreated = false;
	if (T* ExistingAsset = Cast<T>(StaticLoadObject(T::StaticClass(), nullptr, *MakeAssetObjectPath(PackageName), nullptr, LOAD_NoWarn)))
	{
		ExistingAsset->Modify();
		ExistingAsset->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
		return ExistingAsset;
	}

	UPackage* Package = CreatePackage(*PackageName);
	if (bOutCreated) *bOutCreated = true;
	return NewObject<T>(
		Package,
		*GetPackageObjectName(PackageName),
		RF_Public | RF_Standalone | RF_Transactional);
}

void AddDiagnostic(
	UlilToonMmdImportReport* Report,
	ElilToonMmdDiagnosticSeverity Severity,
	const FString& Code,
	const FString& Message,
	const FString& SourcePath = FString(),
	UObject* Asset = nullptr);

void AddUnsupportedFeature(UlilToonMmdImportReport* Report, const FString& Feature);

void AddGeneratedAsset(
	UlilToonMmdImportReport* Report,
	TArray<UObject*>& CreatedAssets,
	const FString& Role,
	const FString& SourcePath,
	UObject* Asset);

bool IsDefaultHiddenMmdExpressionMaterial(const FString& MaterialName);

bool IsDefaultInvisiblePmxMaterial(const FlilToonMmdPmxMaterial& PmxMaterial);

bool WritePmxModelToFbx(
	const FlilToonMmdPmxModel& Model,
	const FString& FbxFilename,
	const TArray<FlilToonMmdPmxResolvedMorph>& ResolvedMorphs,
	TArray<FString>& OutWarnings,
	FString& OutError);

UlilToonMmdImportReport* CreateImportReportAsset(
	const FString& DestinationRoot,
	const FString& SourceFilename,
	const FlilToonMmdPmxModel& Model,
	TArray<UObject*>& CreatedAssets);

TMap<int32, FlilToonMmdImportedTexture> ImportPmxTextures(
	const FlilToonMmdPmxModel& Model,
	const FString& SourceFilename,
	const FString& DestinationRoot,
	UlilToonMmdImportReport* Report,
	TArray<UObject*>& CreatedAssets);

USkeletalMesh* ImportTemporaryFbxAsSkeletalMesh(
	const FString& FbxFilename,
	const FString& SourceFilename,
	const FString& DestinationRoot,
	const FString& AssetBaseName,
	const FlilToonMmdPmxImportOptions& Options,
	UlilToonMmdImportReport* Report,
	TArray<UObject*>& CreatedAssets);

TArray<FlilToonMmdMaterialAssets> CreatePmxMaterials(
	const FlilToonMmdPmxModel& Model,
	const TMap<int32, FlilToonMmdImportedTexture>& ImportedTextures,
	const FString& DestinationRoot,
	UlilToonMmdImportReport* Report,
	TArray<UObject*>& CreatedAssets);

void AssignMaterialsToSkeletalMesh(
	USkeletalMesh* SkeletalMesh,
	const FlilToonMmdPmxModel& Model,
	const TArray<FlilToonMmdMaterialAssets>& MaterialAssets);

UBlueprint* CreatePreviewBlueprint(
	const FString& SourceFilename,
	const FString& DestinationRoot,
	const FString& AssetBaseName,
	USkeletalMesh* SkeletalMesh,
	const FlilToonMmdPmxModel& Model,
	const TArray<FlilToonMmdMaterialAssets>& MaterialAssets,
	UlilToonMmdImportReport* Report,
	TArray<UObject*>& CreatedAssets);

void AddModelUnsupportedFeatureDiagnostics(const FlilToonMmdPmxModel& Model, UlilToonMmdImportReport* Report);
}
