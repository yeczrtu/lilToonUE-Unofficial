#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "lilToonImportSettings.generated.h"

/** Project Settings > Plugins > lilToon Import. */
UCLASS(config = Editor, defaultconfig, meta = (DisplayName = "lilToon Import"))
class UlilToonImportSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }

	/** Unity project folders searched for shaders that a package does not bundle. */
	UPROPERTY(config, EditAnywhere, Category = "Unity Package")
	TArray<FDirectoryPath> UnityShaderSearchDirectories;
};
