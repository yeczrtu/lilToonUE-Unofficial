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

struct FPriorUnityMaterialCandidate
{
	FString UnityGuid;
	FString UnityPath;
	FSoftObjectPath MaterialPath;
	FString ReportPath;
	FDateTime ImportedAtUtc;
	FSoftObjectPath UEStandardMaterialPath;
};

struct FPriorUnityMaterialSettings
{
	bool bFoundSource = false;
	bool bFoundUEStandard = false;
	ElilToonMaterialRenderPipeline RenderPipeline = ElilToonMaterialRenderPipeline::ProjectDefault;
	TStrongObjectPtr<UMaterialInterface> Parent;
	TStrongObjectPtr<UMaterialInterface> UEStandardParent;
};

TArray<FPriorUnityMaterialCandidate> FindPriorMaterialSettingsCandidates(const FlilToonUnityPackageImportContext& Context);
FPriorUnityMaterialSettings FindPriorMaterialSettings(
	FlilToonUnityPackageImportContext& Context, const FString& UnityGuid, const FString& UnityPath,
	const TArray<FPriorUnityMaterialCandidate>& Candidates);


bool CreateMaterialAssets(
	FlilToonUnityPackageImportContext& Context,
	FlilToonImportProgress EnterProgress,
	float WorkBudget);

bool CreateNiagaraAssets(
	FlilToonUnityPackageImportContext& Context,
	FlilToonImportProgress EnterProgress,
	float WorkBudget);

bool ImportUnityAnimationClipAssets(
	FlilToonUnityPackageImportContext& Context,
	FlilToonImportProgress EnterProgress,
	float WorkBudget);

TArray<UBlueprint*> CreatePreviewBlueprints(
	FlilToonUnityPackageImportContext& Context,
	FlilToonImportProgress EnterProgress,
	float WorkBudget,
	bool& bOutOperationCanceled);

void FinalizeDescriptor(FlilToonUnityPackageImportContext& Context);

FString MakeUnityParticleSystemKey(const FUnityParticleSystemData& ParticleSystem);

/**
 * Rotation appended to a converted Unity rotation so that a particle
 * component's local axes equal the Unity Transform's local axes. Emitter-local
 * vectors therefore use Unity components unchanged (times 100 for length).
 */
FQuat GetUnityParticleComponentBasis();

/**
 * ShapeModule position and rotation in particle-system local space (Unity
 * values). The Niagara component sits in this frame, so the emitter's local
 * axes are the shape's axes.
 */
FTransform MakeUnityParticleShapeTransform(const FUnityParticleSystemData& ParticleSystem);

FLinearColor FindUnitySerializedColor(
	const FUnityMaterialData& Material,
	std::initializer_list<const TCHAR*> Keys,
	const FLinearColor& DefaultValue);

/** Applies the importer's color-space policy to a serialized Unity color; alpha is unchanged. */
FLinearColor ConvertUnitySerializedColorToLinear(
	const FlilToonUnityPackageImportContext& Context,
	const FLinearColor& Color);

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
