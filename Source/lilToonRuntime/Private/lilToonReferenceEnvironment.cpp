#include "lilToonReferenceEnvironment.h"
#include "Engine/World.h"
#include "Misc/ScopeLock.h"

namespace
{
	FCriticalSection RegistryLock;
	struct FEntry
	{
		const AlilToonReferenceEnvironment* Owner;
		FlilToonReferenceEnvironmentSettings Settings;
	};
	TMap<const FSceneInterface*, TArray<FEntry>> Registry;
}

bool FlilToonReferenceEnvironmentSettings::Validate(FString& OutError) const
{
	if (Shadow.LightTransform.ContainsNaN() || !FMath::IsFinite(Shadow.NearCm) || !FMath::IsFinite(Shadow.FarCm) ||
		!FMath::IsFinite(Shadow.OrthoWidthCm) || !FMath::IsFinite(Shadow.FieldOfViewDegrees) || !FMath::IsFinite(Shadow.DepthBias) ||
		Shadow.NearCm <= 0 || Shadow.FarCm <= Shadow.NearCm || Shadow.OrthoWidthCm <= 0 ||
		Shadow.FieldOfViewDegrees <= 0 || Shadow.FieldOfViewDegrees >= 180 || Shadow.Resolution < 16 || Shadow.Resolution > 2048 ||
		Shadow.FilterRadius < 0 || Shadow.FilterRadius > 4 || MainLightDirection.ContainsNaN() || MainLightDirection.IsNearlyZero() ||
		!FMath::IsFinite(MainLightColor.R) || !FMath::IsFinite(MainLightColor.G) || !FMath::IsFinite(MainLightColor.B) ||
		!FMath::IsFinite(DirectSHColor.R) || !FMath::IsFinite(DirectSHColor.G) || !FMath::IsFinite(DirectSHColor.B))
	{
		OutError = TEXT("Reference light/shadow input is invalid: check finite values, clipping planes, FOV, resolution [16,2048] and PCF radius [0,4].");
		return false;
	}
	if (!FMath::IsFinite(Background.R) || !FMath::IsFinite(Background.G) ||
		!FMath::IsFinite(Background.B) || !FMath::IsFinite(Background.A) ||
		!FMath::IsFinite(FogDensity) || !FMath::IsFinite(FogStart) || !FMath::IsFinite(FogEnd) ||
		!FMath::IsFinite(CameraNear) || !FMath::IsFinite(CameraFar) || CameraNear <= 0.0f || CameraFar <= CameraNear ||
		FogDensity < 0.0f || (FogMode == ElilToonUnityFogMode::Linear && FogEnd <= FogStart))
	{
		OutError = TEXT("Reference environment requires finite inputs, nonnegative density and an increasing linear fog range.");
		return false;
	}
	OutError.Reset();
	return true;
}

AlilToonReferenceEnvironment::AlilToonReferenceEnvironment()
{
	PrimaryActorTick.bCanEverTick = true;
}

bool AlilToonReferenceEnvironment::SetReferenceSettings(const FlilToonReferenceEnvironmentSettings& Input, FString& OutError)
{
	if (!Input.Validate(OutError)) return false;
	if (Input.bEnabled && GetWorld())
	{
		FScopeLock Lock(&RegistryLock);
		if (const auto* Entries = Registry.Find(GetWorld()->Scene))
		{
			if (Entries->ContainsByPredicate([this](const FEntry& Entry) { return Entry.Owner != this; }))
			{
				OutError = TEXT("A different reference environment is already enabled in this world.");
				return false;
			}
		}
	}
	Settings = Input;
	Publish();
	return true;
}

void AlilToonReferenceEnvironment::Publish()
{
	const FSceneInterface* Scene = GetWorld() ? GetWorld()->Scene : nullptr;
	if (PublishedScene != Scene) Unpublish();
	if (!Scene) return;
	FScopeLock Lock(&RegistryLock);
	auto& Entries = Registry.FindOrAdd(Scene);
	Entries.RemoveAll([this](const FEntry& Entry) { return Entry.Owner == this; });
	if (Settings.bEnabled) Entries.Add({this, Settings});
	PublishedScene = Scene;
}

void AlilToonReferenceEnvironment::Unpublish()
{
	FScopeLock Lock(&RegistryLock);
	if (auto* Entries = Registry.Find(PublishedScene))
	{
		Entries->RemoveAll([this](const FEntry& Entry) { return Entry.Owner == this; });
		if (Entries->IsEmpty()) Registry.Remove(PublishedScene);
	}
	PublishedScene = nullptr;
}

void AlilToonReferenceEnvironment::Tick(float DeltaSeconds) { Super::Tick(DeltaSeconds); Publish(); }
void AlilToonReferenceEnvironment::PostRegisterAllComponents() { Super::PostRegisterAllComponents(); Publish(); }
void AlilToonReferenceEnvironment::PostUnregisterAllComponents() { Unpublish(); Super::PostUnregisterAllComponents(); }
void AlilToonReferenceEnvironment::BeginDestroy() { Unpublish(); Super::BeginDestroy(); }
void AlilToonReferenceEnvironment::Destroyed() { Unpublish(); Super::Destroyed(); }

FlilToonReferenceEnvironmentSettings AlilToonReferenceEnvironment::GetForScene(const FSceneInterface* Scene)
{
	FScopeLock Lock(&RegistryLock);
	const auto* Entries = Registry.Find(Scene);
	// Ambiguous worlds never silently select an environment by actor iteration order.
	return Entries && Entries->Num() == 1 ? (*Entries)[0].Settings : FlilToonReferenceEnvironmentSettings();
}
