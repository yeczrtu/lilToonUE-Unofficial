#include "lilToonUnityAnimatorComponent.h"
#include "lilToonUnityAnimInstance.h"
#include "lilToonUnityStateComponent.h"
#include "lilToonUnityStateValue.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/AnimNode_StateMachine.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/Actor.h"
#include "UObject/UnrealType.h"

UlilToonUnityAnimatorComponent::UlilToonUnityAnimatorComponent() { PrimaryComponentTick.bCanEverTick = false; }

bool UlilToonUnityAnimatorComponent::StartController(UlilToonUnityController* Controller)
{
	check(IsInGameThread()); Diagnostics.Reset();
	if (!GetOwner() || !Controller || !Controller->Skeleton || !Controller->AnimationClass || !Controller->AnimationClass->IsChildOf(UlilToonUnityAnimInstance::StaticClass())) { return false; }
	if (!Controller->TargetPrefabGuids.IsEmpty() && !Controller->TargetPrefabGuids.Contains(SourcePrefabGuid)) { Diagnostics.Add(TEXT("Controller does not target this prefab.")); return false; }
	TArray<USkeletalMeshComponent*> Candidates, Meshes; GetOwner()->GetComponents(Candidates);
	for (FName Name : MeshComponentNames)
	{
		auto** Found = Candidates.FindByPredicate([&](auto* Mesh) { return Mesh->GetFName() == Name; });
		if (!Found || !(*Found)->GetSkeletalMeshAsset() || (*Found)->GetSkeletalMeshAsset()->GetSkeleton() != Controller->Skeleton)
		{
			Diagnostics.Add(TEXT("No proven Skeleton mapping for receiving mesh: ") + Name.ToString()); return false;
		}
		Meshes.AddUnique(*Found);
	}
	if (Meshes.IsEmpty() || (Meshes.Num() > 1 && !Controller->FollowerAnimationClass)) { Diagnostics.Add(TEXT("No native animation or Copy Pose receiver is available.")); return false; }
	// Sharing a Skeleton object alone does not prove that a smaller leader mesh
	// contains all follower bones or that their reference transforms agree.
	USkeletalMeshComponent* CompatibleLeader = nullptr;
	for (auto* Candidate : Meshes)
	{
		const auto& Source = Candidate->GetSkeletalMeshAsset()->GetRefSkeleton(); bool bCompatible = true;
		for (auto* TargetMesh : Meshes)
		{
			const auto& Target = TargetMesh->GetSkeletalMeshAsset()->GetRefSkeleton();
			for (int32 Bone = 0; Bone < Target.GetNum(); ++Bone)
			{
				const int32 SourceBone = Source.FindBoneIndex(Target.GetBoneName(Bone));
				if (SourceBone == INDEX_NONE || !Source.GetRefBonePose()[SourceBone].Equals(Target.GetRefBonePose()[Bone], 1e-5)) { bCompatible = false; break; }
				const int32 Parent = Target.GetParentIndex(Bone), SourceParent = Source.GetParentIndex(SourceBone);
				if ((Parent == INDEX_NONE) != (SourceParent == INDEX_NONE) || (Parent != INDEX_NONE && Target.GetBoneName(Parent) != Source.GetBoneName(SourceParent))) { bCompatible = false; break; }
			}
			if (!bCompatible) { break; }
		}
		if (bCompatible) { CompatibleLeader = Candidate; break; }
	}
	if (!CompatibleLeader) { Diagnostics.Add(TEXT("Copy Pose requires a leader containing every receiving bone with matching hierarchy and reference pose.")); return false; }
	TArray<UlilToonUnityAnimatorComponent*> Animators; GetOwner()->GetComponents(Animators);
	for (auto* Other : Animators)
	{
		if (Other != this && Other->ActiveController && Other->MeshComponentNames.ContainsByPredicate([&](FName N) { return MeshComponentNames.Contains(N); })) { Diagnostics.Add(TEXT("Mesh is already controlled by another Animator.")); return false; }
	}
	TArray<UlilToonUnityStateComponent*> Receivers; GetOwner()->GetComponents(Receivers);
	UlilToonUnityStateComponent* ReceiverForController = nullptr;
	for (auto* Receiver : Receivers) { if (Receiver->GetFName() == StateComponentName) { ReceiverForController = Receiver; break; } }
	if (!Controller->PropertyBindings.IsEmpty() && !ReceiverForController) { Diagnostics.Add(TEXT("No StateComponent for the controller's property bindings.")); return false; }
	StopController(); ActiveController = Controller; Leader = CompatibleLeader; StateReceiver = ReceiverForController;
	for (auto* Mesh : Meshes)
	{
		auto& Saved = Restore.AddDefaulted_GetRef(); Saved.Mesh = Mesh; Saved.AnimationClass = Mesh->GetAnimClass(); Saved.Mode = Mesh->GetAnimationMode(); Saved.SingleAnimation = Mesh->AnimationData;
		Saved.VisibilityTickOption = Mesh->VisibilityBasedAnimTickOption; Saved.bTickEnabled = Mesh->IsComponentTickEnabled(); Saved.bAnimationEnabled = Mesh->bEnableAnimation;
		// Hidden renderers must still evaluate curves that can reveal themselves.
		Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		Mesh->SetComponentTickEnabled(true); Mesh->bEnableAnimation = true;
		Saved.ManagedMorphs = Controller->ManagedMorphs;
		for (FName Name : Saved.ManagedMorphs) { if (const float* Value = Mesh->GetMorphTargetCurves().Find(Name)) { Saved.ManualMorphValues.Add(Name, *Value); } }
		if (auto* Single = Mesh->GetSingleNodeInstance())
		{
			Saved.SingleAnimation.AnimToPlay = Single->GetCurrentAsset(); Saved.SingleAnimation.SavedPosition = Single->GetCurrentTime();
			Saved.SingleAnimation.bSavedPlaying = Single->IsPlaying(); Saved.SingleAnimation.bSavedLooping = Single->IsLooping(); Saved.SingleAnimation.SavedPlayRate = Single->GetPlayRate();
		}
		for (FName Name : Saved.ManagedMorphs) { Mesh->SetMorphTarget(Name, 0, true); }
		Mesh->SetAnimInstanceClass(Mesh == Leader ? Controller->AnimationClass : Controller->FollowerAnimationClass);
		auto* Instance = Cast<UlilToonUnityAnimInstance>(Mesh->GetAnimInstance());
		if (!Instance) { Diagnostics.Add(TEXT("Could not instantiate standard AnimBP.")); StopController(); return false; }
		Instance->Animator = this;
		Instance->SetRootMotionMode(bUnityApplyRootMotion ? ERootMotionMode::RootMotionFromEverything : ERootMotionMode::NoRootMotionExtraction);
		if (Mesh != Leader) { Instance->PoseSource = Leader; Mesh->AddTickPrerequisiteComponent(Leader);
			// Copy Pose reads its source in PreUpdate, before exposed pins update.
			// Initialize with the resolved source to avoid a blank first frame.
			Instance->InitializeAnimation(false); }
	}
	return true;
}
void UlilToonUnityAnimatorComponent::StopController()
{
	check(IsInGameThread());
	for (auto& Saved : Restore)
	{
		if (!IsValid(Saved.Mesh)) { continue; }
		auto* Mesh = Saved.Mesh.Get(); if (Leader && Mesh != Leader) { Mesh->RemoveTickPrerequisiteComponent(Leader); }
		Mesh->AnimationData = Saved.SingleAnimation; Mesh->SetAnimInstanceClass(Saved.AnimationClass);
		Mesh->SetAnimationMode(Saved.Mode);
		if (Saved.Mode == EAnimationMode::AnimationSingleNode)
		{
			Mesh->SetAnimation(Saved.SingleAnimation.AnimToPlay);
			if (auto* Single = Mesh->GetSingleNodeInstance())
			{
				Single->SetLooping(Saved.SingleAnimation.bSavedLooping); Single->SetPlayRate(Saved.SingleAnimation.SavedPlayRate);
				Single->SetPosition(Saved.SingleAnimation.SavedPosition, false); Single->SetPlaying(Saved.SingleAnimation.bSavedPlaying);
			}
		}
		for (FName Name : Saved.ManagedMorphs)
		{
			if (const float* Value = Saved.ManualMorphValues.Find(Name)) { Mesh->SetMorphTarget(Name, *Value, false); }
			else { Mesh->SetMorphTarget(Name, 0, true); }
		}
		// Restoring the class/mode alone leaves the last controller pose cached.
		// Evaluate the restored setup without advancing its playback clock, so a
		// subsequent StartController captures the restored pose and Morph values.
		Mesh->TickAnimation(0, false); Mesh->RefreshBoneTransforms();
		Mesh->VisibilityBasedAnimTickOption = Saved.VisibilityTickOption; Mesh->SetComponentTickEnabled(Saved.bTickEnabled); Mesh->bEnableAnimation = Saved.bAnimationEnabled;
	}
	if (StateReceiver) { StateReceiver->ResetControllerState(this); }
	Restore.Reset(); ActiveController = nullptr; StateReceiver = nullptr; Leader = nullptr;
}

UAnimInstance* UlilToonUnityAnimatorComponent::GetLeaderInstance() const { return Leader ? Leader->GetAnimInstance() : nullptr; }

bool UlilToonUnityAnimatorComponent::SetParameter(const FString& Name, ElilToonAnimatorParameterType Type, double Value)
{
	check(IsInGameThread()); auto* Instance = GetLeaderInstance();
	if (!ActiveController || !Instance || !FMath::IsFinite(Value)) { return false; }
	const auto* Binding = ActiveController->Parameters.FindByPredicate([&](const auto& B) { return B.Type == Type && B.SourceName.Equals(Name, ESearchCase::CaseSensitive); });
	if (!Binding) { return false; }
	if (Type == ElilToonAnimatorParameterType::Bool || Type == ElilToonAnimatorParameterType::Trigger)
	{
		if (auto* P = FindFProperty<FBoolProperty>(Instance->GetClass(), Binding->VariableName)) { P->SetPropertyValue_InContainer(Instance, Value != 0); return true; }
	}
	else if (auto* P = FindFProperty<FNumericProperty>(Instance->GetClass(), Binding->VariableName))
	{
		void* Address = P->ContainerPtrToValuePtr<void>(Instance);
		if (Type == ElilToonAnimatorParameterType::Integer && P->IsInteger()) { P->SetIntPropertyValue(Address, static_cast<int64>(Value)); return true; }
		if (Type == ElilToonAnimatorParameterType::Float && P->IsFloatingPoint()) { P->SetFloatingPointPropertyValue(Address, Value); return true; }
	}
	return false;
}
bool UlilToonUnityAnimatorComponent::SetFloat(const FString& Name, float Value) { return SetParameter(Name, ElilToonAnimatorParameterType::Float, Value); }
bool UlilToonUnityAnimatorComponent::SetInteger(const FString& Name, int32 Value) { return SetParameter(Name, ElilToonAnimatorParameterType::Integer, Value); }
bool UlilToonUnityAnimatorComponent::SetBool(const FString& Name, bool Value) { return SetParameter(Name, ElilToonAnimatorParameterType::Bool, Value); }
bool UlilToonUnityAnimatorComponent::SetTrigger(const FString& Name) { return SetParameter(Name, ElilToonAnimatorParameterType::Trigger, 1); }
bool UlilToonUnityAnimatorComponent::ResetTrigger(const FString& Name) { return SetParameter(Name, ElilToonAnimatorParameterType::Trigger, 0); }
bool UlilToonUnityAnimatorComponent::SetLayerWeight(int32 Layer, float Weight)
{
	check(IsInGameThread()); auto* Instance = GetLeaderInstance();
	if (!Instance || !ActiveController || !ActiveController->LayerWeightVariables.IsValidIndex(Layer) || !FMath::IsFinite(Weight)) { return false; }
	if (auto* P = FindFProperty<FNumericProperty>(Instance->GetClass(), ActiveController->LayerWeightVariables[Layer]); P && P->IsFloatingPoint())
	{
		P->SetFloatingPointPropertyValue(P->ContainerPtrToValuePtr<void>(Instance), FMath::Clamp(Weight, 0, 1)); return true;
	}
	return false;
}
void UlilToonUnityAnimatorComponent::ApplyEvaluatedProperties(UlilToonUnityAnimInstance& Instance)
{
	check(IsInGameThread()); if (!ActiveController || !StateReceiver || &Instance != GetLeaderInstance()) { return; }
	TArray<FlilToonUnityStateWrite> Writes;
	for (const auto& Binding : ActiveController->PropertyBindings)
	{
		if (Instance.GetCurveValue(Binding.PresenceCurve) <= ZERO_ANIMWEIGHT_THRESH) { continue; }
		auto Write = Binding.Target;
		if (!Binding.CandidateCurves.IsEmpty())
		{
			int32 Best = INDEX_NONE; float BestWeight = -1;
			for (int32 I = 0; I < Binding.CandidateCurves.Num(); ++I)
			{
				const float Weight = Instance.GetCurveValue(Binding.CandidateCurves[I]);
				if (Weight > BestWeight && Binding.Candidates.IsValidIndex(I)) { BestWeight = Weight; Best = I; }
			}
			if (Best == INDEX_NONE) { continue; } Write = Binding.Candidates[Best];
		}
		else
		{
			const float Value = Instance.GetCurveValue(Binding.ValueCurve);
			if (Write.Kind == ElilToonUnityStateWriteKind::GameObjectActive || Write.Kind == ElilToonUnityStateWriteKind::RendererEnabled) { Write.bEnabled = Value >= 0.5f; }
			else if (!SetLilToonUnityStateScalar(Write, Value)) { continue; }
		}
		if (!SourceAnimatorPath.IsEmpty()) { Write.Path = Write.Path.IsEmpty() ? SourceAnimatorPath : SourceAnimatorPath + TEXT("/") + Write.Path; }
		Writes.Add(MoveTemp(Write));
	}
	Writes = CombineLilToonUnityStateWrites(Writes);
	if (!StateReceiver->ApplyControllerState(Writes, this)) { for (const auto& D : StateReceiver->GetControllerUnresolvedWrites()) { Diagnostics.AddUnique(D); } }
}
FlilToonUnityAnimatorStateInfo UlilToonUnityAnimatorComponent::GetState(int32 Layer) const
{
	FlilToonUnityAnimatorStateInfo Result; auto* Instance = Cast<UlilToonUnityAnimInstance>(GetLeaderInstance()); if (!ActiveController || !Instance) { return Result; }
	for (const auto& Binding : Instance->CompiledStateBindings)
	{
		if (Binding.Layer != Layer) { continue; }
  bool ActiveScope = true;
  for (int32 I = 0; I < Binding.ParentMachines.Num(); ++I)
  { const auto* Parent = Instance->GetStateMachineInstanceFromName(Binding.ParentMachines[I]); if (!Parent || !Binding.ParentStates.IsValidIndex(I) || Parent->GetCurrentStateName() != Binding.ParentStates[I]) { ActiveScope = false; break; } }
  if (!ActiveScope) { continue; }
		if (Binding.bSelector)
		{
			const auto* Property = FindFProperty<FBoolProperty>(Instance->GetClass(), Binding.SelectorParameter);
			const auto* Integer = FindFProperty<FIntProperty>(Instance->GetClass(), Binding.SelectorParameter);
   const int32 Value = Property ? static_cast<int32>(Property->GetPropertyValue_InContainer(Instance)) : Integer ? Integer->GetPropertyValue_InContainer(Instance) : 0;
   if ((Property || Integer) && (Binding.bSelectorFallback ? !Binding.SelectorExplicitValues.Contains(Value) : Value == Binding.SelectorValue)) { Result.Kind = ElilToonUnityAnimatorStateKind::Selector; Result.Name = Binding.SourceName; Result.Source = Binding.Source; return Result; }
			continue;
		}
		const auto* Machine = Instance->GetStateMachineInstanceFromName(Binding.MachineName);
		if (!Machine || Machine->GetCurrentStateName() != Binding.StateName) { continue; }
		const auto* CurrentBinding = Instance->CompiledStateBindings.FindByPredicate([&](const auto& B) { return B.Layer == Layer && B.MachineName == Binding.MachineName && B.StateName == Machine->GetCurrentStateName(); });
		if (CurrentBinding) { Result.Source = CurrentBinding->Source; Result.Name = CurrentBinding->SourceName; }
		else { Result.Name = Machine->GetCurrentStateName().ToString(); }
		Result.Kind = ElilToonUnityAnimatorStateKind::StateMachine; Result.bHasTime = Instance->GetRelevantAnimLength(Instance->GetStateMachineIndex(Binding.MachineName), Machine->GetCurrentState()) > 0; if (Result.bHasTime) { Result.NormalizedTime = Instance->GetRelevantAnimTimeFraction(Instance->GetStateMachineIndex(Binding.MachineName), Machine->GetCurrentState()); }
		if (const auto* Description = Instance->GetStateMachineInstanceDesc(Binding.MachineName))
		{
			for (int32 I = 0; I < Description->Transitions.Num(); ++I)
			{
				if (!Machine->IsTransitionActive(I)) { continue; }
				Result.bInTransition = true;
				const auto& Transition = Description->Transitions[I];
				if (Description->States.IsValidIndex(Transition.NextState)) { Result.DestinationName = Description->States[Transition.NextState].StateName.ToString(); Result.bHasDestinationTime = Instance->GetRelevantAnimLength(Instance->GetStateMachineIndex(Binding.MachineName), Transition.NextState) > 0; if (Result.bHasDestinationTime) { Result.DestinationNormalizedTime = Instance->GetRelevantAnimTimeFraction(Instance->GetStateMachineIndex(Binding.MachineName), Transition.NextState); } }
				Result.TransitionProgress = Instance->GetInstanceTransitionTimeElapsedFraction(Instance->GetStateMachineIndex(Binding.MachineName), I);
			}
		}
		return Result;
	}
	return Result;
}
void UlilToonUnityAnimatorComponent::EndPlay(const EEndPlayReason::Type Reason) { StopController(); Super::EndPlay(Reason); }
