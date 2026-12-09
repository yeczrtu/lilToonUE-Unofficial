#include "lilToonUnityAnimInstance.h"
#include "lilToonUnityAnimatorComponent.h"
#include "UObject/UnrealType.h"
#include "lilToonUnityGraphNodes.h"

void UlilToonUnityAnimInstance::ConsumeTriggerAfterEvaluation(FName Variable)
{
	check(IsInGameThread()); ConsumedTriggers.AddUnique(Variable);
}
void UlilToonUnityAnimInstance::ConsumeTransitionTriggers(FName Notification)
{
 check(IsInGameThread());
 if (const auto* Binding = CompiledTriggerBindings.FindByPredicate([&](const auto& B) { return B.Notification == Notification; }))
 {
  // Notify dispatch may follow NativePostEvaluateAnimation. Consume now, after
  // the standard transition decision, so the next frame cannot see it again.
  for (FName Parameter : Binding->Parameters) if (auto* Property = FindFProperty<FBoolProperty>(GetClass(), Parameter)) { Property->SetPropertyValue_InContainer(this, false); }
 }
}
bool UlilToonUnityAnimInstance::HandleNotify(const FAnimNotifyEvent& Event)
{
 // Native state machines dispatch this on the Game Thread after deciding a
 // transition. Keep ordinary notify handlers available for user edits.
 ConsumeTransitionTriggers(Event.NotifyName);
 return Super::HandleNotify(Event);
}
void UlilToonUnityAnimInstance::NativePostEvaluateAnimation()
{
	Super::NativePostEvaluateAnimation();
	check(IsInGameThread());
	for (FName Variable : ConsumedTriggers)
	{
		if (auto* Property = FindFProperty<FBoolProperty>(GetClass(), Variable)) { Property->SetPropertyValue_InContainer(this, false); }
	}
	ConsumedTriggers.Reset();
	if (Animator && !PoseSource) { Animator->ApplyEvaluatedProperties(*this); }
}


void UlilToonUnityAnimInstance::CaptureParameterSnapshot()
{
 check(IsInGameThread()); ParameterSnapshot.Reset();
 for (FName Name : CompiledConditionParameters)
 {
  const auto* Property = FindFProperty<FProperty>(GetClass(), Name); if (!Property) { continue; }
  if (const auto* Bool = CastField<FBoolProperty>(Property)) { ParameterSnapshot.Add(Property->GetFName(), Bool->GetPropertyValue_InContainer(this) ? 1 : 0); }
  else if (const auto* Number = CastField<FNumericProperty>(Property))
  {
   const void* Value = Property->ContainerPtrToValuePtr<void>(this);
   ParameterSnapshot.Add(Property->GetFName(), Number->IsFloatingPoint() ? Number->GetFloatingPointPropertyValue(Value) : static_cast<double>(Number->GetSignedIntPropertyValue(Value)));
  }
 }
}
bool UlilToonUnityAnimInstance::EvaluateUnityConditions(int32 RuleIndex, float StateElapsedTime) const
{
 const auto* Rule = CompiledConditions.IsValidIndex(RuleIndex) ? &CompiledConditions[RuleIndex] : nullptr;
 if (!Rule || (Rule->bHasExitTime && StateElapsedTime < Rule->ExitTimeSeconds)) { return false; }
 for (const auto& C : Rule->Conditions)
 {
  const double* Value = ParameterSnapshot.Find(C.Parameter); if (!Value) { return false; }
  bool Pass = false;
  switch (C.Comparison)
  {
  case ElilToonAnimatorConditionMode::If: Pass = *Value != 0; break;
  case ElilToonAnimatorConditionMode::IfNot: Pass = *Value == 0; break;
  case ElilToonAnimatorConditionMode::Greater: Pass = *Value > C.Threshold; break;
  case ElilToonAnimatorConditionMode::Less: Pass = *Value < C.Threshold; break;
  case ElilToonAnimatorConditionMode::Equals: Pass = *Value == C.Threshold; break;
  case ElilToonAnimatorConditionMode::NotEqual: Pass = *Value != C.Threshold; break;
  default: return false;
  }
  if (!Pass) { return false; }
 }
 return true;
}
