#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "lilToonVrm4uConversionLibrary.generated.h"

/** VRM4U's import material types that lilToon materials convert to. */
UENUM(BlueprintType)
enum class ElilToonVrm4uMaterialType : uint8
{
	MToonUnlit UMETA(DisplayName = "MToon Unlit"),
	MToonLit UMETA(DisplayName = "MToon Lit"),
	Subsurface,
	SubsurfaceProfile UMETA(DisplayName = "Subsurface Profile"),
};

USTRUCT(BlueprintType)
struct FlilToonVrm4uConversionSettings
{
	GENERATED_BODY()

	/** The VRM4U material type lilToon materials are converted to. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "lilToon|VRM4U")
	ElilToonVrm4uMaterialType MaterialType = ElilToonVrm4uMaterialType::MToonUnlit;

	/** Skeletal meshes: also assign the converted materials to the mesh's own slots (undoable). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "lilToon|VRM4U")
	bool bReplaceMeshSlots = false;

	/** Skeletal meshes: create or update a Blueprint that shows the mesh with the converted materials. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "lilToon|VRM4U")
	bool bCreatePreviewBlueprint = true;

	/** Rewrite outputs that were edited by hand since they were generated; otherwise they are kept. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "lilToon|VRM4U")
	bool bOverwriteEditedOutputs = false;
};

USTRUCT(BlueprintType)
struct FlilToonVrm4uConversionReport
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "lilToon|VRM4U")
	bool bSucceeded = false;

	/** "[Severity] Code: Text" per message. */
	UPROPERTY(BlueprintReadOnly, Category = "lilToon|VRM4U")
	TArray<FString> Messages;

	/** Assets the conversion created or rewrote. */
	UPROPERTY(BlueprintReadOnly, Category = "lilToon|VRM4U")
	TArray<TObjectPtr<UObject>> Outputs;
};

/** Editor scripting access to the VRM4U material conversion (the Content Browser menu does the same). */
UCLASS()
class UlilToonVrm4uConversionLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** True when VRM4U is enabled with everything the conversion uses. */
	UFUNCTION(BlueprintCallable, Category = "lilToon|VRM4U")
	static bool IsVrm4uAvailable();

	/** Why the conversion cannot run; empty when VRM4U is available. */
	UFUNCTION(BlueprintCallable, Category = "lilToon|VRM4U")
	static FString GetVrm4uUnavailableReason();

	/** Converts a VRM4U MToon material instance, or every slot of a skeletal mesh, to lilToon. */
	UFUNCTION(BlueprintCallable, Category = "lilToon|VRM4U")
	static FlilToonVrm4uConversionReport ConvertVrm4uTolilToon(UObject* Source, const FlilToonVrm4uConversionSettings& Settings);

	/** Converts a lilToon material (or its _UEStandard copy), or every slot of a skeletal mesh, to VRM4U. */
	UFUNCTION(BlueprintCallable, Category = "lilToon|VRM4U")
	static FlilToonVrm4uConversionReport ConvertlilToonToVrm4u(UObject* Source, const FlilToonVrm4uConversionSettings& Settings);

	/** Outputs that converting Source would rewrite although they were edited by hand since they were generated. */
	UFUNCTION(BlueprintCallable, Category = "lilToon|VRM4U")
	static TArray<FString> FindEditedConversionOutputs(UObject* Source, bool bTolilToon, const FlilToonVrm4uConversionSettings& Settings);
};
