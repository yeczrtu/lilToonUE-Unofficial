#include "AnimBlueprintExtension_lilToonUnityParameters.h"
#include "Animation/AnimBlueprint.h"
#include "EdGraph/EdGraph.h"
#include "lilToonUnityAnimInstance.h"
#include "lilToonUnityGraphEditorNodes.h"
#include "AnimStateNode.h"
#include "AnimGraphNode_StateMachine.h"
#include "AnimStateTransitionNode.h"
#include "K2Node_VariableGet.h"

int32 UAnimBlueprintExtension_lilToonUnityParameters::RegisterCompiledRule(const TArray<FlilToonUnityConditionRow>& Conditions, bool bHasExitTime, double ExitTimeSeconds)
{
 FString Key = FString::Printf(TEXT("%d:%.17g"), bHasExitTime, ExitTimeSeconds);
 for (const auto& Row : Conditions) { const FString Name = Row.Parameter.ToString(); Key += FString::Printf(TEXT("|%d:%s:%d:%d:%.17g"), Name.Len(), *Name, static_cast<int32>(Row.Type), static_cast<int32>(Row.Comparison), Row.Threshold); }
 if (const auto* Index = RuleIndices.Find(Key)) { return *Index; }
 const int32 Index = CompiledRules.Num(); auto& Rule = CompiledRules.AddDefaulted_GetRef(); Rule.Conditions = Conditions; Rule.bHasExitTime = bHasExitTime; Rule.ExitTimeSeconds = ExitTimeSeconds; RuleIndices.Add(Key, Index); return Index;
}

void UAnimBlueprintExtension_lilToonUnityParameters::HandleBeginCompilation(IAnimBlueprintCompilerCreationContext&)
{
 RuleIndices.Reset(); CompiledRules.Reset();
 // New standard transitions created in the editor need the same native notify
 // as imported ones. Set it before graph duplication and state-machine baking.
 TArray<UEdGraph*> Graphs; GetAnimBlueprint()->GetAllGraphs(Graphs);
 for (const auto* Graph : Graphs) for (UEdGraphNode* Node : Graph->Nodes)
 {
  auto* Transition = Cast<UAnimStateTransitionNode>(Node);
  if (!Transition || !Transition->BoundGraph || !Transition->TransitionStart.NotifyName.IsNone()) { continue; }
  const bool HasTrigger = Transition->BoundGraph->Nodes.ContainsByPredicate([](const UEdGraphNode* N)
  {
   const auto* Rule = Cast<UK2Node_lilToonUnityConditions>(N);
   return Rule && Rule->Conditions.ContainsByPredicate([](const auto& Row) { return Row.Type == ElilToonAnimatorParameterType::Trigger; });
  });
  if (HasTrigger) { Transition->TransitionStart.NotifyName = FName(*(TEXT("UnityTransition_") + Transition->NodeGuid.ToString(EGuidFormats::Digits))); }
 }
}

void UAnimBlueprintExtension_lilToonUnityParameters::HandleCopyTermDefaultsToDefaultObject(UObject* DefaultObject, IAnimBlueprintCopyTermDefaultsContext&, IAnimBlueprintExtensionCopyTermDefaultsContext&)
{
 auto* Instance = Cast<UlilToonUnityAnimInstance>(DefaultObject); if (!Instance) { return; }
 Instance->CompiledConditions = CompiledRules;
 Instance->CompiledStateBindings.Reset(); Instance->CompiledTriggerBindings.Reset(); Instance->CompiledConditionParameters.Reset();
 TMap<FGuid, TArray<FlilToonUnityStateBinding>> StatesByNode;
 TMap<FGuid, int32> LayersByGraph;
 for (const auto& Source : ImportedStates) { StatesByNode.FindOrAdd(Source.GraphNodeGuid).Add(Source); LayersByGraph.Add(Source.LayerGraphGuid, Source.Layer); }
 TArray<UEdGraph*> Graphs; GetAnimBlueprint()->GetAllGraphs(Graphs);
 for (const auto* Graph : Graphs) for (const UEdGraphNode* Node : Graph->Nodes)
 {
  if (const auto* Rule = Cast<UK2Node_lilToonUnityConditions>(Node)) for (const auto& Row : Rule->Conditions) { Instance->CompiledConditionParameters.AddUnique(Row.Parameter); }
  TArray<FlilToonUnityStateBinding> Sources = StatesByNode.FindRef(Node->NodeGuid);
  if (Sources.IsEmpty() && Node->IsA<UAnimStateNode>())
  {
   for (const UObject* Outer = Graph; Outer; Outer = Outer->GetOuter()) if (const auto* LayerGraph = Cast<UEdGraph>(Outer))
   {
    if (const auto* Layer = LayersByGraph.Find(LayerGraph->GraphGuid))
    { auto& Added = Sources.AddDefaulted_GetRef(); Added.Layer = *Layer; Added.LayerGraphGuid = LayerGraph->GraphGuid; Added.GraphNodeGuid = Node->NodeGuid; break; }
   }
  }
  for (const auto& Source : Sources)
  {
   auto Binding = Source;
   if (const auto* State = Cast<UAnimStateNode>(Node))
   {
    Binding.MachineName = Graph->GetFName(); Binding.StateName = FName(*State->GetStateName()); Binding.SourceName = State->GetStateName(); Binding.ParentMachines.Reset(); Binding.ParentStates.Reset();
    const UEdGraph* CurrentGraph = Graph;
    while (const auto* MachineNode = Cast<UAnimGraphNode_StateMachine>(CurrentGraph->GetOuter()))
    {
     const auto* PoseGraph = MachineNode->GetGraph(); const auto* Parent = PoseGraph ? Cast<UAnimStateNode>(PoseGraph->GetOuter()) : nullptr; if (!Parent) { break; }
     CurrentGraph = Parent->GetGraph(); Binding.ParentMachines.Add(CurrentGraph->GetFName()); Binding.ParentStates.Add(FName(*Parent->GetStateName()));
    }
   }
   else if (Binding.bSelector)
   {
    const auto* Pin = Node->FindPin(TEXT("bActiveValue")); if (!Pin) { Pin = Node->FindPin(TEXT("ActiveChildIndex")); }
    if (!Pin || Pin->LinkedTo.Num() != 1) { continue; }
    TSet<const UEdGraphNode*> Seen; TSet<FName> Parameters;
    TFunction<void(const UEdGraphNode*)> Visit = [&](const UEdGraphNode* N)
    {
     if (Seen.Contains(N)) { return; } Seen.Add(N);
     if (const auto* Variable = Cast<UK2Node_VariableGet>(N)) { Parameters.Add(Variable->GetVarName()); return; }
     for (const auto* Input : N->Pins) if (Input->Direction == EGPD_Input) for (const auto* SourcePin : Input->LinkedTo) { Visit(SourcePin->GetOwningNode()); }
    };
    Visit(Pin->LinkedTo[0]->GetOwningNode()); if (Parameters.Num() != 1) { continue; }
    Binding.SelectorParameter = *Parameters.CreateConstIterator();
   }
   Instance->CompiledStateBindings.Add(Binding);
  }
  if (const auto* Transition = Cast<UAnimStateTransitionNode>(Node); Transition && !Transition->TransitionStart.NotifyName.IsNone() && Transition->BoundGraph)
  {
   auto& Binding = Instance->CompiledTriggerBindings.AddDefaulted_GetRef(); Binding.Notification = Transition->TransitionStart.NotifyName;
   for (const UEdGraphNode* RuleNode : Transition->BoundGraph->Nodes) if (const auto* Rule = Cast<UK2Node_lilToonUnityConditions>(RuleNode))
   { for (const auto& Row : Rule->Conditions) if (Row.Type == ElilToonAnimatorParameterType::Trigger) { Binding.Parameters.AddUnique(Row.Parameter); } }
   if (Binding.Parameters.IsEmpty()) { Instance->CompiledTriggerBindings.Pop(); }
  }
 }
 Instance->CompiledStateBindings.StableSort([](const auto& A, const auto& B) { return A.ParentMachines.Num() > B.ParentMachines.Num(); });
}
