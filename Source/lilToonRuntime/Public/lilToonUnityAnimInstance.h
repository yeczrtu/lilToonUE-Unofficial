#pragma once
#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "lilToonUnityController.h"
#include "lilToonUnityGraphNodes.h"
#include "lilToonUnityAnimInstance.generated.h"
class UlilToonUnityAnimatorComponent;
class USkeletalMeshComponent;

USTRUCT()
struct FlilToonUnityTransitionTriggers
{
 GENERATED_BODY()
 UPROPERTY() FName Notification;
 UPROPERTY() TArray<FName> Parameters;
};

/** Native graphs own pose, transition and time evaluation. This class only bridges controls and evaluated properties. */
UCLASS(Transient, Blueprintable)
class LILTOONRUNTIME_API UlilToonUnityAnimInstance : public UAnimInstance
{
	GENERATED_BODY()
public:
	UPROPERTY(Transient, BlueprintReadOnly, Category="Unity Animator") TObjectPtr<UlilToonUnityAnimatorComponent> Animator;
	UPROPERTY(Transient, BlueprintReadOnly, Category="Unity Animator") TObjectPtr<USkeletalMeshComponent> PoseSource;
	/** Called by a generated standard transition-start notify, never by a condition getter. */
	UFUNCTION(BlueprintCallable, Category="Unity Animator") void ConsumeTriggerAfterEvaluation(FName Variable);
	void ConsumeTransitionTriggers(FName Notification);
	UPROPERTY() TArray<FlilToonUnityStateBinding> CompiledStateBindings;
	UPROPERTY() TArray<FlilToonUnityTransitionTriggers> CompiledTriggerBindings;
	UPROPERTY() TArray<FName> CompiledConditionParameters;
	UPROPERTY() TArray<FlilToonUnityConditionSet> CompiledConditions;
 UFUNCTION(BlueprintPure, Category="Unity Animator", meta=(BlueprintThreadSafe))
 bool EvaluateUnityConditions(int32 RuleIndex, float StateElapsedTime) const;
 void CaptureParameterSnapshot();
 virtual void NativePostEvaluateAnimation() override;
protected:
 virtual bool HandleNotify(const FAnimNotifyEvent& Event) override;
private:
	TArray<FName> ConsumedTriggers;
	TMap<FName, double> ParameterSnapshot;
};
