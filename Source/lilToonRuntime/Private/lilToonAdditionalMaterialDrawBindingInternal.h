#pragma once

#include "CoreMinimal.h"
#include "lilToonAdditionalMaterialDrawBinding.h"

class USkeletalMesh;
class UStaticMesh;

namespace lilToon::AdditionalMaterialDraw::Internal
{
int32 FindBinding(TConstArrayView<FlilToonAdditionalMaterialDrawBinding> Bindings, FName SlotName);

void SetOverrideMaterials(
	FlilToonAdditionalMaterialDrawBinding& Binding,
	TConstArrayView<UMaterialInterface*> Materials);

bool CanMoveMaterial(const FlilToonAdditionalMaterialDrawBinding& Binding, int32 FromIndex, int32 ToIndex);
void MoveMaterial(FlilToonAdditionalMaterialDrawBinding& Binding, int32 FromIndex, int32 ToIndex);
void ApplyRebindProof(FlilToonAdditionalMaterialDrawBinding& Binding, FlilToonAdditionalMaterialDrawBinding&& Proof);

#if WITH_EDITOR
void MergeImportedBindings(
	TArray<FlilToonAdditionalMaterialDrawBinding>& Bindings,
	TArray<FlilToonAdditionalMaterialDrawBinding>&& IncomingBindings);
#endif

const TArray<TObjectPtr<UMaterialInterface>>& GetEffectiveMaterials(
	const FlilToonAdditionalMaterialDrawBinding& Binding);

/** Saved visibility: the UE override, else the imported Renderer's state (a hidden Renderer of a combined Unity model keeps its binding hidden). */
bool IsVisible(const FlilToonAdditionalMaterialDrawBinding& Binding);

void SetVisibilityOverride(FlilToonAdditionalMaterialDrawBinding& Binding, bool bVisible);
void ClearVisibilityOverride(FlilToonAdditionalMaterialDrawBinding& Binding);

ElilToonAdditionalMaterialBindingStatus Validate(
	const FlilToonAdditionalMaterialDrawBinding& Binding,
	const USkeletalMesh* Mesh);

ElilToonAdditionalMaterialBindingStatus Validate(
	const FlilToonAdditionalMaterialDrawBinding& Binding,
	const UStaticMesh* Mesh);

bool CaptureManualProof(
	USkeletalMesh* Mesh,
	FName SlotName,
	FlilToonAdditionalMaterialDrawBinding& OutBinding);

bool CaptureManualProof(
	UStaticMesh* Mesh,
	FName SlotName,
	FlilToonAdditionalMaterialDrawBinding& OutBinding);

bool IsUnambiguousImportedRebindProof(
	const FlilToonAdditionalMaterialDrawBinding& Proof);

FlilToonAdditionalMaterialDrawBindingInfo MakeInfo(
	const FlilToonAdditionalMaterialDrawBinding& Binding,
	ElilToonAdditionalMaterialBindingStatus Status);
}
