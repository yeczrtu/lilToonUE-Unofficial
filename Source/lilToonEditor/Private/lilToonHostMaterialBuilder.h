#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "lilToonHostMaterialBuilder.generated.h"

/** Writes the plugin's host materials. Run after changing the parameter table; the materials are committed assets. */
UCLASS()
class UlilToonHostMaterialLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Rebuilds M_lilToon and M_lilToonFakeShadow in place and saves them. */
	UFUNCTION(BlueprintCallable, Category = "lilToon")
	static bool BuildHostMaterials();

	/** Creates or updates a host instance at PackagePath/AssetName with the values of an old lilToon material. */
	UFUNCTION(BlueprintCallable, Category = "lilToon")
	static class UMaterialInstanceConstant* ConvertMaterial(const class UlilToonMaterialInstance* Source, const FString& PackageName, TArray<FString>& OutDropped);
};
