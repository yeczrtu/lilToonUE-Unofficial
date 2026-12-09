#include "UnityAnimatorGraphBuilder.h"
#include "AnimBlueprintExtension_lilToonUnityParameters.h"
#include "lilToonUnityAnimInstance.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#include "Animation/BlendSpace1D.h"
#include "Animation/BlendProfile.h"
#include "Animation/Skeleton.h"
#include "Animation/MirrorDataTable.h"
#include "AnimationGraphSchema.h"
#include "AnimationGraph.h"
#include "AnimGraphNode_LinkedAnimLayer.h"
#include "lilToonUnityAnimationImportData.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "AnimationStateMachineGraph.h"
#include "AnimationBlendSpaceSampleGraph.h"
#include "BlendSpaceGraph.h"
#include "AnimGraphNode_Root.h"
#include "AnimGraphNode_StateResult.h"
#include "AnimGraphNode_TransitionResult.h"
#include "AnimGraphNode_BlendSpaceSampleResult.h"
#include "AnimGraphNode_StateMachine.h"
#include "AnimGraphNode_SequencePlayer.h"
#include "AnimGraphNode_SequenceEvaluator.h"
#include "AnimGraphNode_BlendSpacePlayer.h"
#include "AnimGraphNode_BlendSpaceGraph.h"
#include "AnimGraphNode_MultiWayBlend.h"
#include "AnimGraphNode_LocalRefPose.h"
#include "AnimGraphNode_TwoWayBlend.h"
#include "AnimGraphNode_Mirror.h"
#include "AnimGraphNode_CopyPoseFromMesh.h"
#include "AnimStateNode.h"
#include "AnimStateEntryNode.h"
#include "AnimStateConduitNode.h"
#include "AnimStateTransitionNode.h"
#include "AnimStateAliasNode.h"
#include "lilToonUnityGraphEditorNodes.h"
#include "AnimGraphNode_BlendListByBool.h"
#include "AnimGraphNode_BlendListByInt.h"
#include "K2Node_VariableGet.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_TransitionRuleGetter.h"
#include "Kismet/KismetMathLibrary.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "KismetCompiler.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "UObject/UnrealType.h"
#include "AssetRegistry/AssetData.h"
#include "Components/SkeletalMeshComponent.h"

namespace
{
TArray<FString>* ConnectionDiagnostics = nullptr;
template<typename T> T* CreateNode(UEdGraph* Graph, TFunctionRef<void(T*)> Configure)
{
	FGraphNodeCreator<T> Creator(*Graph); auto* Node = Creator.CreateNode(); Configure(Node); Creator.Finalize(); return Node;
}
template<typename T> T* FindNode(UEdGraph* Graph)
{
	if (Graph) for (UEdGraphNode* N : Graph->Nodes) { if (auto* Node = Cast<T>(N)) { return Node; } } return nullptr;
}
void NameGraph(UAnimBlueprint* Blueprint, UEdGraph* Graph, const FString& Name)
{
	const FString Unique = FBlueprintEditorUtils::FindUniqueKismetName(Blueprint, ObjectTools::SanitizeObjectName(Name)).ToString();
	Graph->Rename(*Unique, Graph->GetOuter(), REN_DontCreateRedirectors | REN_NonTransactional);
}
UEdGraph* MainGraph(UAnimBlueprint* Blueprint)
{
	if (Blueprint) for (UEdGraph* G : Blueprint->FunctionGraphs) { if (G->GetFName() == TEXT("AnimGraph")) { return G; } } return nullptr;
}
bool Link(UEdGraphPin* Out, UEdGraphPin* In)
{
	const bool bConnected = Out && In && Out->GetOwningNode()->GetGraph()->GetSchema()->TryCreateConnection(Out, In);
	if (!bConnected && ConnectionDiagnostics)
	{
		ConnectionDiagnostics->AddUnique(FString::Printf(TEXT("Could not connect native graph pins: %s.%s -> %s.%s"), Out ? *Out->GetOwningNode()->GetName() : TEXT("missing"), Out ? *Out->PinName.ToString() : TEXT("?"), In ? *In->GetOwningNode()->GetName() : TEXT("missing"), In ? *In->PinName.ToString() : TEXT("?")));
	}
	return bConnected;
}
bool Pose(UEdGraphNode* Out, UEdGraphNode* In, FName Input = TEXT("Result"))
{
	return Link(Out ? Out->FindPin(TEXT("Pose"), EGPD_Output) : nullptr, In ? In->FindPin(Input, EGPD_Input) : nullptr);
}
void Expose(UAnimGraphNode_Base* Node, FName Property)
{
	for (auto& Pin : Node->ShowPinForProperties) { if (Pin.PropertyName == Property) { Pin.bShowPin = true; } }
	Node->ReconstructNode();
}
FEdGraphPinType ParameterType(ElilToonAnimatorParameterType Type)
{
	FEdGraphPinType Result;
	Result.PinCategory = Type == ElilToonAnimatorParameterType::Float ? UEdGraphSchema_K2::PC_Real : Type == ElilToonAnimatorParameterType::Integer ? UEdGraphSchema_K2::PC_Int : UEdGraphSchema_K2::PC_Boolean;
	if (Type == ElilToonAnimatorParameterType::Float) { Result.PinSubCategory = UEdGraphSchema_K2::PC_Float; } return Result;
}
void AddVariable(UAnimBlueprint* Blueprint, FName Name, const FString& Label, const FEdGraphPinType& Type, const FString& Default)
{
	// A newly constructed Blueprint has no external users. Batch structural compilation.
	auto& V = Blueprint->NewVariables.AddDefaulted_GetRef(); V.VarName = Name; V.VarGuid = FGuid::NewGuid(); V.FriendlyName = Label;
	V.VarType = Type; V.DefaultValue = Default; V.Category = FText::FromString(TEXT("Imported Animator")); V.PropertyFlags = CPF_Edit | CPF_BlueprintVisible;
}
UEdGraphPin* Variable(UEdGraph* Graph, FName Name, const FEdGraphPinType& Type)
{
	for (UEdGraphNode* Existing : Graph->Nodes)
 { if (auto* Read = Cast<UK2Node_VariableGet>(Existing); Read && Read->GetVarName() == Name && Read->GetValuePin()) { return Read->GetValuePin(); } }
 auto* Node = CreateNode<UK2Node_VariableGet>(Graph, [&](auto* N) { N->VariableReference.SetSelfMember(Name); N->NodePosX = -800; });
	auto* Pin = Node->GetValuePin();
	// Newly declared variables are intentionally not compiled one at a time.
	// Allocate their typed native variable pin before the final batch compile;
	// reconstruction will resolve the actual Blueprint property then.
	if (!Pin) { Pin = Node->CreatePin(EGPD_Output, Type, Name); }
	Pin->PinType = Type; return Pin;
}
UK2Node_CallFunction* Call(UEdGraph* Graph, UClass* Class, FName Name)
{
	return CreateNode<UK2Node_CallFunction>(Graph, [&](auto* N) { N->SetFromFunction(Class->FindFunctionByName(Name)); N->NodePosX = -550; });
}
UEdGraphPin* Math(UEdGraph* Graph, FName Function, UEdGraphPin* A, UEdGraphPin* B = nullptr, const FString& BDefault = FString())
{
	if (!B && ((Function == TEXT("Multiply_DoubleDouble") && BDefault == TEXT("1.0")) || (Function == TEXT("Add_DoubleDouble") && FCString::Atod(*BDefault) == 0))) { return A; }
 auto* Node = Call(Graph, UKismetMathLibrary::StaticClass(), Function); Link(A, Node->FindPin(TEXT("A")));
	if (B) { Link(B, Node->FindPin(TEXT("B"))); } else if (auto* Pin = Node->FindPin(TEXT("B")); Pin && !BDefault.IsEmpty()) { Pin->DefaultValue = BDefault; }
	return Node->GetReturnValuePin();
}
bool Compile(UAnimBlueprint* Blueprint, TArray<FString>& Diagnostics)
{
	// Place dependencies near their consumers, preserving state and top-level layer layout.
	TArray<UEdGraph*> Graphs; Blueprint->GetAllGraphs(Graphs);
	for (auto* Graph : Graphs)
	{
		if (auto* MachineGraph = Cast<UAnimationStateMachineGraph>(Graph))
  {
   TArray<UAnimStateNodeBase*> Queue; TMap<UAnimStateNodeBase*, int32> Columns; TMap<int32, int32> Rows;
   if (MachineGraph->EntryNode)
   {
    MachineGraph->EntryNode->NodePosX = 0; MachineGraph->EntryNode->NodePosY = 0;
    for (const auto* Pin : MachineGraph->EntryNode->Pins) for (const auto* Link : Pin->LinkedTo) if (auto* State = Cast<UAnimStateNodeBase>(Link->GetOwningNode())) { Queue.AddUnique(State); Columns.Add(State, 1); }
   }
   int32 Head = 0;
   auto Visit = [&]()
   {
    while (Head < Queue.Num())
    {
     auto* State = Queue[Head++]; const int32 Column = Columns.FindChecked(State); State->NodePosX = Column * 320; State->NodePosY = Rows.FindOrAdd(Column)++ * 160;
     TArray<UAnimStateTransitionNode*> Transitions; State->GetTransitionList(Transitions, true);
     for (auto* Transition : Transitions) if (auto* To = Transition->GetNextState(); To && !Columns.Contains(To)) { Columns.Add(To, Column + 1); Queue.Add(To); }
    }
   };
   Visit(); int32 AliasIndex = 0;
   for (UEdGraphNode* Node : Graph->Nodes)
   {
    if (auto* Alias = Cast<UAnimStateAliasNode>(Node)) { Alias->NodePosX = AliasIndex++ * 320; Alias->NodePosY = -240; }
    else if (auto* State = Cast<UAnimStateNodeBase>(Node); State && !Columns.Contains(State)) { Columns.Add(State, 1); Queue.Add(State); Visit(); }
   }
   for (UEdGraphNode* Node : Graph->Nodes) if (auto* Transition = Cast<UAnimStateTransitionNode>(Node))
   { if (auto* From = Transition->GetPreviousState()) if (auto* To = Transition->GetNextState()) { Transition->NodePosX = (From->NodePosX + To->NodePosX) / 2; Transition->NodePosY = (From->NodePosY + To->NodePosY) / 2; } }
   continue;
  }
  if (Graph->GetFName() == TEXT("AnimGraph")) { continue; }
		TMap<UEdGraphNode*, int32> Depth; TSet<UEdGraphNode*> Visiting;
		TFunction<int32(UEdGraphNode*)> Rank = [&](UEdGraphNode* Node)
		{
			if (const int32* Existing = Depth.Find(Node)) { return *Existing; }
			if (Visiting.Contains(Node)) { return 0; } Visiting.Add(Node);
			int32 Value = 0;
			for (auto* Pin : Node->Pins) if (Pin->Direction == EGPD_Input) for (auto* Source : Pin->LinkedTo) { Value = FMath::Max(Value, Rank(Source->GetOwningNode()) + 1); }
			Visiting.Remove(Node); Depth.Add(Node, Value); return Value;
		};
		TMap<int32, int32> Rows;
		for (UEdGraphNode* Node : Graph->Nodes) { const int32 Column = Rank(Node); Node->NodePosX = Column * 360; Node->NodePosY = Rows.FindOrAdd(Column)++ * 240; }
	}
	// Full compilation regenerates the skeleton too. Avoid an additional
	// skeleton-only compile of the same newly built graph.
	FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
	Blueprint->Status = BS_Dirty;
	FCompilerResultsLog Log; FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection, &Log);
	if (Log.NumErrors || Blueprint->Status == BS_Error || !Blueprint->GeneratedClass) { Diagnostics.Add(TEXT("Standard AnimBP compilation failed; roll back new generated assets.")); return false; } return true;
}
}

bool ConfigureUnityNativeBlendSpace(UBlendSpace* Asset, const FlilToonUnityBlendTree& Tree, const TArray<FlilToonUnityControllerMotion>& Motions, bool bGraphSamples, TArray<FString>& Diagnostics, bool bAllowIncompleteAsset)
{
	if (!Asset || Tree.Children.IsEmpty() || Tree.Type == ElilToonUnityBlendType::Direct) { return false; }
	auto* Parameters = FindFProperty<FStructProperty>(UBlendSpace::StaticClass(), TEXT("BlendParameters"));
	for (int32 Axis = 0; Axis < (Tree.Type == ElilToonUnityBlendType::Simple1D ? 1 : 2); ++Axis)
	{
		auto* Parameter = Parameters->ContainerPtrToValuePtr<FBlendParameter>(Asset, Axis);
		Parameter->DisplayName = Axis == 0 ? Tree.ParameterX : Tree.ParameterY;
		Parameter->Min = MAX_flt; Parameter->Max = -MAX_flt;
		for (const auto& Child : Tree.Children) { const float Value = Tree.Type == ElilToonUnityBlendType::Simple1D ? Child.Threshold : Child.Position[Axis]; Parameter->Min = FMath::Min(Parameter->Min, Value); Parameter->Max = FMath::Max(Parameter->Max, Value); }
		if (Parameter->Min == Parameter->Max) { Parameter->Max = Parameter->Min + 1; }
		Parameter->bSnapToGrid = false;
	}
	Asset->TargetWeightInterpolationSpeedPerSec = 0;
	auto* Interpolation = FindFProperty<FStructProperty>(UBlendSpace::StaticClass(), TEXT("InterpolationParam"));
	for (int32 Axis = 0; Axis < 3; ++Axis) { Interpolation->ContainerPtrToValuePtr<FInterpolationParameter>(Asset, Axis)->InterpolationTime = 0; }
	for (const auto& Child : Tree.Children)
	{
		const FVector Point = Tree.Type == ElilToonUnityBlendType::Simple1D ? FVector(Child.Threshold, 0, 0) : FVector(Child.Position, 0);
		const auto* Motion = Motions.FindByPredicate([&](const auto& M) { return M.Source == Child.Motion; });
		auto* Sequence = Motion ? Motion->Sequence.Get() : nullptr;
		if (bAllowIncompleteAsset && !Sequence)
		{
			Diagnostics.Add(FString::Printf(TEXT("Sample %s at (%g, %g): animation unresolved; no invalid native sample was added. Original reference and position are retained in Unity Import data."), *Child.Motion.Key(), Point.X, Point.Y));
			continue;
		}
		// Playback settings must never erase a resolved animation reference.
		// Standalone assets use native timing; child graphs retain phase offsets.
		if (bAllowIncompleteAsset && Child.CycleOffset != 0)
		{
			Diagnostics.Add(FString::Printf(TEXT("Sample %s: animation retained; standalone BlendSpace uses UE timing without the source cycle offset %g. Controller child graphs retain the offset."), *Child.Motion.Key(), Child.CycleOffset));
		}
		if (bAllowIncompleteAsset && Child.bMirror && !Asset->MirrorDataTable)
		{
			Diagnostics.Add(TEXT("Animation retained but native mirror mapping is unresolved: ") + Child.Motion.Key());
		}
		if (!bGraphSamples && !Sequence) { Diagnostics.Add(TEXT("Missing animation for BlendSpace sample: ") + Child.Motion.Key()); return false; }
		const int32 Index = bGraphSamples ? Asset->AddSample(Point) : Asset->AddSample(Sequence, Point);
		if (Index == INDEX_NONE) { Diagnostics.Add(TEXT("Native BlendSpace rejected incompatible or duplicate sample: ") + Child.Motion.Key()); if (bAllowIncompleteAsset) { continue; } return false; }
		if (!bGraphSamples)
		{
			auto* Samples = FindFProperty<FArrayProperty>(UBlendSpace::StaticClass(), TEXT("SampleData"));
			auto* Values = Samples->ContainerPtrToValuePtr<TArray<FBlendSample>>(Asset); (*Values)[Index].RateScale = Child.TimeScale; (*Values)[Index].bMirror = Child.bMirror && Asset->MirrorDataTable != nullptr;
		}
	}
	Asset->ValidateSampleData(); Asset->ResampleData(); return true;
}

bool BuildUnityAnimatorFollowerGraph(UAnimBlueprint* Blueprint, TArray<FString>& Diagnostics)
{
	if (!Blueprint) { return false; }
	TGuardValue<TArray<FString>*> Guard(ConnectionDiagnostics, &Diagnostics);
	const auto PreviousStatus = Blueprint->Status;
	Blueprint->Status = BS_BeingCreated;
	ON_SCOPE_EXIT { if (Blueprint->Status == BS_BeingCreated) { Blueprint->Status = PreviousStatus; } };
	// Standard schemas still validate links, but construction does not clear
	// every existing node's cached Blueprint data after each individual link.

	auto* Graph = MainGraph(Blueprint); auto* Root = FindNode<UAnimGraphNode_Root>(Graph); if (!Root) { return false; }
	auto* Copy = CreateNode<UAnimGraphNode_CopyPoseFromMesh>(Graph, [](auto* N) { N->Node.bCopyCurves = true; N->Node.bUseAttachedParent = false; N->NodePosX = -300; });
	Expose(Copy, TEXT("SourceMeshComponent")); FEdGraphPinType Type; Type.PinCategory = UEdGraphSchema_K2::PC_Object; Type.PinSubCategoryObject = USkeletalMeshComponent::StaticClass();
	if (!Link(Variable(Graph, TEXT("PoseSource"), Type), Copy->FindPin(TEXT("SourceMeshComponent"))) || !Pose(Copy, Root)) { return false; }
	return Compile(Blueprint, Diagnostics);
}

bool BuildUnityAnimatorGraphs(UAnimBlueprint* Blueprint, UlilToonUnityController* Controller, const FUnityNativeAnimatorBuildData& Data, TArray<FString>& Diagnostics)
{
	if (!Blueprint) { return false; }
	TGuardValue<TArray<FString>*> Guard(ConnectionDiagnostics, &Diagnostics);
	const auto PreviousStatus = Blueprint->Status;
	Blueprint->Status = BS_BeingCreated;
	ON_SCOPE_EXIT { if (Blueprint->Status == BS_BeingCreated) { Blueprint->Status = PreviousStatus; } };
	// Standard schemas still validate links, but construction does not clear
	// every existing node's cached Blueprint data after each individual link.

	auto* AnimGraph = MainGraph(Blueprint); auto* Root = FindNode<UAnimGraphNode_Root>(AnimGraph); if (!Root || !Controller) { return false; }
	auto Definition = Data.Definition;
	TMap<FString, FlilToonAnimatorObjectRef> OriginalStates;
	for (const auto& State : Definition.States) { OriginalStates.Add(State.Source.Key(), State.Source); }
	for (auto& Transition : Definition.Transitions)
	{
		if (Transition.Offset != 0) { Controller->BehaviorChanges.AddUnique(TEXT("Transition destination offsets use the authored state start position; states are not duplicated.")); Transition.Offset = 0; }
	}
	for (int32 I = 0; I < Definition.Parameters.Num(); ++I)
	{
		const auto& P = Definition.Parameters[I]; auto& B = Controller->Parameters.AddDefaulted_GetRef(); B.SourceName = P.Name; B.Type = P.Type;
		B.VariableName = FBlueprintEditorUtils::FindUniqueKismetName(Blueprint, ObjectTools::SanitizeObjectName(P.Name));
  if (B.VariableName.IsNone()) { B.VariableName = FName(*FString::Printf(TEXT("Parameter_%d"), I)); }
		AddVariable(Blueprint, B.VariableName, P.Name, ParameterType(P.Type), P.Type == ElilToonAnimatorParameterType::Float ? FString::SanitizeFloat(P.FloatValue) : P.Type == ElilToonAnimatorParameterType::Integer ? LexToString(P.IntegerValue) : P.BoolValue ? TEXT("true") : TEXT("false"));
	}
	auto Parameter = [&](UEdGraph* Graph, const FString& Name) -> UEdGraphPin*
	{
		const auto* Binding = Controller->Parameters.FindByPredicate([&](const auto& P) { return P.SourceName.Equals(Name, ESearchCase::CaseSensitive); });
		if (!Binding) { Diagnostics.AddUnique(TEXT("Unresolved Animator parameter: ") + Name); return nullptr; }
		return Variable(Graph, Binding->VariableName, ParameterType(Binding->Type));
	};
	TSet<FString> ActiveTrees;
	TSet<FName> LayerProfileNames;
	auto SourceLayerOf = [&](int32 Index)
	{
		TSet<int32> Seen;
		while (Definition.Layers.IsValidIndex(Index) && Definition.Layers[Index].SyncedLayerIndex != INDEX_NONE && !Seen.Contains(Index)) { Seen.Add(Index); Index = Definition.Layers[Index].SyncedLayerIndex; }
		return Index;
	};
	auto ConfigureSync = [&](auto& Player, const FlilToonAnimatorState& State, int32 Layer)
	{
		const int32 Source = SourceLayerOf(Layer); bool bShared = Source != Layer, bWeightedTiming = false;
		for (int32 I = 0; I < Definition.Layers.Num(); ++I) { if (I != Source && SourceLayerOf(I) == Source) { bShared = true; bWeightedTiming |= Definition.Layers[I].bSyncedLayerTiming; } }
		if (!bShared) { return; }
		const auto* Original = OriginalStates.Find(State.Source.Key());
		Player.SetGroupName(FName(*FString::Printf(TEXT("UnitySync_%d_%s"), Source, *(Original ? Original->Key() : State.Source.Key()))));
		Player.SetGroupMethod(EAnimSyncMethod::SyncGroup);
		Player.SetGroupRole(bWeightedTiming ? EAnimGroupRole::CanBeLeader : Layer == Source ? EAnimGroupRole::AlwaysLeader : EAnimGroupRole::AlwaysFollower);
		Controller->BehaviorChanges.AddUnique(TEXT("Synchronized layers copy the source state machine with the same transition timing and keep phase through native Sync Groups; the copies' transitions are evaluated independently. Past the end of a state, every layer follows the group leader's looping: a looping leader restarts non-looping motions and a non-looping leader holds looping ones, where Unity loops or holds each motion by its own setting."));
		if (bWeightedTiming) { Controller->BehaviorChanges.AddUnique(TEXT("Synchronized layer Timing uses Unity's weighted state duration at the default layer weights; changing a layer weight at runtime does not change state durations or play rates.")); }
	};
	// A synchronized layer plays only its own m_Motions entries. Unity plays nothing in a state without one (no
	// entry or a null motion), not the source layer's motion; the invalid reference becomes the reference pose,
	// which writes no channel through Unity Layer Compose.
	auto LayerMotion = [&](const FlilToonAnimatorLayer& Layer, const FlilToonAnimatorState& State)
	{
		if (Layer.SyncedLayerIndex == INDEX_NONE) { return State.Motion; }
		const auto* Override = Layer.SyncedMotions.FindByPredicate([&](const auto& O) { return O.Original == State.Source; });
		return Override ? Override->Replacement : FlilToonAnimatorObjectRef();
	};
	// The fraction of a normalized time or phase, as Unity wraps it: Percent(Percent(X, 1) + 1, 1).
	auto Fraction = [&](UEdGraph* Graph, UEdGraphPin* Value)
	{
		return Math(Graph, TEXT("Percent_FloatFloat"), Math(Graph, TEXT("Add_DoubleDouble"), Math(Graph, TEXT("Percent_FloatFloat"), Value, nullptr, TEXT("1.0")), nullptr, TEXT("1.0")), nullptr, TEXT("1.0"));
	};
	// The motion a clip plays: its State Mirror and additive layer variants where they exist, else the clip's own.
	// Only Humanoid clips have State Mirror variants; Unity mirrors nothing else.
	auto PlayedMotion = [&](const FlilToonAnimatorObjectRef& Ref, bool bAdditiveLayer, bool bStateMirror) -> const FlilToonUnityControllerMotion*
	{
		auto Find = [&](const TArray<FlilToonUnityControllerMotion>& Motions) { return Motions.FindByPredicate([&](const auto& M) { return M.Source == Ref; }); };
		const FlilToonUnityControllerMotion* Motion = bStateMirror ? Find(bAdditiveLayer ? Data.AdditiveMirrorMotions : Data.MirrorMotions) : nullptr;
		if (!Motion && bAdditiveLayer) { Motion = Find(Data.AdditiveMotions); }
		return Motion ? Motion : Find(Data.Motions);
	};
	// The write profile of the sequence a motion plays; a mirrored one-hand clip writes the other hand.
	auto ProfileOf = [&](const FlilToonUnityControllerMotion* Motion) { return Motion && Motion->Sequence ? Data.MotionProfiles.Find(Motion->Sequence->GetPathName()) : nullptr; };
	// bMirror is a BlendTree child Mirror (UE bone mirroring). bStateMirror is the state's Mirror: Unity plays each clip
	// with the opposite clip Mirror, half a cycle later; clips without Loop Time keep their phase.
	TFunction<UAnimGraphNode_Base*(UEdGraph*, const FlilToonAnimatorObjectRef&, const FlilToonAnimatorState&, float, float, bool, int32, bool)> MotionGraph;
	MotionGraph = [&](UEdGraph* Graph, const FlilToonAnimatorObjectRef& Ref, const FlilToonAnimatorState& State, float Speed, float Phase, bool bMirror, int32 Layer, bool bStateMirror) -> UAnimGraphNode_Base*
	{
		UAnimGraphNode_Base* Result = nullptr;
		// Additive layers play the clips' additive variants, never the BlendSpace assets built from the clips.
		const bool bAdditiveLayer = Definition.Layers.IsValidIndex(Layer) && Definition.Layers[Layer].bAdditive;
		if (const FName* Profile = ProfileOf(PlayedMotion(Ref, bAdditiveLayer, bStateMirror))) { LayerProfileNames.Add(*Profile); }
		const auto* Tree = Definition.Trees.FindByPredicate([&](const auto& T) { return T.Source == Ref; });
		if (Tree)
  {
   TSet<FString> SeenProfiles;
   TFunction<void(const FlilToonAnimatorObjectRef&)> CollectProfiles = [&](const auto& Ref)
   {
    if (SeenProfiles.Contains(Ref.Key())) { return; } SeenProfiles.Add(Ref.Key());
    if (const FName* P = ProfileOf(PlayedMotion(Ref, bAdditiveLayer, bStateMirror))) { LayerProfileNames.Add(*P); }
    if (const auto* T = Definition.Trees.FindByPredicate([&](const auto& T) { return T.Source == Ref; })) for (const auto& C : T->Children) { CollectProfiles(C.Motion); }
   };
   CollectProfiles(Ref);
			if (ActiveTrees.Contains(Ref.Key())) { Diagnostics.Add(TEXT("Cyclic BlendTree: ") + Ref.Key()); return nullptr; } ActiveTrees.Add(Ref.Key());
			if (Tree->Type == ElilToonUnityBlendType::Direct)
			{
				auto* Blend = CreateNode<UAnimGraphNode_MultiWayBlend>(Graph, [&](auto* N) { N->Node.bNormalizeAlpha = Tree->bNormalizeDirect;  });
				Blend->Node.Poses.SetNum(Tree->Children.Num()); Blend->Node.DesiredAlphas.Init(0, Tree->Children.Num()); Blend->ReconstructNode();
				for (int32 I = 0; I < Tree->Children.Num(); ++I)
				{
					const auto& Child = Tree->Children[I]; auto* PoseNode = MotionGraph(Graph, Child.Motion, State, Speed * Child.TimeScale, Phase + Child.CycleOffset, Child.bMirror, Layer, bStateMirror);
					Pose(PoseNode, Blend, FName(*FString::Printf(TEXT("Poses_%d"), I))); Link(Parameter(Graph, Child.DirectParameter), Blend->FindPin(FName(*FString::Printf(TEXT("DesiredAlphas_%d"), I))));
				}
				Result = Blend;
			}
			else if (auto* const* Asset = Data.BlendSpaces.Find(Ref.Key()); Asset && !bAdditiveLayer && !bStateMirror && !State.bTimeParameter && !State.bSpeedParameter && !State.bCycleOffsetParameter && Phase == 0 && Speed == 1)
			{
				auto* Player = CreateNode<UAnimGraphNode_BlendSpacePlayer>(Graph, [&](auto* N) { N->Node.SetBlendSpace(*Asset); ConfigureSync(N->Node, State, Layer); });
				Link(Parameter(Graph, Tree->ParameterX), Player->FindPin(TEXT("X"))); if (Tree->Type != ElilToonUnityBlendType::Simple1D) { Link(Parameter(Graph, Tree->ParameterY), Player->FindPin(TEXT("Y"))); } Result = Player;
			}
			else
			{
				UBlendSpace* Template = Tree->Type == ElilToonUnityBlendType::Simple1D ? NewObject<UBlendSpace1D>() : NewObject<UBlendSpace>(); Template->SetSkeleton(Controller->Skeleton);
				if (!ConfigureUnityNativeBlendSpace(Template, *Tree, Data.Motions, true, Diagnostics)) { ActiveTrees.Remove(Ref.Key()); return nullptr; }
				auto* Blend = CreateNode<UAnimGraphNode_BlendSpaceGraph>(Graph, [&](auto* N) { N->SetupFromAsset(FAssetData(Template), false); });
				Link(Parameter(Graph, Tree->ParameterX), Blend->FindPin(TEXT("X"))); if (Tree->Type != ElilToonUnityBlendType::Simple1D) { Link(Parameter(Graph, Tree->ParameterY), Blend->FindPin(TEXT("Y"))); }
				const auto Graphs = Blend->GetGraphs();
				for (int32 I = 0; I < Tree->Children.Num(); ++I)
				{
					const auto& Child = Tree->Children[I]; auto* ChildGraph = Graphs[I];
					auto* ChildPose = MotionGraph(ChildGraph, Child.Motion, State, Speed * Child.TimeScale, Phase + Child.CycleOffset, Child.bMirror, Layer, bStateMirror);
					Pose(ChildPose, FindNode<UAnimGraphNode_BlendSpaceSampleResult>(ChildGraph));
				}
				Result = Blend;
			}
			ActiveTrees.Remove(Ref.Key());
		}
		else
		{
			const FlilToonUnityControllerMotion* Motion = PlayedMotion(Ref, bAdditiveLayer, bStateMirror);
			if (!Ref.IsValid()) { return CreateNode<UAnimGraphNode_LocalRefPose>(Graph, [](auto*) {}); }
			if (!Motion || !Motion->Sequence) { Diagnostics.AddUnique(TEXT("Missing exact sequence: ") + Ref.Key()); return nullptr; }
			// Unity ignores state and BlendTree cycle offsets, and the state Mirror's half cycle, without Loop Time.
			const float Length = Motion->Sequence->GetPlayLength();
			const double MirrorPhase = bStateMirror && Motion->bLoop ? 0.5 : 0.0, LeafPhase = Motion->bLoop ? Phase + MirrorPhase : 0.0;
			if (State.bTimeParameter)
			{
				auto* Player = CreateNode<UAnimGraphNode_SequenceEvaluator>(Graph, [&](auto* N) { N->Node.SetSequence(Motion->Sequence); N->Node.SetTeleportToExplicitTime(true); });
				UEdGraphPin* Time = Parameter(Graph, State.TimeParameter);
				if (MirrorPhase > 0) { Time = Fraction(Graph, Math(Graph, TEXT("Add_DoubleDouble"), Time, nullptr, FString::SanitizeFloat(MirrorPhase))); }
				Link(Math(Graph, TEXT("Multiply_DoubleDouble"), Time, nullptr, FString::SanitizeFloat(Length)), Player->FindPin(TEXT("ExplicitTime"))); Result = Player;
			}
			else
			{
				auto* Player = CreateNode<UAnimGraphNode_SequencePlayer>(Graph, [&](auto* N) { N->Node.SetSequence(Motion->Sequence); N->Node.SetLoopAnimation(Motion->bLoop); N->Node.SetPlayRate(Speed); N->Node.SetStartPosition((LeafPhase - FMath::FloorToDouble(LeafPhase)) * Length); ConfigureSync(N->Node, State, Layer); });
				if (State.bSpeedParameter) { Expose(Player, TEXT("PlayRate")); Link(Math(Graph, TEXT("Multiply_DoubleDouble"), Parameter(Graph, State.SpeedParameter), nullptr, FString::SanitizeFloat(Speed)), Player->FindPin(TEXT("PlayRate"))); }
				if (State.bCycleOffsetParameter && Motion->bLoop)
				{
					Expose(Player, TEXT("StartPosition"));
					auto* Offset = Fraction(Graph, Math(Graph, TEXT("Add_DoubleDouble"), Parameter(Graph, State.CycleOffsetParameter), nullptr, FString::SanitizeFloat(LeafPhase)));
					Link(Math(Graph, TEXT("Multiply_DoubleDouble"), Offset, nullptr, FString::SanitizeFloat(Length)), Player->FindPin(TEXT("StartPosition")));
				}
				Result = Player;
			}
		}
		if (Result && bMirror)
		{
			if (!Data.MirrorTable) { Diagnostics.AddUnique(TEXT("No exact mirror mapping is available.")); return nullptr; }
			auto* Mirror = CreateNode<UAnimGraphNode_Mirror>(Graph, [&](auto* N) { N->Node.SetMirrorDataTable(Data.MirrorTable); N->Node.SetMirror(true); N->Node.SetBlendTimeOnMirrorStateChange(0); });
			Pose(Result, Mirror, TEXT("Source")); Result = Mirror;
		}
		return Result;
	};
	// A state's motion. The Mirror parameter switches Unity's mirror and half cycle every frame: both players keep
	// running in a Two Way Blend and the parameter selects one, without blending.
	auto StateMotion = [&](UEdGraph* Graph, const FlilToonAnimatorObjectRef& Ref, const FlilToonAnimatorState& State, float Speed, int32 Layer) -> UAnimGraphNode_Base*
	{
		if (!State.bMirrorParameter) { return MotionGraph(Graph, Ref, State, Speed, State.CycleOffset, false, Layer, State.bMirror); }
		auto* Plain = MotionGraph(Graph, Ref, State, Speed, State.CycleOffset, false, Layer, false);
		auto* Mirrored = MotionGraph(Graph, Ref, State, Speed, State.CycleOffset, false, Layer, true);
		if (!Plain || !Mirrored) { return nullptr; }
		auto* Blend = CreateNode<UAnimGraphNode_TwoWayBlend>(Graph, [](auto* N)
		{
			FindFProperty<FBoolProperty>(FAnimNode_TwoWayBlend::StaticStruct(), TEXT("bAlwaysUpdateChildren"))->SetPropertyValue_InContainer(&N->BlendNode, true);
		});
		auto* Select = Call(Graph, UKismetMathLibrary::StaticClass(), TEXT("SelectFloat"));
		Select->FindPinChecked(TEXT("A"))->DefaultValue = TEXT("1.0"); Select->FindPinChecked(TEXT("B"))->DefaultValue = TEXT("0.0");
		Link(Parameter(Graph, State.MirrorParameter), Select->FindPin(TEXT("bPickA"))); Link(Select->GetReturnValuePin(), Blend->FindPin(TEXT("Alpha")));
		Pose(Plain, Blend, TEXT("A")); Pose(Mirrored, Blend, TEXT("B"));
		if (Definition.Layers.IsValidIndex(Layer) && (Definition.Layers[Layer].SyncedLayerIndex != INDEX_NONE || Definition.Layers.ContainsByPredicate([&](const auto& L) { return L.SyncedLayerIndex == Layer; })))
		{
			Controller->BehaviorChanges.AddUnique(TEXT("In synchronized layers, the players of a Mirror parameter state share one Sync Group phase; Unity's half-cycle offset of the mirrored player is not kept."));
		}
		return Blend;
	};

	TFunction<float(const FlilToonAnimatorObjectRef&, TSet<FString>&)> Duration;
	Duration = [&](const FlilToonAnimatorObjectRef& Ref, TSet<FString>& Visited) -> float
	{
		if (Visited.Contains(Ref.Key())) { return 0; } Visited.Add(Ref.Key());
		float Maximum = 0;
		if (const auto* M = Data.Motions.FindByPredicate([&](const auto& Candidate) { return Candidate.Source == Ref; })) { Maximum = M->Duration; }
		if (const auto* Tree = Definition.Trees.FindByPredicate([&](const auto& T) { return T.Source == Ref; })) { for (const auto& C : Tree->Children) { Maximum = FMath::Max(Maximum, Duration(C.Motion, Visited) / FMath::Max(FMath::Abs(C.TimeScale), SMALL_NUMBER)); } }
		// Guard the active recursion path, not shared children: the same clip can
		// contribute a longer duration when used again with a different speed.
		Visited.Remove(Ref.Key());
		return Maximum;
	};
	// A source state and its synchronized layers are one Unity state with one duration (before state speed).
	// Each Timing layer in layer order moves it toward its own motion's duration by its weight; Additive layers
	// and states without a motion in that layer do not take part. A source state without a motion starts from 0
	// and, if no Timing layer gives it a duration, lasts one second, as an empty Unity state does.
	auto StateDuration = [&](const FlilToonAnimatorState& State, int32 Layer)
	{
		TSet<FString> Seen; float Length = Duration(State.Motion, Seen);
		const int32 Source = SourceLayerOf(Layer);
		for (int32 I = 0; I < Definition.Layers.Num(); ++I)
		{
			const auto& Synced = Definition.Layers[I];
			if (I == Source || SourceLayerOf(I) != Source || !Synced.bSyncedLayerTiming || Synced.bAdditive) { continue; }
			const auto Motion = LayerMotion(Synced, State); if (!Motion.IsValid()) { continue; }
			TSet<FString> Visited; Length = FMath::Lerp(Length, Duration(Motion, Visited), FMath::Clamp(Synced.DefaultWeight, 0.f, 1.f));
		}
		return !State.Motion.IsValid() && Length <= 0 ? 1.f : Length;
	};
	// Play rate scale that advances a layer's motion through the shared duration; 1 unless Timing changes it.
	auto TimingScale = [&](const FlilToonAnimatorState& State, int32 Layer, const FlilToonAnimatorObjectRef& Motion)
	{
		TSet<FString> Seen, Visited; const float Own = Duration(State.Motion, Seen), Shared = StateDuration(State, Layer);
		return Shared > 0 && Shared != Own ? Duration(Motion, Visited) / Shared : 1.f;
	};
	auto Rule = [&](UEdGraph* Graph, const FlilToonAnimatorTransition& T, UAnimStateNode* StateNode, float SourceDuration)
	{
		auto* Sink = FindNode<UAnimGraphNode_TransitionResult>(Graph); if (!Sink) { return; }
		if (T.Conditions.IsEmpty() && !T.bHasExitTime) { Sink->FindPinChecked(TEXT("bCanEnterTransition"))->DefaultValue = TEXT("true"); return; }
		auto* Conditions = CreateNode<UK2Node_lilToonUnityConditions>(Graph, [&](auto* N)
		{
			N->NodePosX = -320; N->bHasExitTime = T.bHasExitTime; N->ExitTimeSeconds = T.ExitTime * SourceDuration;
			for (const auto& C : T.Conditions)
			{
				const auto* P = Controller->Parameters.FindByPredicate([&](const auto& B) { return B.SourceName.Equals(C.Parameter, ESearchCase::CaseSensitive); });
				if (!P) { Diagnostics.Add(TEXT("Unresolved transition parameter: ") + C.Parameter); continue; }
				auto& Row = N->Conditions.AddDefaulted_GetRef(); Row.Parameter = P->VariableName; Row.Type = P->Type; Row.Comparison = C.Mode; Row.Threshold = C.Threshold;
			}
		});
		if (T.Source.IsValid()) { Data.SourceNodeMappings.AddUnique(T.Source.Key() + TEXT(" -> Unity Transition Conditions ") + Conditions->NodeGuid.ToString()); }
		if (T.bHasExitTime && StateNode)
		{
			auto* Time = CreateNode<UK2Node_TransitionRuleGetter>(Graph, [&](auto* N) { N->GetterType = ETransitionGetter::CurrentState_ElapsedTime; N->AssociatedStateNode = StateNode; N->NodePosX = -620; });
			Link(Time->GetOutputPin(), Conditions->FindPin(TEXT("StateElapsedTime")));
		}
		Link(Conditions->FindPin(TEXT("Result")), Sink->FindPin(TEXT("bCanEnterTransition")));
	};
	auto TriggerNotify = [&](UAnimStateTransitionNode* Transition, const FlilToonAnimatorTransition& T)
 {
  if (T.Conditions.IsEmpty()) { return; }
  // A notification belongs to its transition. The shared C++ consumer looks up
  // the currently compiled condition rows, including edits from Bool to Trigger.
  const FName Notify(*(TEXT("UnityTransition_") + Transition->NodeGuid.ToString(EGuidFormats::Digits)));
  Transition->TransitionStart.NotifyName = Notify;
 };

	UAnimGraphNode_Base* Composed = CreateNode<UAnimGraphNode_LocalRefPose>(AnimGraph, [](auto* N) { N->NodePosX = 480; N->NodePosY = -240; });
	for (int32 LayerIndex = 0; LayerIndex < Definition.Layers.Num(); ++LayerIndex)
	{
		LayerProfileNames.Reset();
		const auto& Layer = Definition.Layers[LayerIndex]; int32 SourceLayer = LayerIndex; TSet<int32> SyncChain;
		while (Definition.Layers.IsValidIndex(SourceLayer) && Definition.Layers[SourceLayer].SyncedLayerIndex != INDEX_NONE && !SyncChain.Contains(SourceLayer)) { SyncChain.Add(SourceLayer); SourceLayer = Definition.Layers[SourceLayer].SyncedLayerIndex; }
		if (!Definition.Layers.IsValidIndex(SourceLayer) || SyncChain.Contains(SourceLayer)) { Diagnostics.Add(TEXT("Invalid synchronized layer hierarchy.")); continue; }
		const auto RootRef = Definition.Layers[SourceLayer].Machine;
		const auto* RootMachine = Definition.Machines.FindByPredicate([&](const auto& M) { return M.Source == RootRef; }); if (!RootMachine) { Diagnostics.Add(TEXT("Missing layer state machine.")); continue; }
		const FName WeightName(*FString::Printf(TEXT("UnityLayerWeight_%d"), LayerIndex)); Controller->LayerWeightVariables.Add(WeightName);
		AddVariable(Blueprint, WeightName, Layer.Name + TEXT(" Weight"), ParameterType(ElilToonAnimatorParameterType::Float), FString::SanitizeFloat(LayerIndex == 0 ? 1 : Layer.DefaultWeight));
		const FName LayerFunction = FBlueprintEditorUtils::FindUniqueKismetName(Blueprint, TEXT("Layer_") + ObjectTools::SanitizeObjectName(Layer.Name));
		auto* LayerGraph = FBlueprintEditorUtils::CreateNewGraph(Blueprint, LayerFunction, UAnimationGraph::StaticClass(), UAnimationGraphSchema::StaticClass());
		Blueprint->FunctionGraphs.Add(LayerGraph); LayerGraph->GetSchema()->CreateDefaultNodesForGraph(*LayerGraph);
		auto* LayerRoot = FindNode<UAnimGraphNode_Root>(LayerGraph); LayerRoot->Node.SetName(LayerFunction); LayerRoot->Node.SetGroup(TEXT("Imported Layers"));
		UAnimGraphNode_Base* LayerSource = nullptr;
		// Conservative history-free fixed Bool selection. All other layers keep a state machine.
		if (Layer.SyncedLayerIndex == INDEX_NONE && RootMachine->Machines.IsEmpty() && RootMachine->States.Num() == 2 && RootMachine->AnyTransitions.Num() == 2 && RootMachine->EntryTransitions.IsEmpty() && RootMachine->Behaviours.IsEmpty())
		{
			const FlilToonAnimatorState* Choices[2] = {}; const FlilToonAnimatorParameter* SelectorParameter = nullptr; FName Footprint; bool Valid = true;
			for (const auto& Ref : RootMachine->AnyTransitions)
			{
				const auto* T = Definition.Transitions.FindByPredicate([&](const auto& Item) { return Item.Source == Ref; });
				if (!T || T->bMute || T->bSolo || T->bHasExitTime || T->Duration != 0 || T->Offset != 0 || T->bExit || T->Conditions.Num() != 1) { Valid = false; break; }
				const auto& C = T->Conditions[0]; const auto* P = Definition.Parameters.FindByPredicate([&](const auto& Item) { return Item.Name.Equals(C.Parameter, ESearchCase::CaseSensitive); });
				if (!P || P->Type != ElilToonAnimatorParameterType::Bool || (SelectorParameter && P != SelectorParameter) || (C.Mode != ElilToonAnimatorConditionMode::If && C.Mode != ElilToonAnimatorConditionMode::IfNot)) { Valid = false; break; }
				SelectorParameter = P; const int32 Choice = C.Mode == ElilToonAnimatorConditionMode::If ? 1 : 0;
				const auto* State = Definition.States.FindByPredicate([&](const auto& Item) { return Item.Source == T->DestinationState; });
				const auto* Motion = State ? PlayedMotion(State->Motion, false, State->bMirror) : nullptr;
				const auto* Info = Motion && Motion->Sequence ? Cast<UlilToonUnityAnimationImportData>(Motion->Sequence->GetAssetUserDataOfClass(UlilToonUnityAnimationImportData::StaticClass())) : nullptr;
				if (!State || !Motion || !Info || !Info->bConstantPose || !State->Transitions.IsEmpty() || !State->Behaviours.IsEmpty() || !Motion->Unresolved.IsEmpty() || State->bTimeParameter || State->bSpeedParameter || State->bCycleOffsetParameter || State->bMirrorParameter || Choices[Choice]) { Valid = false; break; }
				FName ProfileName; for (const auto& Profile : Data.WriteProfiles) { if (Motion->Sequence->GetDataModel()->FindFloatCurve(FAnimationCurveIdentifier(Profile.Curve, ERawCurveTrackTypes::RCT_Float))) { ProfileName = Profile.Curve; break; } }
				if (ProfileName.IsNone() || (!Footprint.IsNone() && Footprint != ProfileName)) { Valid = false; break; } Footprint = ProfileName; Choices[Choice] = State;
			}
			if (Valid && Choices[0] && Choices[1] && Choices[0]->bWriteDefaults == Choices[1]->bWriteDefaults && Choices[SelectorParameter->BoolValue ? 1 : 0]->Source == RootMachine->DefaultState)
			{
				auto* Selector = CreateNode<UAnimGraphNode_BlendListByBool>(LayerGraph, [](auto* N) {});
				auto* Times = FindFProperty<FArrayProperty>(FAnimNode_BlendListBase::StaticStruct(), TEXT("BlendTime")); auto* Values = Times->ContainerPtrToValuePtr<TArray<float>>(&Selector->Node); for (float& Value : *Values) { Value = 0; }
				for (auto* Pin : Selector->Pins) if (Pin->Direction == EGPD_Input && Pin->PinName.ToString().StartsWith(TEXT("BlendTime_"))) { Pin->DefaultValue = TEXT("0.0"); }
				Link(Parameter(LayerGraph, SelectorParameter->Name), Selector->FindPin(TEXT("bActiveValue")));
				for (int32 Choice = 0; Choice < 2; ++Choice)
				{
					const auto& State = *Choices[Choice]; auto* Motion = StateMotion(LayerGraph, State.Motion, State, State.Speed, LayerIndex);
					Pose(Motion, Selector, FName(*FString::Printf(TEXT("BlendPose_%d"), Choice ? 0 : 1)));
					auto& Binding = Controller->States.AddDefaulted_GetRef(); Binding.Source = State.Source; Binding.SourceName = State.Name; Binding.Layer = LayerIndex; Binding.bSelector = true; Binding.SelectorValue = Choice; Binding.GraphNodeGuid = Selector->NodeGuid; Binding.LayerGraphGuid = LayerGraph->GraphGuid;
					Binding.SelectorParameter = Controller->Parameters.FindByPredicate([&](const auto& P) { return P.SourceName == SelectorParameter->Name; })->VariableName;
				}
				LayerSource = Selector; Controller->BehaviorChanges.AddUnique(TEXT("History-free fixed Bool layer converted to a standard Blend Poses by Bool: ") + Layer.Name);
			}
		}

  // Int selectors require an explicit catch-all, not an assumed default outside
  // the listed values. This excludes controllers that retain state/history.
  if (!LayerSource && Layer.SyncedLayerIndex == INDEX_NONE && RootMachine->Machines.IsEmpty() && RootMachine->States.Num() >= 2 && RootMachine->States.Num() == RootMachine->AnyTransitions.Num() && RootMachine->EntryTransitions.IsEmpty() && RootMachine->Behaviours.IsEmpty())
  {
   TMap<int32, const FlilToonAnimatorState*> Choices; const FlilToonAnimatorState* Fallback = nullptr;
   const FlilToonAnimatorParameter* SelectParameter = nullptr; TSet<int32> Excluded; FName Footprint; bool Valid = true;
   for (const auto& Ref : RootMachine->AnyTransitions)
   {
    const auto* T = Definition.Transitions.FindByPredicate([&](const auto& T) { return T.Source == Ref; });
    if (!T || T->bMute || T->bSolo || T->bHasExitTime || T->Duration != 0 || T->Offset != 0 || T->bExit || T->Conditions.IsEmpty()) { Valid = false; break; }
    const auto* State = Definition.States.FindByPredicate([&](const auto& S) { return S.Source == T->DestinationState; });
    const auto* Motion = State ? PlayedMotion(State->Motion, false, State->bMirror) : nullptr;
    const auto* Info = Motion && Motion->Sequence ? Cast<UlilToonUnityAnimationImportData>(Motion->Sequence->GetAssetUserDataOfClass(UlilToonUnityAnimationImportData::StaticClass())) : nullptr;
    if (!State || !Info || !Info->bConstantPose || !State->Transitions.IsEmpty() || !State->Behaviours.IsEmpty() || !Motion->Unresolved.IsEmpty() || State->bTimeParameter || State->bSpeedParameter || State->bCycleOffsetParameter || State->bMirrorParameter || !RootMachine->States.ContainsByPredicate([&](const auto& C) { return C.Object == State->Source; })) { Valid = false; break; }
    const FName* Played = ProfileOf(Motion); const FName P = Played ? *Played : NAME_None;
    if (P.IsNone() || (!Footprint.IsNone() && Footprint != P)) { Valid = false; break; } Footprint = P;
    const bool Equal = T->Conditions.Num() == 1 && T->Conditions[0].Mode == ElilToonAnimatorConditionMode::Equals;
    for (const auto& C : T->Conditions)
    {
     const auto* IntParameter = Definition.Parameters.FindByPredicate([&](const auto& P) { return P.Name.Equals(C.Parameter, ESearchCase::CaseSensitive); });
     if (!IntParameter || IntParameter->Type != ElilToonAnimatorParameterType::Integer || (SelectParameter && SelectParameter != IntParameter) || !FMath::IsFinite(C.Threshold) || C.Threshold < 0 || C.Threshold >= RootMachine->States.Num() || C.Threshold != FMath::FloorToFloat(C.Threshold) || (!Equal && C.Mode != ElilToonAnimatorConditionMode::NotEqual)) { Valid = false; break; }
     SelectParameter = IntParameter;
     if (!Equal) { Excluded.Add(static_cast<int32>(C.Threshold)); }
    }
    if (!Valid) { break; }
    if (Equal) { const int32 Index = static_cast<int32>(T->Conditions[0].Threshold); if (Choices.Contains(Index)) { Valid = false; break; } Choices.Add(Index, State); }
    else { if (Fallback) { Valid = false; break; } Fallback = State; }
   }
   if (Choices.Num() != Excluded.Num() || Choices.Num() + 1 != RootMachine->States.Num() || !Fallback || !SelectParameter) { Valid = false; }
   for (int32 I = 0; I < Choices.Num(); ++I) { if (!Choices.Contains(I) || !Excluded.Contains(I) || (Fallback && Choices.FindChecked(I)->bWriteDefaults != Fallback->bWriteDefaults)) { Valid = false; } }
   const auto* DefaultChoice = SelectParameter ? Choices.FindRef(SelectParameter->IntegerValue) : nullptr; if (!DefaultChoice) { DefaultChoice = Fallback; }
   if (Valid && DefaultChoice->Source == RootMachine->DefaultState)
   {
    auto* Selector = CreateNode<UAnimGraphNode_BlendListByInt>(LayerGraph, [&](auto* N)
    {
     auto* Poses = FindFProperty<FArrayProperty>(FAnimNode_BlendListBase::StaticStruct(), TEXT("BlendPose")); Poses->ContainerPtrToValuePtr<TArray<FPoseLink>>(&N->Node)->SetNum(Choices.Num() + 1);
     auto* Times = FindFProperty<FArrayProperty>(FAnimNode_BlendListBase::StaticStruct(), TEXT("BlendTime")); Times->ContainerPtrToValuePtr<TArray<float>>(&N->Node)->Init(0, Choices.Num() + 1);
    });
    auto* Value = Parameter(LayerGraph, SelectParameter->Name);
    auto* InRange = Call(LayerGraph, UKismetMathLibrary::StaticClass(), TEXT("InRange_IntInt")); Link(Value, InRange->FindPin(TEXT("Value"))); InRange->FindPinChecked(TEXT("Min"))->DefaultValue = TEXT("0"); InRange->FindPinChecked(TEXT("Max"))->DefaultValue = LexToString(Choices.Num() - 1);
    auto* Index = Call(LayerGraph, UKismetMathLibrary::StaticClass(), TEXT("SelectInt")); Link(InRange->GetReturnValuePin(), Index->FindPin(TEXT("bPickA"))); Link(Math(LayerGraph, TEXT("Add_IntInt"), Value, nullptr, TEXT("1")), Index->FindPin(TEXT("A"))); Index->FindPinChecked(TEXT("B"))->DefaultValue = TEXT("0"); Link(Index->GetReturnValuePin(), Selector->FindPin(TEXT("ActiveChildIndex")));
    TArray<int32> ExplicitValues; Choices.GetKeys(ExplicitValues); ExplicitValues.Sort();
    for (int32 I = 0; I <= Choices.Num(); ++I)
    {
     const auto& State = *(I == 0 ? Fallback : Choices.FindChecked(I - 1)); auto* Motion = StateMotion(LayerGraph, State.Motion, State, State.Speed, LayerIndex);
     Pose(Motion, Selector, FName(*FString::Printf(TEXT("BlendPose_%d"), I)));
     auto& Binding = Controller->States.AddDefaulted_GetRef(); Binding.Source = State.Source; Binding.SourceName = State.Name; Binding.Layer = LayerIndex; Binding.bSelector = true; Binding.GraphNodeGuid = Selector->NodeGuid; Binding.LayerGraphGuid = LayerGraph->GraphGuid; Binding.SelectorValue = I - 1; Binding.bSelectorFallback = I == 0; Binding.SelectorExplicitValues = ExplicitValues;
     Binding.SelectorParameter = Controller->Parameters.FindByPredicate([&](const auto& P) { return P.SourceName == SelectParameter->Name; })->VariableName;
    }
    LayerSource = Selector; Controller->BehaviorChanges.AddUnique(TEXT("Exhaustive history-free fixed Int layer converted to a standard Blend Poses by Int: ") + Layer.Name);
   }
  }
		if (!LayerSource)
		{
		auto* Machine = CreateNode<UAnimGraphNode_StateMachine>(LayerGraph, [](auto* N) { N->Node.bAllowConduitEntryStates = true; });
		auto* Graph = Machine->EditorStateMachineGraph.Get(); NameGraph(Blueprint, Graph, Layer.Name);
		TMap<FString, UAnimStateNode*> States;
		TMap<FString, UAnimStateConduitNode*> Entries;
		TMap<FString, FString> Owners, ParentMachines;
  TMap<FString, UAnimationStateMachineGraph*> MachineGraphs;
  TMap<FString, UAnimStateNode*> NestedWrappers;
  // Keep a hierarchy when no transition crosses its boundary. Ancestor Any
  // State rules require the connected region to remain in one native machine.
  auto CanNest = [&](const FlilToonAnimatorMachine& Candidate, const FlilToonAnimatorMachine& Parent)
  {
   if (!Parent.AnyTransitions.IsEmpty()) { return false; }
   TSet<FString> MachinesIn, StatesIn, RulesIn;
   TFunction<void(const FlilToonAnimatorMachine&)> Collect = [&](const auto& M)
   {
    if (MachinesIn.Contains(M.Source.Key())) { return; } MachinesIn.Add(M.Source.Key());
    for (const auto& R : M.EntryTransitions) { RulesIn.Add(R.Key()); }
    for (const auto& R : M.AnyTransitions) { RulesIn.Add(R.Key()); }
    for (const auto& R : M.MachineTransitions) for (const auto& T : R.Transitions) { RulesIn.Add(T.Key()); }
    for (const auto& C : M.States)
    {
     StatesIn.Add(C.Object.Key());
     if (const auto* State = Definition.States.FindByPredicate([&](const auto& S) { return S.Source == C.Object; })) for (const auto& T : State->Transitions) { RulesIn.Add(T.Key()); }
    }
    for (const auto& C : M.Machines) if (const auto* Child = Definition.Machines.FindByPredicate([&](const auto& M) { return M.Source == C.Object; })) { Collect(*Child); }
   };
   Collect(Candidate);
   for (const auto& M : Definition.Machines) if (!MachinesIn.Contains(M.Source.Key()) && StatesIn.Contains(M.DefaultState.Key())) { return false; }
   for (const auto& T : Definition.Transitions)
   {
    const bool Inside = RulesIn.Contains(T.Source.Key());
    const bool DestinationInside = StatesIn.Contains(T.DestinationState.Key()) || MachinesIn.Contains(T.DestinationMachine.Key());
    if (Inside && (T.bExit || !DestinationInside)) { return false; }
    if (!Inside && DestinationInside && T.DestinationMachine != Candidate.Source) { return false; }
   }
   for (const auto& R : Parent.MachineTransitions) if (MachinesIn.Contains(R.Machine.Key()) && !R.Transitions.IsEmpty()) { return false; }
   for (FString Ancestor = ParentMachines.FindRef(Parent.Source.Key()); !Ancestor.IsEmpty(); Ancestor = ParentMachines.FindRef(Ancestor))
   { if (const auto* M = Definition.Machines.FindByPredicate([&](const auto& M) { return M.Source.Key() == Ancestor; }); M && !M->AnyTransitions.IsEmpty()) { return false; } }
   return true;
  };
		TSet<FString> VisitedMachines;
		TFunction<void(const FlilToonAnimatorMachine&, UAnimationStateMachineGraph*)> BuildHierarchy;
		BuildHierarchy = [&](const FlilToonAnimatorMachine& Source, UAnimationStateMachineGraph* Graph)
		{
			if (VisitedMachines.Contains(Source.Source.Key())) { Diagnostics.Add(TEXT("Invalid state-machine hierarchy cycle.")); return; } VisitedMachines.Add(Source.Source.Key()); MachineGraphs.Add(Source.Source.Key(), Graph);
			auto* Entry = CreateNode<UAnimStateConduitNode>(Graph, [](auto*) {}); NameGraph(Blueprint, Entry->BoundGraph, Source.Name + TEXT(" Entry")); Rule(Entry->BoundGraph, {}, nullptr, 0); Entries.Add(Source.Source.Key(), Entry);
			for (const auto& Child : Source.States)
			{
				const auto* State = Definition.States.FindByPredicate([&](const auto& S) { return S.Source == Child.Object; }); if (!State) { Diagnostics.Add(TEXT("Missing state.")); continue; }
				auto* Node = CreateNode<UAnimStateNode>(Graph, [&](auto* N) { N->NodePosX = Child.Position.X; N->NodePosY = Child.Position.Y; N->bAlwaysResetOnEntry = true; }); NameGraph(Blueprint, Node->BoundGraph, State->Name);
				States.Add(Child.Object.Key(), Node); Owners.Add(Child.Object.Key(), Source.Source.Key());
				auto& Binding = Controller->States.AddDefaulted_GetRef(); Binding.Source = OriginalStates.FindChecked(State->Source.Key()); Binding.SourceName = State->Name; Binding.MachineName = Graph->GetFName(); Binding.StateName = FName(*Node->GetStateName()); Binding.Layer = LayerIndex; Binding.GraphNodeGuid = Node->NodeGuid; Binding.LayerGraphGuid = LayerGraph->GraphGuid;
				const auto MotionRef = LayerMotion(Layer, *State);
				auto* Motion = StateMotion(Node->BoundGraph, MotionRef, *State, State->Speed * TimingScale(*State, LayerIndex, MotionRef), LayerIndex);
				Pose(Motion, FindNode<UAnimGraphNode_StateResult>(Node->BoundGraph));
			}
			for (const auto& Child : Source.Machines)
			{
				if (const auto* Nested = Definition.Machines.FindByPredicate([&](const auto& M) { return M.Source == Child.Object; })) { ParentMachines.Add(Child.Object.Key(), Source.Source.Key());
     auto* ChildGraph = Graph;
     if (CanNest(*Nested, Source))
     {
      auto* Wrapper = CreateNode<UAnimStateNode>(Graph, [&](auto* N) { N->NodePosX = Child.Position.X; N->NodePosY = Child.Position.Y; }); NameGraph(Blueprint, Wrapper->BoundGraph, Nested->Name);
      auto* NestedMachine = CreateNode<UAnimGraphNode_StateMachine>(Wrapper->BoundGraph, [](auto* N) { N->Node.bAllowConduitEntryStates = true; });
      ChildGraph = NestedMachine->EditorStateMachineGraph; NameGraph(Blueprint, ChildGraph, Nested->Name + TEXT(" States"));
      Pose(NestedMachine, FindNode<UAnimGraphNode_StateResult>(Wrapper->BoundGraph)); NestedWrappers.Add(Nested->Source.Key(), Wrapper);
     }
     BuildHierarchy(*Nested, ChildGraph); }
				else { Diagnostics.Add(TEXT("Missing nested state machine.")); }
			}
		};
		BuildHierarchy(*RootMachine, Graph);
		auto Destination = [&](const FlilToonAnimatorTransition& T, UEdGraph* FromGraph) -> UAnimStateNodeBase*
		{
			if (T.DestinationState.IsValid()) { return States.FindRef(T.DestinationState.Key()); } if (auto* Wrapper = NestedWrappers.FindRef(T.DestinationMachine.Key()); Wrapper && Wrapper->GetGraph() == FromGraph) { return Wrapper; } return Entries.FindRef(T.DestinationMachine.Key());
		};
		bool bCollectAliases = false;
		TMap<FString, UAnimStateAliasNode*> Aliases;
		TMap<FString, UAnimStateTransitionNode*> SharedRules;
		auto AddTransition = [&](UAnimStateNodeBase* From, UAnimStateNodeBase* To, const FlilToonAnimatorTransition& T, int32 Priority, float Length)
		{
			if (!From || !To) { Diagnostics.AddUnique(TEXT("Unresolved transition endpoint: ") + T.Source.Key()); return; }
			auto* TransitionGraph = From->GetGraph();
			if (To->GetGraph() != TransitionGraph) { Diagnostics.AddUnique(TEXT("Transition crosses an isolated native state-machine boundary.")); return; }
			if (bCollectAliases && From->IsA<UAnimStateNode>() && !T.bHasExitTime)
			{
				FString Key = T.Source.Key() + TEXT("|") + To->GetStateName() + TEXT("|") + LexToString(Priority) + TEXT("|") + LexToString(T.Duration) + TEXT("|") + (T.bFixedDuration ? TEXT("fixed") : LexToString(Length));
    for (const auto& C : T.Conditions) { Key += FString::Printf(TEXT("|%s:%d:%.17g"), *C.Parameter, static_cast<int32>(C.Mode), static_cast<double>(C.Threshold)); }
				if (auto* Existing = Aliases.FindRef(Key)) { Existing->GetAliasedStates().Add(From); return; }
				auto* Alias = CreateNode<UAnimStateAliasNode>(TransitionGraph, [&](auto* N) { N->StateAliasName = TEXT("Any to ") + To->GetStateName(); N->bGlobalAlias = false; N->NodePosY = -240; N->NodePosX = Aliases.Num() * 300; });
				Alias->GetAliasedStates().Add(From); Aliases.Add(Key, Alias); Data.SourceNodeMappings.AddUnique(T.Source.Key() + TEXT(" -> State Alias ") + Alias->NodeGuid.ToString()); From = Alias;
			}
			// Native shared rules remain directly editable in Persona. Time getters
			// refer to a particular source state, so only pure parameter rules share.
			FString RuleKey = TransitionGraph->GraphGuid.ToString();
			for (const auto& C : T.Conditions) { RuleKey += FString::Printf(TEXT("|%d:%s:%d:%.17g"), C.Parameter.Len(), *C.Parameter, static_cast<int32>(C.Mode), static_cast<double>(C.Threshold)); }
			auto* Shared = T.bHasExitTime ? nullptr : SharedRules.FindRef(RuleKey);
			UAnimStateTransitionNode* Node;
			if (Shared)
			{
				// PostPlacedNewNode creates an unshared graph. A shared transition
				// already has its graph: avoid creating and deleting a throwaway one
				// (RemoveGraph refreshes the entire blueprint on every such deletion).
				Node = NewObject<UAnimStateTransitionNode>(TransitionGraph, NAME_None, RF_Transactional);
				TransitionGraph->AddNode(Node, false, false); Node->CreateNewGuid(); Node->UseSharedRules(Shared); Node->AllocateDefaultPins();
			}
			else { Node = CreateNode<UAnimStateTransitionNode>(TransitionGraph, [](auto*) {}); }
			Node->PriorityOrder = Priority; Node->CrossfadeDuration = T.bFixedDuration ? T.Duration : T.Duration * Length; Node->BlendMode = EAlphaBlendOption::Linear; Node->bDisabled = T.bMute;
			Node->LogicType = ETransitionLogicType::TLT_StandardBlend; Node->bAllowInertializationForSelfTransitions = false; Node->CreateConnections(From, To);
			if (Shared)
			{
				if (const auto* Conditions = FindNode<UK2Node_lilToonUnityConditions>(Shared->BoundGraph)) { Data.SourceNodeMappings.AddUnique(T.Source.Key() + TEXT(" -> Unity Transition Conditions ") + Conditions->NodeGuid.ToString()); }
			}
			else
			{
				Rule(Node->BoundGraph, T, Cast<UAnimStateNode>(From), Length);
				if (!T.bHasExitTime) { Node->bSharedRules = true; Node->SharedRulesGuid = FGuid::NewGuid(); Node->SharedRulesName = FString::Printf(TEXT("Condition %d"), SharedRules.Num() + 1); SharedRules.Add(RuleKey, Node); }
			}
			TriggerNotify(Node, T);
			if (T.Offset != 0) { Controller->BehaviorChanges.AddUnique(TEXT("Per-transition destination offset uses the destination state's editable Sequence Player start position; competing offsets require separate states.")); }
		};
		TFunction<void(UAnimStateNodeBase*, const TArray<FlilToonAnimatorObjectRef>&, float, int32&, const FString&)> Transitions;
		Transitions = [&](UAnimStateNodeBase* From, const TArray<FlilToonAnimatorObjectRef>& Refs, float Length, int32& Priority, const FString& Owner)
		{
			const bool bSolo = Refs.ContainsByPredicate([&](const auto& Ref) { const auto* T = Definition.Transitions.FindByPredicate([&](const auto& Candidate) { return Candidate.Source == Ref; }); return T && T->bSolo && !T->bMute; });
			for (const auto& Ref : Refs)
			{
				const int32 SourcePriority = Priority++;
				const auto* T = Definition.Transitions.FindByPredicate([&](const auto& Candidate) { return Candidate.Source == Ref; }); if (!T) { Diagnostics.AddUnique(TEXT("Missing transition: ") + Ref.Key()); continue; }
				if (T->bMute || (bSolo && !T->bSolo)) { continue; }
				if (T->bExit)
				{
					// A machine transition may itself exit its parent. Expand the
					// complete exit chain before resolving a native destination.
					TSet<FString> ExitChain;
					TFunction<void(const FlilToonAnimatorTransition&, const FString&)> ExpandExit;
					ExpandExit = [&](const FlilToonAnimatorTransition& Pending, const FString& MachineKey)
					{
						if (ExitChain.Contains(MachineKey)) { Diagnostics.AddUnique(TEXT("Cyclic state-machine exit hierarchy: ") + MachineKey); return; }
						ExitChain.Add(MachineKey);
						const FString ParentKey = ParentMachines.FindRef(MachineKey);
						const auto* Parent = Definition.Machines.FindByPredicate([&](const auto& M) { return M.Source.Key() == ParentKey; });
						bool bExpanded = false;
						if (Parent) for (const auto& Exit : Parent->MachineTransitions) if (Exit.Machine.Key() == MachineKey)
						{
							const bool bExitSolo = Exit.Transitions.ContainsByPredicate([&](const auto& R) { const auto* E = Definition.Transitions.FindByPredicate([&](const auto& C) { return C.Source == R; }); return E && E->bSolo && !E->bMute; });
							for (const auto& ExitRef : Exit.Transitions)
							{
								const auto* E = Definition.Transitions.FindByPredicate([&](const auto& Candidate) { return Candidate.Source == ExitRef; });
								if (!E || E->bMute || (bExitSolo && !E->bSolo)) { continue; }
								auto Combined = *E; Combined.Conditions.Append(Pending.Conditions); Combined.bHasExitTime = Pending.bHasExitTime; Combined.ExitTime = Pending.ExitTime;
								Combined.Duration = Pending.Duration; Combined.bFixedDuration = Pending.bFixedDuration;
								if (Combined.bExit) { ExpandExit(Combined, ParentKey); }
								else { AddTransition(From, Destination(Combined, From->GetGraph()), Combined, Priority++, Length); }
								bExpanded = true;
							}
						}
						if (!bExpanded) { Controller->BehaviorChanges.AddUnique(TEXT("An exit without a parent destination remains in its last state under UE state-machine semantics.")); }
						ExitChain.Remove(MachineKey);
					};
					ExpandExit(*T, Owner);
				}
				else
				{
						auto* To = Destination(*T, From->GetGraph());
						if (!T->bCanTransitionToSelf)
						{
							const auto* FromBinding = Controller->States.FindByPredicate([&](const auto& B) { return B.Layer == LayerIndex && B.StateName.ToString() == From->GetStateName(); });
							const auto* ToBinding = To ? Controller->States.FindByPredicate([&](const auto& B) { return B.Layer == LayerIndex && B.StateName.ToString() == To->GetStateName(); }) : nullptr;
							if (To == From || (FromBinding && ToBinding && FromBinding->Source == ToBinding->Source)) { continue; }
						}
						AddTransition(From, To, *T, SourcePriority, Length);
				}
			}
		};
		for (const auto& Pair : Entries)
		{
			const auto* Source = Definition.Machines.FindByPredicate([&](const auto& M) { return M.Source.Key() == Pair.Key; }); if (!Source) { continue; }
			int32 Priority = 0; Transitions(Pair.Value, Source->EntryTransitions, 0, Priority, Pair.Key);
			UAnimStateNodeBase* Default = NestedWrappers.FindRef(Source->DefaultState.Key()); if (!Default) { Default = States.FindRef(Source->DefaultState.Key()); } if (!Default) { Default = Entries.FindRef(Source->DefaultState.Key()); }
			if (!Default && Source->States.IsEmpty() && Source->Machines.IsEmpty())
			{
				auto* Empty = CreateNode<UAnimStateNode>(Pair.Value->GetGraph(), [](auto*) {}); NameGraph(Blueprint, Empty->BoundGraph, Source->Name + TEXT(" Empty")); Pose(CreateNode<UAnimGraphNode_LocalRefPose>(Empty->BoundGraph, [](auto*) {}), FindNode<UAnimGraphNode_StateResult>(Empty->BoundGraph)); Default = Empty;
			}
			AddTransition(Pair.Value, Default, {}, Priority, 0);
		}
		if (Graph->EntryNode) { Link(Graph->EntryNode->Pins[0], Entries.FindChecked(RootRef.Key())->GetInputPin()); }
  for (const auto& Pair : NestedWrappers)
  {
   auto* NestedGraph = MachineGraphs.FindChecked(Pair.Key);
   if (NestedGraph->EntryNode) { Link(NestedGraph->EntryNode->Pins[0], Entries.FindChecked(Pair.Key)->GetInputPin()); }
  }
		for (const auto& Pair : States)
		{
			const auto* State = Definition.States.FindByPredicate([&](const auto& S) { return S.Source.Key() == Pair.Key; }); if (!State) { continue; }
			// Every layer of a synchronized state leaves it at the same time, whatever motion the layer plays.
			const float Length = StateDuration(*State, LayerIndex) / FMath::Max(FMath::Abs(State->Speed), SMALL_NUMBER);
			int32 Priority = 0; FString Owner = Owners.FindRef(Pair.Key); TSet<FString> Ancestors;
			for (FString Current = Owner; !Current.IsEmpty() && !Ancestors.Contains(Current); Current = ParentMachines.FindRef(Current))
			{
				Ancestors.Add(Current); const auto* M = Definition.Machines.FindByPredicate([&](const auto& Candidate) { return Candidate.Source.Key() == Current; }); if (M) { bCollectAliases = true; Transitions(Pair.Value, M->AnyTransitions, Length, Priority, Current); bCollectAliases = false; }
			}
			Transitions(Pair.Value, State->Transitions, Length, Priority, Owner);
		}
		LayerSource = Machine;
		}
		Pose(LayerSource, LayerRoot);
		auto* LayerCall = CreateNode<UAnimGraphNode_LinkedAnimLayer>(AnimGraph, [&](auto* N) { N->Node.Layer = LayerFunction; FindFProperty<FStructProperty>(N->GetClass(), TEXT("FunctionReference"))->ContainerPtrToValuePtr<FMemberReference>(N)->SetSelfMember(LayerFunction); N->InterfaceGuid = LayerGraph->GraphGuid; N->NodePosX = 0; N->NodePosY = LayerIndex * 360; });
		UBlendProfile* Profile = nullptr;
		const auto* Mask = Definition.Masks.FindByPredicate([&](const auto& M) { return M.Source == Layer.Mask; });
		if (Mask)
		{
			Profile = Controller->Skeleton->CreateNewBlendProfile(MakeUniqueObjectName(Controller->Skeleton, UBlendProfile::StaticClass(), FName(*FString::Printf(TEXT("%s_LayerMask_%d"), *Blueprint->GetName(), LayerIndex)))); Profile->OwningSkeleton = Controller->Skeleton; Profile->Mode = EBlendProfileMode::BlendMask; Controller->Skeleton->MarkPackageDirty();
			for (int32 Bone = 0; Bone < Controller->Skeleton->GetReferenceSkeleton().GetNum(); ++Bone)
			{
				float Weight = 1;
				if (Data.Bones.IsValidIndex(Bone))
				{
					const auto& Binding = Data.Bones[Bone]; if (Mask->HumanoidParts.IsValidIndex(Binding.HumanoidPart)) { Weight = Mask->HumanoidParts[Binding.HumanoidPart] ? 1 : 0; }
					int32 Longest = -1; for (const auto& Transform : Mask->Transforms) for (const auto& Path : Binding.AnimatorPaths)
					{
						if ((Path.Equals(Transform.Path, ESearchCase::CaseSensitive) || Path.StartsWith(Transform.Path + TEXT("/"), ESearchCase::CaseSensitive)) && Transform.Path.Len() > Longest) { Weight = Transform.Weight; Longest = Transform.Path.Len(); }
					}
				}
				Profile->SetBoneBlendScale(Bone, Weight, false, true);
			}
		}
  if (LayerIndex == 0 && Definition.Layers.Num() > 1 && !Profile && !Layer.bAdditive)
  {
   // Against reference pose, native blending already preserves missing tracks.
   auto* Blend = CreateNode<UAnimGraphNode_TwoWayBlend>(AnimGraph, [&](auto* N) { N->NodePosX = 600; N->NodePosY = 0; N->NodeComment = Layer.Name; N->bCommentBubbleVisible = true; });
   Pose(Composed, Blend, TEXT("A")); Pose(LayerCall, Blend, TEXT("B"));
   auto* WeightPin = Variable(AnimGraph, WeightName, ParameterType(ElilToonAnimatorParameterType::Float)); WeightPin->GetOwningNode()->NodePosX = 240; WeightPin->GetOwningNode()->NodePosY = 160;
   Link(WeightPin, Blend->FindPin(TEXT("Alpha"))); Composed = Blend; continue;
  }
		auto* Compose = CreateNode<UAnimGraphNode_lilToonUnityLayerCompose>(AnimGraph, [&](auto* N)
		{
			for (const auto& P : Data.WriteProfiles) { if (LayerProfileNames.Contains(P.Curve)) { N->Node.Profiles.Add(P); } } N->Node.Mask = Profile; N->Node.bAdditive = Layer.bAdditive; N->Node.bUnityAdditiveDelta = Layer.bAdditive;
			N->NodeComment = Layer.Name; N->bCommentBubbleVisible = true; N->NodePosX = 600; N->NodePosY = LayerIndex * 360;
		});
		Pose(Composed, Compose, TEXT("BasePose")); Pose(LayerCall, Compose, TEXT("LayerPose"));
		auto* WeightPin = Variable(AnimGraph, WeightName, ParameterType(ElilToonAnimatorParameterType::Float)); WeightPin->GetOwningNode()->NodePosX = 240; WeightPin->GetOwningNode()->NodePosY = LayerIndex * 360 + 160;
  Link(WeightPin, Compose->FindPin(TEXT("Weight"))); Composed = Compose;

	}
	Root->NodePosX = 1000; Root->NodePosY = FMath::Max(0, Definition.Layers.Num() - 1) * 360;
	if (!Pose(Composed, Root)) { Diagnostics.Add(TEXT("Could not connect native animation output.")); }
	UAnimBlueprintExtension::RequestExtension<UAnimBlueprintExtension_lilToonUnityParameters>(Blueprint)->ImportedStates = Controller->States;
	if (!Diagnostics.IsEmpty() || !Compile(Blueprint, Diagnostics)) { return false; }
	Controller->AnimationClass = Blueprint->GeneratedClass; return true;
}
