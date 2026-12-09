#pragma once

#include "CoreMinimal.h"
#include "lilToonSecondaryMotion.h"
#include "lilToonSecondaryMotionControlRigBuilder.h"

class UAnimBlueprint;
class UControlRigRuntimeAsset;
class USkeletalMesh;
class UlilToonSecondaryMotionAsset;

/** Outcome of an editor operation on one secondary motion asset. */
struct FlilToonSecondaryMotionOperationResult
{
	bool bSucceeded = false;
	TArray<FlilToonSecondaryMotionConversionMessage> Messages;
	UControlRigRuntimeAsset* Rig = nullptr;
	UAnimBlueprint* Blueprint = nullptr;
	int32 AssignedMeshes = 0;
};

/** The asset's generated Control Rig when it was edited by hand after the last conversion; otherwise null. */
UControlRigRuntimeAsset* FindEditedSecondaryMotionControlRig(const UlilToonSecondaryMotionAsset& Asset);

/**
 * Rebuilds the generated Control Rig in place, or creates CR_<name> next to the asset, and makes
 * sure the post-process AnimBP ABP_<name> exists. The conversion is first tried on a scratch rig,
 * so a failure leaves an existing rig untouched.
 */
FlilToonSecondaryMotionOperationResult ConvertSecondaryMotionAsset(UlilToonSecondaryMotionAsset& Asset);

/** The asset's generated KawaiiPhysics AnimBP when it was edited by hand after the last conversion; otherwise null. */
UAnimBlueprint* FindEditedSecondaryMotionKawaiiPhysicsBlueprint(const UlilToonSecondaryMotionAsset& Asset);

/**
 * Rebuilds the generated KawaiiPhysics AnimBP in place, or creates ABP_<name>_KawaiiPhysics next to
 * the asset. The conversion is first tried on a scratch AnimBP, so a failure leaves an existing
 * one untouched. An AnimBP made for another skeleton (the asset's skeleton was changed) is kept
 * for the meshes that run it, and a new one is created. Needs the KawaiiPhysics plugin; the
 * result's messages say why when it is missing.
 */
FlilToonSecondaryMotionOperationResult ConvertSecondaryMotionAssetToKawaiiPhysics(UlilToonSecondaryMotionAsset& Asset);

/** Target meshes moved by the asset that already run a post-process AnimBP not generated from secondary motion. */
TArray<USkeletalMesh*> FindForeignPostProcessMeshes(const UlilToonSecondaryMotionAsset& Asset,
	ElilToonSecondaryMotionConverter Converter = ElilToonSecondaryMotionConverter::ControlRigDynamics);

/**
 * Assigns Converter's generated post-process AnimBP to every target mesh the asset moves, adding
 * the sockets those meshes need, as one undoable transaction. Meshes with a post-process AnimBP
 * that was not generated are skipped unless bReplaceForeign is set; those running another
 * converter's generated AnimBP are switched over.
 */
FlilToonSecondaryMotionOperationResult AssignSecondaryMotionAsset(UlilToonSecondaryMotionAsset& Asset, bool bReplaceForeign,
	ElilToonSecondaryMotionConverter Converter = ElilToonSecondaryMotionConverter::ControlRigDynamics);
