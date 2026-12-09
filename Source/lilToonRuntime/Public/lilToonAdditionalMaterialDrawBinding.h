#pragma once

#include "CoreMinimal.h"
#include "lilToonAdditionalMaterialDrawBinding.generated.h"

class UMaterialInterface;

/** Origin of a component-local repeated section draw. */
UENUM(BlueprintType)
enum class ElilToonAdditionalMaterialBindingSource : uint8
{
	Manual = 0,
	UnityImport = 1
};

/** Fail-closed result of validating the retained mesh/LOD/section proof. */
UENUM(BlueprintType)
enum class ElilToonAdditionalMaterialBindingStatus : uint8
{
	Resolved = 0,
	Unresolved = 1,
	Ambiguous = 2,
	Stale = 3
};

/** Public, topology-free view returned by component APIs and Details panels. */
USTRUCT(BlueprintType)
struct LILTOONRUNTIME_API FlilToonAdditionalMaterialDrawBindingInfo
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Additional Materials")
	FName TargetMaterialSlotName = NAME_None;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Additional Materials")
	TArray<TObjectPtr<UMaterialInterface>> EffectiveMaterials;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Additional Materials")
	ElilToonAdditionalMaterialBindingSource Source =
		ElilToonAdditionalMaterialBindingSource::Manual;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Additional Materials")
	ElilToonAdditionalMaterialBindingStatus Status =
		ElilToonAdditionalMaterialBindingStatus::Unresolved;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Additional Materials")
	bool bHasUEOverride = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Additional Materials")
	bool bKeepUEOverrideOnReimport = false;

	/** Shown or hidden. Only a Resolved binding draws, and a hidden material slot hides its additional draws too. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Additional Materials")
	bool bVisible = true;

	/** The visibility was set in UE instead of following the imported Unity Renderer. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Additional Materials")
	bool bHasVisibilityOverride = false;
};

/** Exact section target retained privately on the owning component. */
USTRUCT()
struct FlilToonAdditionalMaterialDrawSection
{
	GENERATED_BODY()

	UPROPERTY()
	int32 LODIndex = INDEX_NONE;

	UPROPERTY()
	int32 SectionIndex = INDEX_NONE;

	UPROPERTY()
	int32 ExpectedMaterialSlotIndex = INDEX_NONE;

	UPROPERTY()
	FName ExpectedMaterialSlotName = NAME_None;
};

/** Complete section-to-effective-slot fingerprint for one render LOD. */
USTRUCT()
struct FlilToonAdditionalMaterialDrawLodLayout
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<int32> EffectiveMaterialSlotIndicesBySection;
};

/**
 * Serialized component-local proof and values.  Components expose only the
 * topology-free Info projection; import identities and raw layouts never leave
 * the internal importer/runtime path.
 */
USTRUCT()
struct FlilToonAdditionalMaterialDrawBinding
{
	GENERATED_BODY()

	UPROPERTY()
	FName TargetMaterialSlotName = NAME_None;

	UPROPERTY()
	int32 TargetMaterialSlotIndex = INDEX_NONE;

	UPROPERTY()
	TArray<TObjectPtr<UMaterialInterface>> ImportedMaterials;

	/** Initial owner state for sections of a combined Unity model. */
	UPROPERTY()
	bool bImportedRendererVisible = true;

	UPROPERTY()
	TArray<TObjectPtr<UMaterialInterface>> OverrideMaterials;

	UPROPERTY()
	bool bHasUEOverride = false;

	/** UE-side visibility. While unset, the binding follows bImportedRendererVisible. */
	UPROPERTY()
	bool bHasVisibilityOverride = false;

	UPROPERTY()
	bool bVisibleOverride = true;

	UPROPERTY()
	bool bKeepUEOverrideOnReimport = false;

	UPROPERTY()
	ElilToonAdditionalMaterialBindingSource Source =
		ElilToonAdditionalMaterialBindingSource::Manual;

	/** Import-time proof result. Runtime topology checks can only make it stricter. */
	UPROPERTY()
	ElilToonAdditionalMaterialBindingStatus ImportedResolution =
		ElilToonAdditionalMaterialBindingStatus::Resolved;

	/** Opaque input identity, retained only to merge the same imported owner. */
	UPROPERTY()
	FString ImportIdentity;

	UPROPERTY()
	TObjectPtr<UObject> ExpectedMesh = nullptr;

	UPROPERTY()
	TArray<FlilToonAdditionalMaterialDrawSection> Sections;

	UPROPERTY()
	TArray<FlilToonAdditionalMaterialDrawLodLayout> ExpectedLodLayouts;
};
