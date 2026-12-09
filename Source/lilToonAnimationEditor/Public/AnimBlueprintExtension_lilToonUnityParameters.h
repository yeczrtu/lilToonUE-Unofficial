#pragma once
#include "AnimBlueprintExtension.h"
#include "lilToonUnityGraphNodes.h"
#include "lilToonUnityController.h"
#include "AnimBlueprintExtension_lilToonUnityParameters.generated.h"

UCLASS()
class LILTOONANIMATIONEDITOR_API UAnimBlueprintExtension_lilToonUnityParameters : public UAnimBlueprintExtension
{
 GENERATED_BODY()
public:
 UPROPERTY() TArray<FlilToonUnityStateBinding> ImportedStates;
 int32 RegisterCompiledRule(const TArray<FlilToonUnityConditionRow>& Conditions, bool bHasExitTime, double ExitTimeSeconds);
private:
 TMap<FString, int32> RuleIndices;
 TArray<FlilToonUnityConditionSet> CompiledRules;
 UPROPERTY() FAnimSubsystem_lilToonUnityParameters Subsystem;
 virtual void HandleBeginCompilation(IAnimBlueprintCompilerCreationContext& Context) override;
 virtual void HandleCopyTermDefaultsToDefaultObject(UObject* DefaultObject, IAnimBlueprintCopyTermDefaultsContext& Context, IAnimBlueprintExtensionCopyTermDefaultsContext& ExtensionContext) override;
};
