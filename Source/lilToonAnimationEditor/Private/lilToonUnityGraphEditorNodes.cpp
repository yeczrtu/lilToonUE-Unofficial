#include "lilToonUnityGraphEditorNodes.h"
#include "lilToonUnityAnimInstance.h"
#include "BlueprintActionDatabaseRegistrar.h"
#include "BlueprintNodeSpawner.h"
#include "K2Node_CallFunction.h"
#include "KismetCompiler.h"
#include "EdGraphSchema_K2.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "UObject/UnrealType.h"
#include "AnimBlueprintExtension_lilToonUnityParameters.h"
#include "Animation/AnimBlueprint.h"
namespace
{
void RegisterCompactUnityNode(const UK2Node* Node, FBlueprintActionDatabaseRegistrar& Registrar)
{
 if (Registrar.IsOpenForRegistration(Node->GetClass())) { Registrar.AddBlueprintAction(Node->GetClass(), UBlueprintNodeSpawner::Create(Node->GetClass())); }
}
}
FText UAnimGraphNode_lilToonUnityLayerCompose::GetNodeTitle(ENodeTitleType::Type Type) const { return NSLOCTEXT("lilToonUE", "LayerComposeTitle", "Unity Layer Compose"); }
FText UAnimGraphNode_lilToonUnityLayerCompose::GetMenuCategory() const { return NSLOCTEXT("lilToonUE", "UnityNodesCategory", "lilToon | Animation"); }
void UAnimGraphNode_lilToonUnityLayerCompose::GetMenuActions(FBlueprintActionDatabaseRegistrar& Registrar) const { RegisterCompactUnityNode(this, Registrar); }
TArray<FString> UK2Node_lilToonUnityConditions::GetParameterOptions() const
{
 TArray<FString> Names; const auto* BP = GetBlueprint(); if (!BP) { return Names; }
 for (const auto& V : BP->NewVariables) if (V.VarType.PinCategory == UEdGraphSchema_K2::PC_Boolean || V.VarType.PinCategory == UEdGraphSchema_K2::PC_Int || V.VarType.PinCategory == UEdGraphSchema_K2::PC_Real) { Names.Add(V.VarName.ToString()); }
 for (TFieldIterator<FProperty> It(BP->ParentClass); It; ++It) if (It->HasAnyPropertyFlags(CPF_BlueprintVisible) && (CastField<FBoolProperty>(*It) || CastField<FNumericProperty>(*It))) { Names.AddUnique(It->GetName()); }
 Names.Sort(); return Names;
}
void UK2Node_lilToonUnityConditions::AllocateDefaultPins()
{
 CreatePin(EGPD_Input, UEdGraphSchema_K2::PC_Real, UEdGraphSchema_K2::PC_Float, TEXT("StateElapsedTime"));
 CreatePin(EGPD_Output, UEdGraphSchema_K2::PC_Boolean, TEXT("Result"));
}
FText UK2Node_lilToonUnityConditions::GetNodeTitle(ENodeTitleType::Type Type) const { return NSLOCTEXT("lilToonUE", "TransitionConditionsTitle", "Unity Transition Conditions"); }
FText UK2Node_lilToonUnityConditions::GetMenuCategory() const { return NSLOCTEXT("lilToonUE", "UnityNodesCategory", "lilToon | Animation"); }
void UK2Node_lilToonUnityConditions::GetMenuActions(FBlueprintActionDatabaseRegistrar& Registrar) const { RegisterCompactUnityNode(this, Registrar); }
void UK2Node_lilToonUnityConditions::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
 Super::PostEditChangeProperty(Event);
 if (GetGraph()) { ReconstructNode(); FBlueprintEditorUtils::MarkBlueprintAsModified(GetBlueprint()); }
}
void UK2Node_lilToonUnityConditions::ExpandNode(FKismetCompilerContext& Compiler, UEdGraph* Graph)
{
 Super::ExpandNode(Compiler, Graph);
 const auto* Blueprint = GetBlueprint();
 if (!Blueprint || !Blueprint->ParentClass->IsChildOf(UlilToonUnityAnimInstance::StaticClass())) { Compiler.MessageLog.Error(TEXT("@@ requires a Unity animation instance parent."), this); return; }
 auto* Extension = UAnimBlueprintExtension::FindExtension<UAnimBlueprintExtension_lilToonUnityParameters>(CastChecked<UAnimBlueprint>(const_cast<UBlueprint*>(Blueprint)));
 if (!Extension) { Compiler.MessageLog.Error(TEXT("@@ requires Unity Layer Compose in this animation blueprint to provide the game-thread parameter snapshot."), this); return; }
 for (const auto& Row : Conditions)
 {
  const auto* Variable = Blueprint->NewVariables.FindByPredicate([&](const FBPVariableDescription& V) { return V.VarName == Row.Parameter; });
  const FName Expected = Row.Type == ElilToonAnimatorParameterType::Float ? UEdGraphSchema_K2::PC_Real : Row.Type == ElilToonAnimatorParameterType::Integer ? UEdGraphSchema_K2::PC_Int : UEdGraphSchema_K2::PC_Boolean;
  FEdGraphPinType ActualType;
  if (Variable) { ActualType = Variable->VarType; }
  else if (const auto* Property = FindFProperty<FProperty>(Blueprint->ParentClass, Row.Parameter)) { GetDefault<UEdGraphSchema_K2>()->ConvertPropertyToPinType(Property, ActualType); }
  if (ActualType.PinCategory != Expected) { Compiler.MessageLog.Error(*FString::Printf(TEXT("@@: unresolved parameter or type mismatch: %s"), *Row.Parameter.ToString()), this); }
  const bool BoolComparison = Row.Comparison == ElilToonAnimatorConditionMode::If || Row.Comparison == ElilToonAnimatorConditionMode::IfNot;
  const bool NumericComparison = Row.Comparison == ElilToonAnimatorConditionMode::Greater || Row.Comparison == ElilToonAnimatorConditionMode::Less || Row.Comparison == ElilToonAnimatorConditionMode::Equals || Row.Comparison == ElilToonAnimatorConditionMode::NotEqual;
  if ((!BoolComparison && !NumericComparison) || !FMath::IsFinite(Row.Threshold) || BoolComparison != (Expected == UEdGraphSchema_K2::PC_Boolean)) { Compiler.MessageLog.Error(TEXT("@@: comparison does not match the parameter type."), this); }
 }
 if (!FMath::IsFinite(ExitTimeSeconds) || ExitTimeSeconds < 0) { Compiler.MessageLog.Error(TEXT("@@: exit time must be finite and nonnegative."), this); }
 const int32 RuleIndex = Extension->RegisterCompiledRule(Conditions, bHasExitTime, ExitTimeSeconds);
 auto* Call = Compiler.SpawnIntermediateNode<UK2Node_CallFunction>(this, Graph);
 Call->SetFromFunction(UlilToonUnityAnimInstance::StaticClass()->FindFunctionByName(GET_FUNCTION_NAME_CHECKED(UlilToonUnityAnimInstance, EvaluateUnityConditions))); Call->AllocateDefaultPins();
 Call->FindPinChecked(TEXT("RuleIndex"))->DefaultValue = LexToString(RuleIndex);
 Compiler.MovePinLinksToIntermediate(*FindPinChecked(TEXT("StateElapsedTime")), *Call->FindPinChecked(TEXT("StateElapsedTime")));
 Compiler.MovePinLinksToIntermediate(*FindPinChecked(TEXT("Result")), *Call->GetReturnValuePin()); BreakAllNodeLinks();
}

void UAnimGraphNode_lilToonUnityLayerCompose::GetRequiredExtensions(TArray<TSubclassOf<UAnimBlueprintExtension>>& OutExtensions) const
{
 OutExtensions.Add(UAnimBlueprintExtension_lilToonUnityParameters::StaticClass());
}
#include "AnimGraphNode_SequencePlayer.h"
#include "AnimGraphNode_SequenceEvaluator.h"
#include "AnimGraphNode_BlendSpacePlayer.h"
#include "AnimGraphNode_LinkedAnimLayer.h"
#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#include "lilToonUnityAnimationImportData.h"

void UAnimGraphNode_lilToonUnityLayerCompose::BakeDataDuringCompilation(FCompilerResultsLog& MessageLog)
{
 Super::BakeDataDuringCompilation(MessageLog);
 if (!bDiscoverConnectedProfiles) { return; }
 // A newly connected imported sequence can bring an additional write profile.
 // Existing Details edits remain authoritative; never replace a configured row.
 auto AddSequence = [&](UAnimSequence* Sequence)
 {
  const auto* Info = Sequence ? Cast<UlilToonUnityAnimationImportData>(Sequence->GetAssetUserDataOfClass(UlilToonUnityAnimationImportData::StaticClass())) : nullptr;
  if (Info && !Info->WriteProfile.Curve.IsNone() && !Node.Profiles.ContainsByPredicate([&](const auto& P) { return P.Curve == Info->WriteProfile.Curve; })) { Node.Profiles.Add(Info->WriteProfile); }
 };
 TSet<const UEdGraphNode*> Seen;
 TFunction<void(const UEdGraphNode*)> Visit;
 TFunction<void(const UEdGraph*)> VisitGraph = [&](const UEdGraph* Graph) { if (Graph) for (const UEdGraphNode* Child : Graph->Nodes) { Visit(Child); } };
 Visit = [&](const UEdGraphNode* Child)
 {
  if (!Child || Seen.Contains(Child)) { return; } Seen.Add(Child);
  if (const auto* Player = Cast<UAnimGraphNode_SequencePlayer>(Child)) { AddSequence(Cast<UAnimSequence>(Player->Node.GetSequence())); }
  if (const auto* Evaluator = Cast<UAnimGraphNode_SequenceEvaluator>(Child)) { AddSequence(Cast<UAnimSequence>(Evaluator->Node.GetSequence())); }
  if (const auto* Player = Cast<UAnimGraphNode_BlendSpacePlayer>(Child)) if (const auto* BlendSpace = Player->Node.GetBlendSpace()) for (const auto& Sample : BlendSpace->GetBlendSamples()) { AddSequence(Sample.Animation); }
  if (const auto* Layer = Cast<UAnimGraphNode_LinkedAnimLayer>(Child)) for (const auto& Graph : GetBlueprint()->FunctionGraphs) if (Graph->GetFName() == Layer->Node.Layer) { VisitGraph(Graph); }
  for (const auto* Graph : Child->GetSubGraphs()) { VisitGraph(Graph); }
  for (const auto* Pin : Child->Pins) if (Pin->Direction == EGPD_Input) for (const auto* Source : Pin->LinkedTo) { Visit(Source->GetOwningNode()); }
 };
 if (const auto* Input = FindPin(TEXT("LayerPose"))) for (const auto* Source : Input->LinkedTo) { Visit(Source->GetOwningNode()); }
}
