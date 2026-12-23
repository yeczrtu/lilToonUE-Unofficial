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
	/** Rebuilds the host materials in place and saves them. */
	UFUNCTION(BlueprintCallable, Category = "lilToon")
	static bool BuildHostMaterials();
};
