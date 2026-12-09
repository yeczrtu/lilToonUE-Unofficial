#include "lilToonMaterialInstance.h"

#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
FlilToonMaterialDefinitionChanged GlilToonMaterialDefinitionChanged;

const UMaterialInterface* GetMaterialInstanceParent(const UMaterialInterface* MaterialInterface)
{
	const UMaterialInstance* MaterialInstance = Cast<UMaterialInstance>(MaterialInterface);
	return MaterialInstance ? MaterialInstance->Parent.Get() : nullptr;
}
}

const UlilToonMaterialInstance* UlilToonMaterialInstance::FindlilToonMaterial(const UMaterialInterface* MaterialInterface)
{
	// Brent's cycle detector walks the parent chain in order without allocating a
	// visited set. Every unique material is inspected before a repeated node ends
	// the traversal, including malformed cyclic transient material graphs.
	const UMaterialInterface* CurrentMaterial = MaterialInterface;
	const UMaterialInterface* CycleCheckpoint = MaterialInterface;
	uint32 CheckpointDistance = 1;
	uint32 DistanceFromCheckpoint = 0;

	while (CurrentMaterial)
	{
		if (const UlilToonMaterialInstance* lilToonMaterial = Cast<UlilToonMaterialInstance>(CurrentMaterial))
		{
			return lilToonMaterial;
		}

		CurrentMaterial = GetMaterialInstanceParent(CurrentMaterial);
		if (!CurrentMaterial)
		{
			break;
		}

		++DistanceFromCheckpoint;
		if (CurrentMaterial == CycleCheckpoint)
		{
			break;
		}

		if (DistanceFromCheckpoint == CheckpointDistance)
		{
			CycleCheckpoint = CurrentMaterial;
			CheckpointDistance = CheckpointDistance <= MAX_uint32 / 2
				? CheckpointDistance * 2
				: MAX_uint32;
			DistanceFromCheckpoint = 0;
		}
	}

	return nullptr;
}

UlilToonMaterialInstance* UlilToonMaterialInstance::CreateUEStandardRuntimeInstance(
	UObject* Owner,
	UMaterialInterface* SourceMaterial)
{
	const UlilToonMaterialInstance* SourceDefinition = FindlilToonMaterial(SourceMaterial);
	if (!Owner || !SourceDefinition)
	{
		return nullptr;
	}

	// Duplicating a cooked MIC does not copy its inline shader maps. An empty
	// child inherits the source's compiled permutation and uniform overrides.
	auto* Instance = NewObject<UlilToonMaterialInstance>(Owner, NAME_None, RF_Transient);
	Instance->MaterialDefinition = SourceDefinition->MaterialDefinition;
	// Keep intermediate MIC overrides and their cooked permutation. A MID cannot
	// be a parent; its local overrides are copied onto our owned MID by the caller.
	UMaterialInterface* SourceParent = SourceMaterial;
	if (const auto* SourceMID = Cast<UMaterialInstanceDynamic>(SourceMaterial))
	{
		SourceParent = SourceMID->Parent;
	}
	if (!Instance->SetParentInternal(SourceParent, false))
	{
		return nullptr;
	}
	// MIC base-property getters use cached values instead of forwarding to Parent.
	Instance->UpdateOverridableBaseProperties();
	Instance->InitResources();
	return Instance;
}

void UlilToonMaterialInstance::SetBlendMode(const ElilToonBlendMode NewBlendMode)
{
	if (MaterialDefinition.RenderState.BlendMode == NewBlendMode)
	{
		return;
	}
	FlilToonMaterialDefinition Definition = MaterialDefinition;
	lilToon::CompiledMaterial::ApplyBlendModePreset(Definition, NewBlendMode);
	SetMaterialDefinition(Definition);
}

void UlilToonMaterialInstance::SetMaterialDefinition(const FlilToonMaterialDefinition& Definition)
{
	const FLinearColor PreviousBaseColor = MaterialDefinition.Main.BaseColor;
	const FLinearColor PreviousFakeShadowColor =
		MaterialDefinition.Lighting.FakeShadowColor;
	MaterialDefinition = Definition;
	SynchronizeFakeShadowOnlyColorEdit(
		PreviousBaseColor,
		PreviousFakeShadowColor);
	lilToon::CompiledMaterial::NormalizeDefinition(MaterialDefinition);

#if WITH_EDITOR
	// State-owned copies publish uniforms through their MID in every build.
	// Keep the source's cooked permutation and base properties in editor play too.
	if (!UEStandardRuntimeParameterOverrides)
	{
		ApplyUEStandardParameterOverrides();
		UpdateCachedData();
	}
#endif

	NotifyMaterialDefinitionChanged();
}

void UlilToonMaterialInstance::SynchronizeFakeShadowOnlyColorEdit(
	const FLinearColor& PreviousBaseColor,
	const FLinearColor& PreviousFakeShadowColor)
{
	if (MaterialDefinition.RenderState.MaterialRole !=
		ElilToonMaterialRole::FakeShadowOnly)
	{
		return;
	}

	const bool bBaseColorChanged =
		MaterialDefinition.Main.BaseColor != PreviousBaseColor;
	const bool bFakeShadowColorChanged =
		MaterialDefinition.Lighting.FakeShadowColor !=
		PreviousFakeShadowColor;
	if (bBaseColorChanged == bFakeShadowColorChanged)
	{
		// Preserve an explicit full-definition edit when both values changed.
		return;
	}

	if (bBaseColorChanged)
	{
		MaterialDefinition.Lighting.FakeShadowColor =
			MaterialDefinition.Main.BaseColor;
	}
	else
	{
		MaterialDefinition.Main.BaseColor =
			MaterialDefinition.Lighting.FakeShadowColor;
	}
}

TSharedRef<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe>
UlilToonMaterialInstance::GetCompiledMaterialSnapshot() const
{
	check(IsInGameThread());
	return lilToon::CompiledMaterial::GetOrCompile(
		MaterialDefinition,
		MaterialRevision,
		CompiledMaterialRevision,
		CompiledMaterialCompilerGeneration,
		CompiledMaterialSnapshot);
}

FlilToonMaterialDefinitionChanged& UlilToonMaterialInstance::OnlilToonMaterialDefinitionChanged()
{
	return GlilToonMaterialDefinitionChanged;
}

void UlilToonMaterialInstance::NotifyMaterialDefinitionChanged()
{
	++MaterialRevision;
	if (MaterialRevision == 0)
	{
		MaterialRevision = 1;
	}
	CompiledMaterialRevision = 0;
	CompiledMaterialCompilerGeneration = 0;
	CompiledMaterialSnapshot.Reset();
	GlilToonMaterialDefinitionChanged.Broadcast(this, MaterialRevision);
}
