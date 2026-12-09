#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "lilToonUnityController.h"
#include "lilToonUnityAnimatorComponent.generated.h"

class UlilToonUnityStateComponent;
class UlilToonUnityAnimInstance;

USTRUCT()
struct FlilToonUnityAnimatorMeshRestore
{
	GENERATED_BODY()
	UPROPERTY(Transient) TObjectPtr<USkeletalMeshComponent> Mesh;
	UPROPERTY(Transient) TSubclassOf<UAnimInstance> AnimationClass;
	UPROPERTY(Transient) FSingleAnimationPlayData SingleAnimation;
	UPROPERTY(Transient) TArray<FName> ManagedMorphs;
	UPROPERTY(Transient) TMap<FName, float> ManualMorphValues;
	EAnimationMode::Type Mode = EAnimationMode::AnimationBlueprint;
	EVisibilityBasedAnimTickOption VisibilityTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
	bool bTickEnabled = true;
	bool bAnimationEnabled = true;
};

/** Explicitly started; never changes an imported prefab's initial animation or visibility. */
UCLASS(ClassGroup=(lilToon), meta=(BlueprintSpawnableComponent))
class LILTOONRUNTIME_API UlilToonUnityAnimatorComponent : public UActorComponent
{
	GENERATED_BODY()
public:
	UlilToonUnityAnimatorComponent();
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FString SourcePrefabGuid;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FlilToonAnimatorObjectRef SourceAnimator;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Unity Animator") FString SourceAnimatorInstance;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Unity Animator") FString SourceAnimatorPath;
	/** Enables standard root motion extraction; movement is handled by the receiving Movement Component. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Unity Animator") bool bUnityApplyRootMotion = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Unity Animator") TArray<FName> MeshComponentNames;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Unity Animator") FName StateComponentName;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Unity Animator") TArray<TObjectPtr<UlilToonUnityController>> AvailableControllers;
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="Unity Animator") TObjectPtr<UlilToonUnityController> ActiveController;
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="Unity Animator") TArray<FString> Diagnostics;
	UFUNCTION(BlueprintCallable, Category="lilToon|Unity Animator") bool StartController(UlilToonUnityController* Controller);
	UFUNCTION(BlueprintCallable, Category="lilToon|Unity Animator") void StopController();
	UFUNCTION(BlueprintCallable, Category="lilToon|Unity Animator") bool SetFloat(const FString& Name, float Value);
	UFUNCTION(BlueprintCallable, Category="lilToon|Unity Animator") bool SetInteger(const FString& Name, int32 Value);
	UFUNCTION(BlueprintCallable, Category="lilToon|Unity Animator") bool SetBool(const FString& Name, bool Value);
	UFUNCTION(BlueprintCallable, Category="lilToon|Unity Animator") bool SetTrigger(const FString& Name);
	UFUNCTION(BlueprintCallable, Category="lilToon|Unity Animator") bool ResetTrigger(const FString& Name);
	UFUNCTION(BlueprintCallable, Category="lilToon|Unity Animator") bool SetLayerWeight(int32 Layer, float Weight);
	UFUNCTION(BlueprintPure, Category="lilToon|Unity Animator") FlilToonUnityAnimatorStateInfo GetState(int32 Layer = 0) const;
	void ApplyEvaluatedProperties(UlilToonUnityAnimInstance& Instance);
protected:
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
private:
	UAnimInstance* GetLeaderInstance() const;
	bool SetParameter(const FString& Name, ElilToonAnimatorParameterType Type, double Value);
	UPROPERTY(Transient) TObjectPtr<USkeletalMeshComponent> Leader;
	UPROPERTY(Transient) TArray<FlilToonUnityAnimatorMeshRestore> Restore;
	UPROPERTY(Transient) TObjectPtr<UlilToonUnityStateComponent> StateReceiver;
};
