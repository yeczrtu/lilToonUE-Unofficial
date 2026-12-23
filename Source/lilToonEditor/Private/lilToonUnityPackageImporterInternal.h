#pragma once

#include "CoreMinimal.h"
#include "UnityPackageImportContext.h"
#include "lilToonUnityPackageImporter.h"
#include "UObject/StrongObjectPtr.h"
#include "Materials/MaterialInterface.h"

#include <initializer_list>

class UBlueprint;

namespace UE::lilToon::UnityPackage::Private
{
FString GetEnumValueName(const UEnum* Enum, int64 Value);


bool CreateMaterialAssets(
	FlilToonUnityPackageImportContext& Context,
	FlilToonImportProgress EnterProgress,
	float WorkBudget);

TArray<UBlueprint*> CreatePreviewBlueprints(
	FlilToonUnityPackageImportContext& Context,
	FlilToonImportProgress EnterProgress,
	float WorkBudget,
	bool& bOutOperationCanceled);

FString ResolveCollisionFreeSafeDestinationRoot(
	const FString& RequestedRoot,
	const FString& SourcePackagePath,
	const FString& PackageHash,
	TFunctionRef<bool(const FString&)> IsOccupied);

bool BuildImportedAssetDestinationPlan(
	const FlilToonUnityPackageImportContext& Context,
	TMap<FString, FPlannedAssetDestination>& OutDestinations,
	FString& OutError);

void FinalizeImportResultContract(
	FImportResult& Result,
	bool bOperationCanceled,
	UObject* CandidatePrimaryAsset);

TArray<float> ResolveUnityBlendShapeFrameWeights(
	const FUnityFbxMorphTargetInfo::FChannel& Channel,
	float UnityWeight);
}
