#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "lilToonCompiledMaterial.h"
#include "lilToonMaterialDefinition.h"
#include "lilToonDynamicMaterial.generated.h"

class UlilToonMaterialInstance;
class USkinnedAsset;

DECLARE_MULTICAST_DELEGATE_OneParam(FlilToonDynamicMaterialChanged, class UlilToonDynamicMaterial*);

/**
 * Per-component, transient lilToon authoring state. It lets an actor override a
 * shared material asset without mutating that asset or exposing mutable data to
 * scene proxies.
 */
UCLASS(BlueprintType, Transient)
class LILTOONRUNTIME_API UlilToonDynamicMaterial : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintPure, Category = "lilToon")
	UlilToonMaterialInstance* GetParent() const
	{
		return Parent;
	}

	FName GetSourceMaterialSlotName() const
	{
		return SourceMaterialSlotName;
	}

	USkinnedAsset* GetSourceSkinnedAsset() const
	{
		return SourceSkinnedAsset;
	}

	UFUNCTION(BlueprintPure, Category = "lilToon")
	FlilToonMaterialDefinition GetMaterialDefinition() const
	{
		return MaterialDefinition;
	}

	const FlilToonMaterialDefinition& GetMaterialDefinitionRef() const
	{
		return MaterialDefinition;
	}

	UFUNCTION(BlueprintCallable, Category = "lilToon")
	void SetMaterialDefinition(const FlilToonMaterialDefinition& Definition);

	/** Explicit mode change: apply the source shader render-state defaults. */
	UFUNCTION(BlueprintCallable, Category = "lilToon")
	void SetBlendMode(ElilToonBlendMode BlendMode);

	UFUNCTION(BlueprintCallable, Category = "lilToon")
	void ResetToParent();

	UFUNCTION(BlueprintPure, Category = "lilToon")
	int64 GetRevision() const
	{
		return static_cast<int64>(Revision);
	}

	TSharedRef<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe> GetCompiledMaterialSnapshot() const;
	FlilToonDynamicMaterialChanged& OnChanged()
	{
		return Changed;
	}

private:
	friend class UlilToonSkeletalMeshComponent;
	void Initialize(
		UlilToonMaterialInstance* InParent,
		USkinnedAsset* InSourceSkinnedAsset,
		FName InSourceMaterialSlotName);
	void InvalidateCompiledMaterial();

	UPROPERTY(Transient, BlueprintReadOnly, Category = "lilToon", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UlilToonMaterialInstance> Parent;

	UPROPERTY(Transient)
	FName SourceMaterialSlotName = NAME_None;

	UPROPERTY(Transient)
	TObjectPtr<USkinnedAsset> SourceSkinnedAsset;

	UPROPERTY(Transient, VisibleAnywhere, BlueprintReadOnly, Category = "lilToon", meta = (AllowPrivateAccess = "true"))
	FlilToonMaterialDefinition MaterialDefinition;

	uint64 Revision = 1;
	mutable uint64 CompiledRevision = 0;
	mutable uint64 CompilerGeneration = 0;
	mutable TSharedPtr<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe> CompiledSnapshot;
	FlilToonDynamicMaterialChanged Changed;
};
