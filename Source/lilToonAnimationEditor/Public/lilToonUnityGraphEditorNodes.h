#pragma once
#include "CoreMinimal.h"
#include "AnimGraphNode_Base.h"
#include "K2Node.h"
#include "lilToonUnityGraphNodes.h"
#include "lilToonUnityGraphEditorNodes.generated.h"

UCLASS()
class LILTOONANIMATIONEDITOR_API UAnimGraphNode_lilToonUnityLayerCompose : public UAnimGraphNode_Base
{
 GENERATED_BODY()
public:
 UPROPERTY(EditAnywhere, Category=Settings) FAnimNode_lilToonUnityLayerCompose Node;
 UPROPERTY(EditAnywhere, Category="Write Profiles") bool bDiscoverConnectedProfiles = true;
 virtual FText GetNodeTitle(ENodeTitleType::Type Type) const override;
 virtual FText GetMenuCategory() const override;
 virtual void GetMenuActions(FBlueprintActionDatabaseRegistrar& Registrar) const override;
 virtual void GetRequiredExtensions(TArray<TSubclassOf<UAnimBlueprintExtension>>& OutExtensions) const override;
 virtual void BakeDataDuringCompilation(FCompilerResultsLog& MessageLog) override;
};
UCLASS()
class LILTOONANIMATIONEDITOR_API UK2Node_lilToonUnityConditions : public UK2Node
{
 GENERATED_BODY()
public:
 UPROPERTY(EditAnywhere, Category="Conditions") TArray<FlilToonUnityConditionRow> Conditions;
 UFUNCTION() TArray<FString> GetParameterOptions() const;
 UPROPERTY(EditAnywhere, Category="Timing") bool bHasExitTime = false;
 UPROPERTY(EditAnywhere, Category="Timing", meta=(EditCondition="bHasExitTime")) double ExitTimeSeconds = 0;
 virtual void AllocateDefaultPins() override;
 virtual FText GetNodeTitle(ENodeTitleType::Type Type) const override;
 virtual FText GetMenuCategory() const override;
 virtual void GetMenuActions(FBlueprintActionDatabaseRegistrar& Registrar) const override;
 virtual bool IsNodePure() const override { return true; }
 virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
 virtual void ExpandNode(FKismetCompilerContext& Compiler, UEdGraph* Graph) override;
};
