#pragma once

#include "CoreMinimal.h"

DECLARE_LOG_CATEGORY_EXTERN(LoglilToonSkeletalMeshComponent, Log, All);

namespace lilToon::SkeletalMesh::Internal
{
/** Updates a slot's cached structural signature and reports proxy incompatibility. */
bool UpdateMaterialStructuralSignature(
	uint64 NewStructuralSignature,
	uint64& InOutCachedStructuralSignature);

/** Resizes the per-slot cache without clearing signatures for unchanged slots. */
void PreserveMaterialStructuralSignatureSlots(
	TArray<uint64>& InOutCachedStructuralSignatures,
	int32 RequiredSlotCount);
}
