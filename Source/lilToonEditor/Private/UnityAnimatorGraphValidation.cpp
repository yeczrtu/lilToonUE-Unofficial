#include "UnityAnimatorGraphBuilder.h"

bool ValidateUnityNativeAnimatorSource(const FlilToonAnimatorDefinition& D, TArray<FString>& Diagnostics)
{
	bool bValid = true;
	auto Fail = [&](const FString& Reason) { Diagnostics.AddUnique(Reason); bValid = false; };
	auto Parameter = [&](const FString& Name, ElilToonAnimatorParameterType Type)
	{
		const auto* P = D.Parameters.FindByPredicate([&](const auto& Candidate) { return Candidate.Name.Equals(Name, ESearchCase::CaseSensitive); });
		if (!P || P->Type != Type) { Fail(TEXT("Missing or incompatible parameter: ") + Name); }
	};
	auto Transitions = [&](const TArray<FlilToonAnimatorObjectRef>& Refs)
	{
		for (const auto& Ref : Refs) { if (!D.Transitions.ContainsByPredicate([&](const auto& T) { return T.Source == Ref; })) { Fail(TEXT("Missing exact transition: ") + Ref.Key()); } }
	};
	for (const auto& State : D.States) { Transitions(State.Transitions); }
	for (const auto& Machine : D.Machines) { Transitions(Machine.AnyTransitions); Transitions(Machine.EntryTransitions); for (const auto& Exit : Machine.MachineTransitions) { Transitions(Exit.Transitions); } }

	for (int32 I = 0; I < D.Parameters.Num(); ++I)
	{
		const auto& P = D.Parameters[I];
		if (P.Type != ElilToonAnimatorParameterType::Float && P.Type != ElilToonAnimatorParameterType::Integer && P.Type != ElilToonAnimatorParameterType::Bool && P.Type != ElilToonAnimatorParameterType::Trigger) { Fail(TEXT("Unsupported parameter type: ") + P.Name); }
		for (int32 J = 0; J < I; ++J) { if (P.Name.Equals(D.Parameters[J].Name, ESearchCase::CaseSensitive)) { Fail(TEXT("Duplicate parameter: ") + P.Name); } }
	}
	for (const auto& S : D.States)
	{
		if (!FMath::IsFinite(S.Speed) || !FMath::IsFinite(S.CycleOffset)) { Fail(TEXT("Non-finite state playback setting: ") + S.Source.Key()); }
		if (S.bSpeedParameter) { Parameter(S.SpeedParameter, ElilToonAnimatorParameterType::Float); }
		if (S.bTimeParameter) { Parameter(S.TimeParameter, ElilToonAnimatorParameterType::Float); }
		if (S.bCycleOffsetParameter) { Parameter(S.CycleOffsetParameter, ElilToonAnimatorParameterType::Float); }
		if (S.bMirrorParameter) { Parameter(S.MirrorParameter, ElilToonAnimatorParameterType::Bool); }
	}
	for (const auto& T : D.Trees)
	{
		if (T.Children.IsEmpty()) { Fail(TEXT("BlendTree has no samples: ") + T.Source.Key()); }
		if (T.Type != ElilToonUnityBlendType::Direct)
		{
			Parameter(T.ParameterX, ElilToonAnimatorParameterType::Float);
			if (T.Type != ElilToonUnityBlendType::Simple1D) { Parameter(T.ParameterY, ElilToonAnimatorParameterType::Float); }
		}
		for (int32 I = 0; I < T.Children.Num(); ++I)
		{
			const auto& C = T.Children[I];
			if (!C.Motion.IsValid() || !FMath::IsFinite(C.Threshold) || C.Position.ContainsNaN() || !FMath::IsFinite(C.TimeScale) || !FMath::IsFinite(C.CycleOffset)) { Fail(TEXT("Invalid BlendTree sample: ") + T.Source.Key()); }
			if (T.Type == ElilToonUnityBlendType::Direct) { Parameter(C.DirectParameter, ElilToonAnimatorParameterType::Float); }
			else for (int32 J = 0; J < I; ++J)
			{
				if (T.Type == ElilToonUnityBlendType::Simple1D ? C.Threshold == T.Children[J].Threshold : C.Position == T.Children[J].Position) { Fail(TEXT("Coincident samples cannot be represented by a standard BlendSpace: ") + T.Source.Key()); }
			}
		}
	}
	for (const auto& T : D.Transitions)
	{
		if (T.bMute) { continue; }
		if (!FMath::IsFinite(T.Duration) || !FMath::IsFinite(T.Offset) || !FMath::IsFinite(T.ExitTime)) { Fail(TEXT("Non-finite transition setting: ") + T.Source.Key()); }
		if (!T.bExit && !D.States.ContainsByPredicate([&](const auto& S) { return S.Source == T.DestinationState; }) && !D.Machines.ContainsByPredicate([&](const auto& M) { return M.Source == T.DestinationMachine; })) { Fail(TEXT("Missing transition destination: ") + T.Source.Key()); }
		for (const auto& C : T.Conditions)
		{
			const auto* P = D.Parameters.FindByPredicate([&](const auto& Candidate) { return Candidate.Name.Equals(C.Parameter, ESearchCase::CaseSensitive); });
			if (!P) { Fail(TEXT("Missing transition parameter: ") + C.Parameter); continue; }
			const bool bBoolean = P->Type == ElilToonAnimatorParameterType::Bool || P->Type == ElilToonAnimatorParameterType::Trigger;
			if (bBoolean != (C.Mode == ElilToonAnimatorConditionMode::If || C.Mode == ElilToonAnimatorConditionMode::IfNot) || C.Mode == ElilToonAnimatorConditionMode::Invalid) { Fail(TEXT("Incompatible transition condition: ") + C.Parameter); }
		}
	}
	if (D.Layers.IsEmpty()) { Fail(TEXT("Controller has no resolved layers (possibly an invalid Override reference).")); }
	for (int32 I = 0; I < D.Layers.Num(); ++I)
	{
		const auto& L = D.Layers[I]; TSet<int32> Seen; int32 Source = I;
		while (D.Layers.IsValidIndex(Source) && D.Layers[Source].SyncedLayerIndex != INDEX_NONE && !Seen.Contains(Source)) { Seen.Add(Source); Source = D.Layers[Source].SyncedLayerIndex; }
		if (!D.Layers.IsValidIndex(Source) || Seen.Contains(Source)) { Fail(TEXT("Invalid synchronized layer hierarchy: ") + L.Name); continue; }
		if (!D.Machines.ContainsByPredicate([&](const auto& M) { return M.Source == D.Layers[Source].Machine; })) { Fail(TEXT("Missing layer state machine: ") + L.Name); }
		if (L.Mask.IsValid() && !D.Masks.ContainsByPredicate([&](const auto& M) { return M.Source == L.Mask; })) { Fail(TEXT("Missing exact AvatarMask: ") + L.Mask.Key()); }
	}
	TSet<FString> Active, Seen;
	TFunction<void(const FlilToonAnimatorObjectRef&)> Machine;
	Machine = [&](const FlilToonAnimatorObjectRef& Ref)
	{
		if (Active.Contains(Ref.Key())) { Fail(TEXT("Invalid state-machine containment cycle: ") + Ref.Key()); return; }
		if (Seen.Contains(Ref.Key())) { return; } Seen.Add(Ref.Key()); Active.Add(Ref.Key());
		if (const auto* M = D.Machines.FindByPredicate([&](const auto& Candidate) { return Candidate.Source == Ref; }))
		{
			if ((!M->States.IsEmpty() || !M->Machines.IsEmpty()) && !M->States.ContainsByPredicate([&](const auto& C) { return C.Object == M->DefaultState; }) && !M->Machines.ContainsByPredicate([&](const auto& C) { return C.Object == M->DefaultState; })) { Fail(TEXT("Missing exact default state: ") + Ref.Key()); }
			for (const auto& C : M->States) { if (!D.States.ContainsByPredicate([&](const auto& S) { return S.Source == C.Object; })) { Fail(TEXT("Missing state: ") + C.Object.Key()); } }
			for (const auto& C : M->Machines) { Machine(C.Object); }
		}
		else { Fail(TEXT("Missing nested state machine: ") + Ref.Key()); }
		Active.Remove(Ref.Key());
	};
	for (const auto& L : D.Layers) { if (L.SyncedLayerIndex == INDEX_NONE) { Machine(L.Machine); } }
	return bValid;
}
