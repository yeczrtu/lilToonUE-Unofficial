#include "lilToonAudioLinkBindingComponent.h"

#include "Components/MeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "lilToonAudioLinkMaterialBindings.h"
#include "lilToonSkeletalMeshComponent.h"
#include "lilToonStaticMeshComponent.h"

DEFINE_LOG_CATEGORY_STATIC(LoglilToonAudioLinkBinding, Log, All);

UlilToonAudioLinkBindingComponent::UlilToonAudioLinkBindingComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bTickEvenWhenPaused = true;
	PrimaryComponentTick.TickInterval = 0.0f;
}

void UlilToonAudioLinkBindingComponent::OnRegister()
{
	Super::OnRegister();
	if (HasBegunPlay()) RefreshBindings();
}

void UlilToonAudioLinkBindingComponent::BeginPlay()
{
	Super::BeginPlay();
	RefreshBindings();
}

void UlilToonAudioLinkBindingComponent::RefreshBindings()
{
	if (!GetOwner() || !GetWorld() || !GetWorld()->IsGameWorld()) return;
	for (int32 Index = Bindings.Num() - 1; Index >= 0; --Index)
	{
		const auto& Binding = Bindings[Index];
		UMeshComponent* Mesh = Binding.Mesh.Get();
		if (!Mesh || !Mesh->IsRegistered() || Binding.MaterialIndex >= Mesh->GetNumMaterials() ||
			Mesh->GetMaterial(Binding.MaterialIndex) != Binding.Instance)
		{
			UMaterialInstanceDynamic* RemovedMID = Binding.Instance;
			if (Mesh && Binding.bOwnsInstance && Binding.MaterialIndex < Mesh->GetNumMaterials() &&
				Mesh->GetMaterial(Binding.MaterialIndex) == RemovedMID)
			{
				Mesh->SetMaterial(Binding.MaterialIndex, Binding.Original);
			}
			Bindings.RemoveAtSwap(Index);
			if (!Bindings.ContainsByPredicate([RemovedMID](const auto& Entry) { return Entry.Instance == RemovedMID; }))
			{
				UlilToonAudioLinkMaterialBindings::Unregister(this, RemovedMID);
			}
			if (Mesh) UpdateBounds(Mesh);
		}
	}

	TInlineComponentArray<UMeshComponent*> Meshes(GetOwner());
	for (UMeshComponent* Mesh : Meshes)
	{
		// These already register their preview and ray-tracing MIDs automatically.
		if (!Mesh->IsRegistered() || Mesh->IsA<UlilToonSkeletalMeshComponent>() || Mesh->IsA<UlilToonStaticMeshComponent>()) continue;
		for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
		{
			if (Bindings.ContainsByPredicate([Mesh, Slot](const auto& Entry) { return Entry.Mesh == Mesh && Entry.MaterialIndex == Slot; })) continue;
			UMaterialInterface* Material = Mesh->GetMaterial(Slot);
			float HasWorldAudioParameter = 0.0f;
			if (!Material || !Material->GetScalarParameterValue(TEXT("UseWorldAudioLinkTexture"), HasWorldAudioParameter)) continue;
			UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(Material);
			const bool bOwnsMID = !MID;
			if (!MID) MID = UMaterialInstanceDynamic::Create(Material, this);
			if (!MID) continue;
			auto& Binding = Bindings.AddDefaulted_GetRef();
			Binding.Mesh = Mesh;
			Binding.MaterialIndex = Slot;
			Binding.Original = Material;
			Binding.Instance = MID;
			Binding.bOwnsInstance = bOwnsMID;
			if (bOwnsMID) Mesh->SetMaterial(Slot, MID);
			UlilToonAudioLinkMaterialBindings::Register(this, MID);
		}
		UpdateBounds(Mesh);
	}
}

void UlilToonAudioLinkBindingComponent::UpdateBounds(UMeshComponent* Mesh)
{
	float ExpansionCm = 0.0f;
	for (const auto& Binding : Bindings)
	{
		if (Binding.Mesh != Mesh || !Binding.Instance) continue;
		float UseAudio = 0.0f, UseVertex = 0.0f;
		FLinearColor Strength = FLinearColor::Black;
		Binding.Instance->GetScalarParameterValue(TEXT("UseAudioLink"), UseAudio);
		Binding.Instance->GetScalarParameterValue(TEXT("AudioLink2Vertex"), UseVertex);
		if (UseAudio > 0.5f && UseVertex > 0.5f && Binding.Instance->GetVectorParameterValue(TEXT("AudioLinkVertexStrength"), Strength))
		{
			const double Offset = (FVector(Strength.R, Strength.G, Strength.B).Size() + FMath::Abs(Strength.A)) *
				100.0 * Mesh->GetComponentScale().GetAbsMax();
			if (FMath::IsFinite(Offset) && Offset <= MAX_flt) ExpansionCm = FMath::Max(ExpansionCm, static_cast<float>(Offset));
		}
	}
	auto* BoundsBinding = BoundsBindings.FindByPredicate([Mesh](const auto& Entry) { return Entry.Mesh == Mesh; });
	if (ExpansionCm <= 0.0f)
	{
		if (BoundsBinding && Mesh->BoundsScale == BoundsBinding->AppliedScale)
		{
			Mesh->SetBoundsScale(BoundsBinding->OriginalScale);
		}
		BoundsBindings.RemoveAll([Mesh](const auto& Entry) { return Entry.Mesh == Mesh; });
		return;
	}
	if (!BoundsBinding)
	{
		BoundsBinding = &BoundsBindings.AddDefaulted_GetRef();
		BoundsBinding->Mesh = Mesh;
		BoundsBinding->OriginalScale = Mesh->BoundsScale;
		BoundsBinding->AppliedScale = Mesh->BoundsScale;
	}
	// Derive from unscaled bounds each time, so animation and nonuniform scale are safe.
	const FVector Extent = Mesh->CalcBounds(Mesh->GetComponentTransform()).BoxExtent /
		FMath::Max(Mesh->BoundsScale, UE_SMALL_NUMBER);
	// BoundsScale cannot expand an exactly zero axis. Keep other axes conservative
	// and direct flat-mesh users to our components with additive CalcBounds support.
	if (Extent.GetMin() <= UE_SMALL_NUMBER && !BoundsBinding->bWarnedDegenerate)
	{
		UE_LOG(LoglilToonAudioLinkBinding, Warning,
			TEXT("%s has zero-thickness bounds. Use a lilToon mesh component or author nonzero mesh bounds for AudioLink vertex displacement."), *Mesh->GetPathName());
		BoundsBinding->bWarnedDegenerate = true;
	}
	double MinPositiveExtent = MAX_flt;
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		if (Extent[Axis] > UE_SMALL_NUMBER) MinPositiveExtent = FMath::Min(MinPositiveExtent, Extent[Axis]);
	}
	if (MinPositiveExtent == MAX_flt) return;
	const float MinExtent = static_cast<float>(MinPositiveExtent);
	const float RequiredScale = FMath::Max(BoundsBinding->OriginalScale, 1.0f) + ExpansionCm / MinExtent;
	if (FMath::IsFinite(RequiredScale) && RequiredScale > Mesh->BoundsScale)
	{
		Mesh->SetBoundsScale(RequiredScale);
		BoundsBinding->AppliedScale = RequiredScale;
	}
}

void UlilToonAudioLinkBindingComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	RefreshElapsed += DeltaTime;
	if (RefreshElapsed >= 0.25f)
	{
		RefreshElapsed = 0.0f;
		RefreshBindings();
	}
	TSet<UMeshComponent*> Updated;
	for (const auto& Binding : Bindings)
	{
		if (UMeshComponent* Mesh = Binding.Mesh.Get(); Mesh && !Updated.Contains(Mesh))
		{
			Updated.Add(Mesh);
			UpdateBounds(Mesh);
		}
	}
}

void UlilToonAudioLinkBindingComponent::RestoreBindings()
{
	UlilToonAudioLinkMaterialBindings::UnregisterOwner(this);
	for (const auto& Binding : Bindings)
	{
		UMeshComponent* Mesh = Binding.Mesh.Get();
		if (Binding.bOwnsInstance && Mesh && Binding.MaterialIndex < Mesh->GetNumMaterials() && Mesh->GetMaterial(Binding.MaterialIndex) == Binding.Instance)
		{
			Mesh->SetMaterial(Binding.MaterialIndex, Binding.Original);
		}
	}
	for (const auto& Binding : BoundsBindings)
	{
		if (UMeshComponent* Mesh = Binding.Mesh.Get(); Mesh && Mesh->BoundsScale == Binding.AppliedScale)
		{
			Mesh->SetBoundsScale(Binding.OriginalScale);
		}
	}
	Bindings.Reset();
	BoundsBindings.Reset();
}

void UlilToonAudioLinkBindingComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	RestoreBindings();
	Super::EndPlay(EndPlayReason);
}

void UlilToonAudioLinkBindingComponent::OnUnregister()
{
	RestoreBindings();
	Super::OnUnregister();
}
