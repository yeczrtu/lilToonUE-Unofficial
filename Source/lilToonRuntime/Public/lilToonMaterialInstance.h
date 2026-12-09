#pragma once

#include "CoreMinimal.h"
#include "Materials/MaterialInstanceConstant.h"
#include "lilToonCompiledMaterial.h"
#include "lilToonMaterialDefinition.h"
#include "lilToonMaterialInstance.generated.h"

class UMaterialInterface;
class UMaterialInstanceDynamic;
class UlilToonMaterialInstance;

DECLARE_MULTICAST_DELEGATE_TwoParams(
	FlilToonMaterialDefinitionChanged,
	const UlilToonMaterialInstance*,
	uint64);

UCLASS(BlueprintType)
class LILTOONRUNTIME_API UlilToonMaterialInstance : public UMaterialInstanceConstant
{
	GENERATED_BODY()

public:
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

	template <typename MutatorType>
	void EditMaterialDefinition(MutatorType&& Mutator)
	{
		FlilToonMaterialDefinition EditedDefinition = MaterialDefinition;
		Forward<MutatorType>(Mutator)(EditedDefinition);
		SetMaterialDefinition(EditedDefinition);
	}

	TSharedRef<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe> GetCompiledMaterialSnapshot() const;

	static FlilToonMaterialDefinitionChanged& OnlilToonMaterialDefinitionChanged();
	static const UlilToonMaterialInstance* FindlilToonMaterial(const UMaterialInterface* MaterialInterface);

	/** Publish Definition uniforms while retaining the dynamic instance's cooked parent permutation. */
	static void ApplyUEStandardParameterOverrides(
		UMaterialInstanceDynamic* MaterialInstance,
		const FlilToonMaterialDefinition& Definition);

	/** State-owned uniforms for component preview MIDs; absent on authored material assets. */
	UMaterialInstanceDynamic* GetUEStandardRuntimeParameterOverrides() const
	{
		return UEStandardRuntimeParameterOverrides;
	}

#if WITH_EDITOR
	static void ApplyUEStandardParameterOverrides(
		UMaterialInstanceConstant* MaterialInstance,
		const FlilToonMaterialDefinition& Definition);
	void ApplyUEStandardParameterOverrides();
	bool SynclilToonParametersFromUnityAliases();
	virtual void PreEditChange(FProperty* PropertyAboutToChange) override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditUndo() override;
#endif

private:
	friend class UlilToonUnityStateComponent;

	static UlilToonMaterialInstance* CreateUEStandardRuntimeInstance(
		UObject* Owner,
		UMaterialInterface* SourceMaterial);

	void SynchronizeFakeShadowOnlyColorEdit(
		const FLinearColor& PreviousBaseColor,
		const FLinearColor& PreviousFakeShadowColor);
	void NotifyMaterialDefinitionChanged();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "lilToon", meta = (AllowPrivateAccess = "true"))
	FlilToonMaterialDefinition MaterialDefinition;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> UEStandardRuntimeParameterOverrides;

	uint64 MaterialRevision = 1;
	mutable uint64 CompiledMaterialRevision = 0;
	mutable uint64 CompiledMaterialCompilerGeneration = 0;
	mutable TSharedPtr<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe> CompiledMaterialSnapshot;

#if WITH_EDITOR
	FLinearColor PreEditBaseColor = FLinearColor::White;
	FLinearColor PreEditFakeShadowColor = FLinearColor::White;
	bool bHasPreEditFakeShadowColors = false;
#endif
};
