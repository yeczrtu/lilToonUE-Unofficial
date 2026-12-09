#include "lilToonLightShadowSettingsComponent.h"
#include "Components/LightComponent.h"
#include "Engine/World.h"
#include "Misc/ScopeLock.h"

namespace
{
FCriticalSection ShadowSettingsLock;
struct FlilToonLightShadowSettingsEntry
{
	const UlilToonLightShadowSettingsComponent* Owner;
	FLightComponentId Light;
	FlilToonLightShadowSettings Settings;
};
TMap<const FSceneInterface*, TArray<FlilToonLightShadowSettingsEntry>> ShadowSettings;
}

UlilToonLightShadowSettingsComponent::UlilToonLightShadowSettingsComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	bTickInEditor = true;
}

void UlilToonLightShadowSettingsComponent::RefreshSettings()
{
	const FSceneInterface* Scene = GetWorld() ? GetWorld()->Scene : nullptr;
	if (PublishedScene != Scene) Unpublish();
	if (!Scene) return;
	FScopeLock Lock(&ShadowSettingsLock);
	auto& Entries = ShadowSettings.FindOrAdd(Scene);
	Entries.RemoveAll([this](const FlilToonLightShadowSettingsEntry& E) { return E.Owner == this; });
	if (IsValid(TargetLight) && TargetLight->GetWorld() == GetWorld() && TargetLight->IsRegistered())
	{
		FlilToonLightShadowSettings Copy = Settings;
		if (static_cast<uint8>(Copy.Mode) > static_cast<uint8>(ElilToonLightShadowMode::Soft)) Copy.Mode = ElilToonLightShadowMode::Inherit;
		auto Clamp = [](float Value, float Min, float Max, float Default) { return FMath::IsFinite(Value) ? FMath::Clamp(Value, Min, Max) : Default; };
		Copy.Strength = Clamp(Copy.Strength, 0, 1, 1);
		Copy.Priority = Clamp(Copy.Priority, 0, 100, 1);
		Copy.NormalBias = Clamp(Copy.NormalBias, -1, 4, -1);
		Copy.DepthBias = Clamp(Copy.DepthBias, -1, 16, -1);
		Copy.NearPlane = Clamp(Copy.NearPlane, 0.1f, 100000, 10);
		Copy.RequestedResolution = FMath::Clamp(Copy.RequestedResolution, 0, 16384);
		Entries.Add({this, TargetLight->GetLightComponentId(), Copy});
	}
	PublishedScene = Scene;
}

void UlilToonLightShadowSettingsComponent::Unpublish()
{
	FScopeLock Lock(&ShadowSettingsLock);
	if (auto* Entries = ShadowSettings.Find(PublishedScene))
	{
		Entries->RemoveAll([this](const FlilToonLightShadowSettingsEntry& E) { return E.Owner == this; });
		if (Entries->IsEmpty()) ShadowSettings.Remove(PublishedScene);
	}
	PublishedScene = nullptr;
}
void UlilToonLightShadowSettingsComponent::OnRegister() { Super::OnRegister(); RefreshSettings(); }
void UlilToonLightShadowSettingsComponent::OnUnregister() { Unpublish(); Super::OnUnregister(); }
void UlilToonLightShadowSettingsComponent::TickComponent(float Dt, ELevelTick Type, FActorComponentTickFunction* Fn)
{ Super::TickComponent(Dt, Type, Fn); RefreshSettings(); }
#if WITH_EDITOR
void UlilToonLightShadowSettingsComponent::PostEditChangeProperty(FPropertyChangedEvent& E)
{ Super::PostEditChangeProperty(E); RefreshSettings(); }
#endif
TMap<FLightComponentId, FlilToonLightShadowSettings> UlilToonLightShadowSettingsComponent::GetSceneSettings(const FSceneInterface* Scene)
{
	FScopeLock Lock(&ShadowSettingsLock);
	TMap<FLightComponentId, FlilToonLightShadowSettings> Result;
	if (const auto* Entries = ShadowSettings.Find(Scene))
	{
		TSet<FLightComponentId> Ambiguous;
		for (const auto& E : *Entries)
		{
			if (Result.Contains(E.Light)) Ambiguous.Add(E.Light);
			Result.Add(E.Light, E.Settings);
		}
		for (const auto Id : Ambiguous) Result.Remove(Id);
	}
	return Result;
}
