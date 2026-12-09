#include "UnityAnimatorParser.h"

#include "UnityPackageArchiveReader.h"
#include "UnityYamlPrimitives.h"
#include "UnityYamlRecord.h"

namespace
{
using FRecord = FUnityYamlRecord;

FlilToonAnimatorObjectRef Ref(const FString& Text, const FString& Guid)
{
	const auto R = ParseUnityObjectRef(Text);
	return {R.Guid.IsEmpty() ? Guid : R.Guid.ToLower(), R.FileId};
}
FlilToonAnimatorObjectRef Ref(const FRecord& R, const TCHAR* Key, const FString& Guid) { return Ref(R.Get(Key), Guid); }
TArray<FlilToonAnimatorObjectRef> Refs(const FRecord& R, const TCHAR* Key, const FString& Guid)
{
	TArray<FlilToonAnimatorObjectRef> Result;
	for (const auto& Item : R.Array(Key)) { Result.Add(Ref(Item.Text(Item.Begin), Guid)); }
	return Result;
}

template <typename T>
void Insert(TMap<FString, T>& Map, T Value, FUnityAnimatorSourceInventory& Inventory)
{
	const FString Key = Value.Source.Key();
	if (Map.Contains(Key)) { Inventory.Diagnostics.FindOrAdd(Key).Add(TEXT("Duplicate serialized object identity: ") + Key); return; }
	Map.Add(Key, MoveTemp(Value));
}

TArray<FlilToonAnimatorChild> Children(const FRecord& R, const TCHAR* Key, const TCHAR* ObjectKey, const FString& Guid)
{
	TArray<FlilToonAnimatorChild> Result;
	for (const auto& Item : R.Array(Key))
	{
		auto& Child = Result.AddDefaulted_GetRef(); Child.Object = Ref(Item, ObjectKey, Guid);
		const FVector P = ParseUnityVector3(Item.Get(TEXT("m_Position")), FVector::ZeroVector);
		Child.Position = FVector2D(P.X, P.Y);
	}
	return Result;
}
}

FUnityAnimatorSourceInventory ParseUnityAnimatorSources(const FlilToonUnityPackageImportContext& Context)
{
	FUnityAnimatorSourceInventory Inventory;
	for (const auto& Entry : Context.Entries)
	{
		if (Entry.Extension != TEXT("controller") && Entry.Extension != TEXT("overridecontroller") &&
			Entry.Extension != TEXT("blendtree") && Entry.Extension != TEXT("mask") && Entry.Extension != TEXT("asset")) { continue; }
		const FString Source = BytesToString(Entry.AssetBytes);
		if (Entry.Extension == TEXT("asset") && !Source.Contains(TEXT("BlendTree:")) && !Source.Contains(TEXT("AvatarMask:"))) { continue; }
		if (!Source.Contains(TEXT("--- !u!")))
		{
			Inventory.Diagnostics.FindOrAdd(Entry.UnityGuid).Add(TEXT("Animator asset is not serialized Unity YAML: ") + Entry.UnityPath);
			continue;
		}
		TArray<FString> Blocks; Source.ParseIntoArray(Blocks, TEXT("--- !u!"), true);
		for (const FString& Block : Blocks)
		{
			FRecord R; R.Lines = MakeShared<TArray<FString>>(); Block.ParseIntoArrayLines(*R.Lines); FoldUnityYamlPlainScalarLines(*R.Lines); R.End = R.Lines->Num();
			const FlilToonAnimatorObjectRef Id{Entry.UnityGuid, ParseUnityBlockFileId(Block)};
			const FString& Guid = Entry.UnityGuid;
			if (HasUnityYamlClass(Block, TEXT("AnimatorController")) || HasUnityYamlClass(Block, TEXT("AnimatorOverrideController")))
			{
				auto& C = Inventory.Controllers.AddDefaulted_GetRef(); C.Source = Id; C.Name = R.Get(TEXT("m_Name"));
				C.BaseController = Ref(R, TEXT("m_Controller"), Guid);
				for (const auto& Item : R.Array(TEXT("m_Clips"))) { C.Overrides.Add({Ref(Item, TEXT("m_OriginalClip"), Guid), Ref(Item, TEXT("m_OverrideClip"), Guid)}); }
				for (const auto& Item : R.Array(TEXT("m_AnimatorParameters")))
				{
					auto& P = C.Parameters.AddDefaulted_GetRef(); P.Name = Item.Get(TEXT("m_Name"));
					P.Type = static_cast<ElilToonAnimatorParameterType>(Item.Int(TEXT("m_Type"), 1));
					P.FloatValue = Item.Float(TEXT("m_DefaultFloat")); P.IntegerValue = Item.Int(TEXT("m_DefaultInt")); P.BoolValue = Item.Bool(TEXT("m_DefaultBool"));
				}
				for (const auto& Item : R.Array(TEXT("m_AnimatorLayers")))
				{
					auto& L = C.Layers.AddDefaulted_GetRef(); L.Name = Item.Get(TEXT("m_Name"));
					L.Machine = Ref(Item, TEXT("m_StateMachine"), Guid); L.Mask = Ref(Item, TEXT("m_Mask"), Guid);
					L.DefaultWeight = Item.Float(TEXT("m_DefaultWeight"), 1); L.bAdditive = Item.Int(TEXT("m_BlendingMode")) == 1;
					L.SyncedLayerIndex = Item.Int(TEXT("m_SyncedLayerIndex"), INDEX_NONE); L.bSyncedLayerTiming = Item.Bool(TEXT("m_SyncedLayerAffectsTiming"));
					L.bIKPass = Item.Bool(TEXT("m_IKPass"));
					for (const auto& Motion : Item.Array(TEXT("m_Motions")))
					{
						L.SyncedMotions.Add({Ref(Motion, TEXT("m_State"), Guid), Ref(Motion, TEXT("m_Motion"), Guid)});
					}
				}
			}
			else if (HasUnityYamlClass(Block, TEXT("AnimatorState")))
			{
				FlilToonAnimatorState S; S.Source = Id; S.Name = R.Get(TEXT("m_Name")); S.Tag = R.Get(TEXT("m_Tag"));
				S.Motion = Ref(R, TEXT("m_Motion"), Guid); S.Transitions = Refs(R, TEXT("m_Transitions"), Guid);
				S.Speed = R.Float(TEXT("m_Speed"), 1); S.CycleOffset = R.Float(TEXT("m_CycleOffset")); S.bMirror = R.Bool(TEXT("m_Mirror"));
				S.bWriteDefaults = R.Bool(TEXT("m_WriteDefaultValues"), true); S.bFootIK = R.Bool(TEXT("m_IKOnFeet"));
				S.bSpeedParameter = R.Bool(TEXT("m_SpeedParameterActive")); S.SpeedParameter = R.Get(TEXT("m_SpeedParameter"));
				S.bTimeParameter = R.Bool(TEXT("m_TimeParameterActive")); S.TimeParameter = R.Get(TEXT("m_TimeParameter"));
				S.bCycleOffsetParameter = R.Bool(TEXT("m_CycleOffsetParameterActive")); S.CycleOffsetParameter = R.Get(TEXT("m_CycleOffsetParameter"));
				S.bMirrorParameter = R.Bool(TEXT("m_MirrorParameterActive")); S.MirrorParameter = R.Get(TEXT("m_MirrorParameter"));
				S.Behaviours = Refs(R, TEXT("m_StateMachineBehaviours"), Guid);
				Insert(Inventory.States, MoveTemp(S), Inventory);
			}
			else if (HasUnityYamlClass(Block, TEXT("AnimatorStateTransition")) || HasUnityYamlClass(Block, TEXT("AnimatorTransition")))
			{
				FlilToonAnimatorTransition T; T.Source = Id; T.Name = R.Get(TEXT("m_Name"));
				T.DestinationState = Ref(R, TEXT("m_DstState"), Guid); T.DestinationMachine = Ref(R, TEXT("m_DstStateMachine"), Guid);
				T.bExit = R.Bool(TEXT("m_IsExit")); T.bHasExitTime = R.Bool(TEXT("m_HasExitTime")); T.ExitTime = R.Float(TEXT("m_ExitTime"));
				T.bFixedDuration = R.Bool(TEXT("m_HasFixedDuration"), true); T.Duration = R.Float(TEXT("m_TransitionDuration")); T.Offset = R.Float(TEXT("m_TransitionOffset"));
				T.bCanTransitionToSelf = R.Bool(TEXT("m_CanTransitionToSelf"), true);
				T.bSolo = R.Bool(TEXT("m_Solo")); T.bMute = R.Bool(TEXT("m_Mute"));
				for (const auto& Item : R.Array(TEXT("m_Conditions")))
				{
					auto& C = T.Conditions.AddDefaulted_GetRef(); C.Parameter = Item.Get(TEXT("m_ConditionEvent"));
					C.Mode = static_cast<ElilToonAnimatorConditionMode>(Item.Int(TEXT("m_ConditionMode"), 1)); C.Threshold = Item.Float(TEXT("m_EventTreshold"));
				}
				Insert(Inventory.Transitions, MoveTemp(T), Inventory);
			}
			else if (HasUnityYamlClass(Block, TEXT("AnimatorStateMachine")))
			{
				FlilToonAnimatorMachine M; M.Source = Id; M.Name = R.Get(TEXT("m_Name")); M.DefaultState = Ref(R, TEXT("m_DefaultState"), Guid);
				M.States = Children(R, TEXT("m_ChildStates"), TEXT("m_State"), Guid); M.Machines = Children(R, TEXT("m_ChildStateMachines"), TEXT("m_StateMachine"), Guid);
				M.AnyTransitions = Refs(R, TEXT("m_AnyStateTransitions"), Guid); M.EntryTransitions = Refs(R, TEXT("m_EntryTransitions"), Guid);
				M.Behaviours = Refs(R, TEXT("m_StateMachineBehaviours"), Guid);
				for (const auto& Item : R.Array(TEXT("m_StateMachineTransitions"))) { M.MachineTransitions.Add({Ref(Item, TEXT("first"), Guid), Refs(Item, TEXT("second"), Guid)}); }
				Insert(Inventory.Machines, MoveTemp(M), Inventory);
			}
			else if (HasUnityYamlClass(Block, TEXT("BlendTree")))
			{
				FlilToonUnityBlendTree T; T.Source = Id; T.Name = R.Get(TEXT("m_Name")); T.Type = static_cast<ElilToonUnityBlendType>(R.Int(TEXT("m_BlendType")));
				T.ParameterX = R.Get(TEXT("m_BlendParameter")); T.ParameterY = R.Get(TEXT("m_BlendParameterY")); T.bNormalizeDirect = R.Bool(TEXT("m_NormalizedBlendValues"));
				for (const auto& Item : R.Array(TEXT("m_Childs")))
				{
					auto& C = T.Children.AddDefaulted_GetRef(); C.Motion = Ref(Item, TEXT("m_Motion"), Guid); C.Threshold = Item.Float(TEXT("m_Threshold"));
					const FVector2f P = ParseUnityVector2(Item.Get(TEXT("m_Position")), FVector2f::ZeroVector); C.Position = FVector2D(P.X, P.Y);
					C.TimeScale = Item.Float(TEXT("m_TimeScale"), 1); C.CycleOffset = Item.Float(TEXT("m_CycleOffset")); C.bMirror = Item.Bool(TEXT("m_Mirror")); C.DirectParameter = Item.Get(TEXT("m_DirectBlendParameter"));
				}
				Insert(Inventory.Trees, MoveTemp(T), Inventory);
			}
			else if (HasUnityYamlClass(Block, TEXT("AvatarMask")))
			{
				FlilToonAnimatorMask M; M.Source = Id; M.Name = R.Get(TEXT("m_Name"));
				const FString Hex = R.Get(TEXT("m_Mask"));
				for (int32 I = 0; I + 7 < Hex.Len(); I += 8)
				{
					uint32 Value = 0;
					for (int32 B = 0; B < 4; ++B) { Value |= FCString::Strtoui64(*Hex.Mid(I + B * 2, 2), nullptr, 16) << (B * 8); }
					M.HumanoidParts.Add(static_cast<int32>(Value));
				}
				for (const auto& Item : R.Array(TEXT("m_Elements"))) { M.Transforms.Add({Item.Get(TEXT("m_Path")), Item.Float(TEXT("m_Weight"), 1)}); }
				Insert(Inventory.Masks, MoveTemp(M), Inventory);
			}
		}
	}
	for (const auto& Controller : Inventory.Controllers)
	{
		Inventory.ResolvedControllers.Add(Controller.Source.Key(), ResolveUnityAnimatorDefinition(Inventory, Controller));
	}
	return Inventory;
}

FlilToonAnimatorDefinition ResolveUnityAnimatorDefinition(const FUnityAnimatorSourceInventory& Inventory, const FlilToonAnimatorDefinition& Source)
{
	FlilToonAnimatorDefinition Result = Source;
	TSet<FString> Bases;
	const FlilToonAnimatorDefinition* Base = &Source;
	TMap<FString, FlilToonAnimatorObjectRef> Overrides;
	while (Base)
	{
		if (Bases.Contains(Base->Source.Key())) { Result.Unresolved.Add(TEXT("Override Controller cycle: ") + Base->Source.Key()); return Result; }
		Bases.Add(Base->Source.Key());
		for (const auto& O : Base->Overrides) { if (O.Replacement.IsValid() && !Overrides.Contains(O.Original.Key())) { Overrides.Add(O.Original.Key(), O.Replacement); } }
		if (!Base->BaseController.IsValid()) { Result.Parameters = Base->Parameters; Result.Layers = Base->Layers; break; }
		const FString Key = Base->BaseController.Key();
		Base = Inventory.Controllers.FindByPredicate([&](const auto& C) { return C.Source.Key() == Key; });
		if (!Base) { Result.Unresolved.Add(TEXT("Missing base Controller: ") + Key); return Result; }
	}
	auto Replace = [&](FlilToonAnimatorObjectRef& Motion) { if (const auto* O = Overrides.Find(Motion.Key())) { Motion = *O; } };
	TSet<FString> SeenStates, SeenMachines, SeenTransitions, SeenTrees, ActiveTrees;
	TFunction<void(const FlilToonAnimatorObjectRef&)> AddState, AddMachine, AddTransition, AddMotion;
	auto Diagnostics = [&](const FString& Key) { if (const auto* D = Inventory.Diagnostics.Find(Key)) { Result.Unresolved.Append(*D); } };
	AddMotion = [&](const FlilToonAnimatorObjectRef& Motion)
	{
		const FString Key = Motion.Key();
		if (ActiveTrees.Contains(Key)) { Result.Unresolved.AddUnique(TEXT("BlendTree reference cycle: ") + Key); return; }
		if (SeenTrees.Contains(Key)) { return; }
		if (const auto* Tree = Inventory.Trees.Find(Key))
		{
			SeenTrees.Add(Key); ActiveTrees.Add(Key); Diagnostics(Key);
			auto T = *Tree;
			for (auto& C : T.Children) { Replace(C.Motion); AddMotion(C.Motion); }
			Result.Trees.Add(MoveTemp(T)); ActiveTrees.Remove(Key);
		}
	};
	AddTransition = [&](const FlilToonAnimatorObjectRef& Id)
	{
		if (!Id.IsValid() || SeenTransitions.Contains(Id.Key())) { return; }
		SeenTransitions.Add(Id.Key()); Diagnostics(Id.Key());
		if (const auto* T = Inventory.Transitions.Find(Id.Key()))
		{
			Result.Transitions.Add(*T); AddState(T->DestinationState); AddMachine(T->DestinationMachine);
		}
		else { Result.Unresolved.AddUnique(TEXT("Missing transition: ") + Id.Key()); }
	};
	AddState = [&](const FlilToonAnimatorObjectRef& Id)
	{
		if (!Id.IsValid() || SeenStates.Contains(Id.Key())) { return; }
		SeenStates.Add(Id.Key()); Diagnostics(Id.Key());
		if (const auto* State = Inventory.States.Find(Id.Key()))
		{
			auto S = *State; Replace(S.Motion); AddMotion(S.Motion);
			for (const auto& B : S.Behaviours) { Result.Unresolved.AddUnique(TEXT("StateMachineBehaviour is not executed: ") + B.Key()); }
			if (S.bFootIK) { Result.Unresolved.AddUnique(UnityFootIKDiagnostic + Id.Key()); }
			Result.States.Add(MoveTemp(S));
			for (const auto& T : State->Transitions) { AddTransition(T); }
		}
		else { Result.Unresolved.AddUnique(TEXT("Missing state: ") + Id.Key()); }
	};
	AddMachine = [&](const FlilToonAnimatorObjectRef& Id)
	{
		if (!Id.IsValid() || SeenMachines.Contains(Id.Key())) { return; }
		SeenMachines.Add(Id.Key()); Diagnostics(Id.Key());
		if (const auto* M = Inventory.Machines.Find(Id.Key()))
		{
			Result.Machines.Add(*M);
			for (const auto& B : M->Behaviours) { Result.Unresolved.AddUnique(TEXT("StateMachineBehaviour is not executed: ") + B.Key()); }
			AddState(M->DefaultState);
			for (const auto& C : M->States) { AddState(C.Object); }
			for (const auto& C : M->Machines) { AddMachine(C.Object); }
			for (const auto& T : M->AnyTransitions) { AddTransition(T); }
			for (const auto& T : M->EntryTransitions) { AddTransition(T); }
			for (const auto& E : M->MachineTransitions) { for (const auto& T : E.Transitions) { AddTransition(T); } }
		}
		else { Result.Unresolved.AddUnique(TEXT("Missing state machine: ") + Id.Key()); }
	};
	TSet<FString> Masks;
	for (auto& L : Result.Layers)
	{
		AddMachine(L.Machine);
		for (auto& O : L.SyncedMotions) { Replace(O.Replacement); AddMotion(O.Replacement); }
		if (L.bIKPass) { Result.Unresolved.AddUnique(UnityIKPassDiagnostic + L.Name); }
		if (L.Mask.IsValid() && !Masks.Contains(L.Mask.Key()))
		{
			Masks.Add(L.Mask.Key()); Diagnostics(L.Mask.Key());
			if (const auto* M = Inventory.Masks.Find(L.Mask.Key())) { Result.Masks.Add(*M); }
			else { Result.Unresolved.AddUnique(TEXT("Missing AvatarMask: ") + L.Mask.Key()); }
		}
	}
	Diagnostics(Source.Source.Key()); Diagnostics(Source.Source.Guid);
	return Result;
}
