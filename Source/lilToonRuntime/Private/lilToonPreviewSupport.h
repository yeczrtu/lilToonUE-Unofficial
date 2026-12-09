#pragma once

#include "CoreMinimal.h"

class UMaterialInstanceDynamic;
class UMaterialInterface;
class UObject;
class UWorld;

namespace lilToon::Preview
{
struct FMainLightSample
{
	FName Name = NAME_None;
	FLinearColor Direction = FLinearColor::Black;
	FLinearColor Color = FLinearColor::Black;
	bool bIsValid = false;
};

using FGetMaterial = TFunctionRef<UMaterialInterface*(int32)>;
using FSetMaterial = TFunctionRef<void(int32, UMaterialInterface*)>;

/** Includes ordinary MIC intermediates and stops on a malformed parent cycle. */
bool IsMaterialInParentChain(const UMaterialInterface* Source, const UMaterialInterface* Material);

/** Refresh only state-owned lilToon wrappers after an inherited parent change. */
void RefreshRuntimeMaterialBaseProperties(const UMaterialInterface* Source);

/**
 * Installs plugin-owned preview MIDs while preserving the exact source
 * material. An externally supplied MID is treated as a source and is wrapped,
 * never adopted as a controller-owned preview instance.
 */
void RefreshMaterialOverrides(
	UObject* Owner,
	int32 NumMaterials,
	const TCHAR* InstanceNamePrefix,
	FGetMaterial GetMaterial,
	FSetMaterial SetMaterial,
	TArray<TObjectPtr<UMaterialInterface>>& SourceMaterials,
	TArray<TObjectPtr<UMaterialInstanceDynamic>>& PreviewInstances);

void RestoreMaterialOverrides(
	FGetMaterial GetMaterial,
	FSetMaterial SetMaterial,
	TArray<TObjectPtr<UMaterialInterface>>& SourceMaterials,
	TArray<TObjectPtr<UMaterialInstanceDynamic>>& PreviewInstances);

/** Shared per-world/per-frame lookup used by both skeletal and static paths. */
FMainLightSample FindMainDirectionalLight(const UWorld* World, float IntensityScale);

void ApplyMainLight(
	const FMainLightSample& Sample,
	const TArray<TObjectPtr<UMaterialInterface>>& SourceMaterials,
	const TArray<TObjectPtr<UMaterialInstanceDynamic>>& PreviewInstances);
}
