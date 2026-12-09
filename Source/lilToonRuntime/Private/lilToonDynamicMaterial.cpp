#include "lilToonDynamicMaterial.h"

#include "lilToonMaterialInstance.h"

void UlilToonDynamicMaterial::Initialize(
	UlilToonMaterialInstance* InParent,
	USkinnedAsset* InSourceSkinnedAsset,
	const FName InSourceMaterialSlotName)
{
	check(IsInGameThread());
	Parent = InParent;
	SourceSkinnedAsset = InSourceSkinnedAsset;
	SourceMaterialSlotName = InSourceMaterialSlotName;
	MaterialDefinition = Parent
		? Parent->GetMaterialDefinitionRef()
		: FlilToonMaterialDefinition();
	lilToon::CompiledMaterial::NormalizeDefinition(MaterialDefinition);
	InvalidateCompiledMaterial();
}

void UlilToonDynamicMaterial::SetBlendMode(const ElilToonBlendMode NewBlendMode)
{
	if (MaterialDefinition.RenderState.BlendMode == NewBlendMode)
	{
		return;
	}
	FlilToonMaterialDefinition Definition = MaterialDefinition;
	lilToon::CompiledMaterial::ApplyBlendModePreset(Definition, NewBlendMode);
	SetMaterialDefinition(Definition);
}

void UlilToonDynamicMaterial::SetMaterialDefinition(const FlilToonMaterialDefinition& Definition)
{
	check(IsInGameThread());
	MaterialDefinition = Definition;
	lilToon::CompiledMaterial::NormalizeDefinition(MaterialDefinition);
	InvalidateCompiledMaterial();
}

void UlilToonDynamicMaterial::ResetToParent()
{
	check(IsInGameThread());
	MaterialDefinition = Parent
		? Parent->GetMaterialDefinitionRef()
		: FlilToonMaterialDefinition();
	lilToon::CompiledMaterial::NormalizeDefinition(MaterialDefinition);
	InvalidateCompiledMaterial();
}

TSharedRef<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe>
UlilToonDynamicMaterial::GetCompiledMaterialSnapshot() const
{
	check(IsInGameThread());
	return lilToon::CompiledMaterial::GetOrCompile(
		MaterialDefinition,
		Revision,
		CompiledRevision,
		CompilerGeneration,
		CompiledSnapshot);
}

void UlilToonDynamicMaterial::InvalidateCompiledMaterial()
{
	++Revision;
	if (Revision == 0)
	{
		Revision = 1;
	}
	CompiledRevision = 0;
	CompilerGeneration = 0;
	CompiledSnapshot.Reset();
	Changed.Broadcast(this);
}
