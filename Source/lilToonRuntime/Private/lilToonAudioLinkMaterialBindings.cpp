#include "lilToonAudioLinkMaterialBindings.h"

#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "lilToonAudioLinkWorldSubsystem.h"

namespace
{
const FName WorldTextureParameter(TEXT("WorldAudioLinkTexture"));
const FName WorldEnabledParameter(TEXT("UseWorldAudioLinkTexture"));
}

bool UlilToonAudioLinkMaterialBindings::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UlilToonAudioLinkMaterialBindings::Initialize(FSubsystemCollectionBase& Collection)
{
	Collection.InitializeDependency<UlilToonAudioLinkWorldSubsystem>();
	Super::Initialize(Collection);
}

void UlilToonAudioLinkMaterialBindings::Register(UObject* Owner, UMaterialInstanceDynamic* Material)
{
	check(IsInGameThread());
	UWorld* World = Owner ? Owner->GetWorld() : nullptr;
	if (!World || !Material) return;
	auto* Bindings = World->GetSubsystem<UlilToonAudioLinkMaterialBindings>();
	float Enabled = 0.0f;
	if (!Bindings || !Material->GetScalarParameterValue(WorldEnabledParameter, Enabled)) return;
	FBinding& Binding = Bindings->Materials.FindOrAdd(Material);
	if (!Binding.bInitialized)
	{
		UTexture* Texture = nullptr;
		Material->GetTextureParameterValue(WorldTextureParameter, Texture);
		Binding.PreviousTexture.Reset(Texture);
		Binding.PreviousEnabled = Enabled;
		Binding.bInitialized = true;
	}
	Binding.Owners.Add(Owner);
	// Refresh also repairs parameters after a state-owned MID copied its overrides.
	Bindings->Apply(Material, Binding, true);
}

void UlilToonAudioLinkMaterialBindings::Unregister(UObject* Owner, UMaterialInstanceDynamic* Material)
{
	check(IsInGameThread());
	UWorld* World = Owner ? Owner->GetWorld() : nullptr;
	auto* Bindings = World ? World->GetSubsystem<UlilToonAudioLinkMaterialBindings>() : nullptr;
	if (!Bindings || !Material) return;
	FBinding* Binding = Bindings->Materials.Find(Material);
	if (Binding)
	{
		Binding->Owners.Remove(Owner);
		if (Binding->Owners.IsEmpty())
		{
			Bindings->Restore(Material, *Binding);
			Bindings->Materials.Remove(Material);
		}
	}
}

void UlilToonAudioLinkMaterialBindings::UnregisterOwner(UObject* Owner)
{
	check(IsInGameThread());
	UWorld* World = Owner ? Owner->GetWorld() : nullptr;
	auto* Bindings = World ? World->GetSubsystem<UlilToonAudioLinkMaterialBindings>() : nullptr;
	if (!Bindings) return;
	for (auto It = Bindings->Materials.CreateIterator(); It; ++It)
	{
		It.Value().Owners.Remove(Owner);
		if (It.Value().Owners.IsEmpty())
		{
			Bindings->Restore(It.Key().Get(), It.Value());
			It.RemoveCurrent();
		}
	}
}

void UlilToonAudioLinkMaterialBindings::Apply(UMaterialInstanceDynamic* Material, FBinding& Binding, const bool bForce)
{
	const auto* Audio = GetWorld()->GetSubsystem<UlilToonAudioLinkWorldSubsystem>();
	UTexture* Texture = Audio ? Audio->GetAudioTexture() : nullptr;
	const bool bEnabled = Texture && Audio->HasLiveInput();
	UTexture* CurrentTexture = nullptr;
	float CurrentEnabled = 0.0f;
	Material->GetTextureParameterValue(WorldTextureParameter, CurrentTexture);
	Material->GetScalarParameterValue(WorldEnabledParameter, CurrentEnabled);
	UTexture* DesiredTexture = Texture ? Texture : Binding.PreviousTexture.Get();
	if (bForce || CurrentTexture != DesiredTexture)
	{
		Material->SetTextureParameterValue(WorldTextureParameter, DesiredTexture);
		Binding.AppliedTexture = Texture;
	}
	if (bForce || CurrentEnabled != (bEnabled ? 1.0f : 0.0f))
	{
		Material->SetScalarParameterValue(WorldEnabledParameter, bEnabled ? 1.0f : 0.0f);
		Binding.bAppliedEnabled = bEnabled;
	}
}

void UlilToonAudioLinkMaterialBindings::Restore(UMaterialInstanceDynamic* Material, const FBinding& Binding)
{
	if (!Material) return;
	Material->SetScalarParameterValue(WorldEnabledParameter, Binding.PreviousEnabled);
	Material->SetTextureParameterValue(WorldTextureParameter, Binding.PreviousTexture.Get());
}

void UlilToonAudioLinkMaterialBindings::Tick(float DeltaTime)
{
	for (auto It = Materials.CreateIterator(); It; ++It)
	{
		FBinding& Binding = It.Value();
		for (auto Owner = Binding.Owners.CreateIterator(); Owner; ++Owner)
		{
			if (!Owner->IsValid()) Owner.RemoveCurrent();
		}
		UMaterialInstanceDynamic* Material = It.Key().Get();
		if (!Material || Binding.Owners.IsEmpty())
		{
			Restore(Material, Binding);
			It.RemoveCurrent();
			continue;
		}
		Apply(Material, Binding, false);
	}
}

void UlilToonAudioLinkMaterialBindings::Deinitialize()
{
	for (const auto& Entry : Materials) Restore(Entry.Key.Get(), Entry.Value);
	Materials.Reset();
	Super::Deinitialize();
}

TStatId UlilToonAudioLinkMaterialBindings::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UlilToonAudioLinkMaterialBindings, STATGROUP_Tickables);
}
