#pragma once

#include "CoreMinimal.h"
#include "lilToonSecondaryMotionConversionCommon.h"

class UControlRigRuntimeAsset;
class UlilToonSecondaryMotionAsset;

struct FlilToonSecondaryMotionControlRigResult
{
	TArray<FlilToonSecondaryMotionConversionMessage> Messages;
	int32 Solvers = 0;
	int32 Chains = 0;
	/** Simulated particles; kinematic chain anchors are not counted. */
	int32 Particles = 0;
	int32 Colliders = 0;
	int32 Confiners = 0;
	int32 Constraints = 0;
};

/** A new, empty runtime Control Rig asset in its own package (not yet registered with the asset registry). */
UControlRigRuntimeAsset* CreateSecondaryMotionControlRigAsset(const FString& LongPackageName);

/**
 * Builds a ControlRigDynamics rig from a secondary motion asset. Reads only the source-independent
 * model, so it serves every importer. The rig's graph and helper elements are replaced, which
 * also makes this the re-conversion path for a previously generated rig.
 *
 * Construction spawns one solver per nesting level, gravity direction and inertia, a kinematic
 * anchor and a particle chain per chain, colliders and confiners on Nulls placed at each collider
 * frame, and soft constraints for links. Forwards Solve steps the solvers level by level, each
 * followed by a node that restores the bone scales the solver's read-back drops.
 *
 * Returns false when the source is invalid or the rig does not compile.
 */
bool BuildSecondaryMotionControlRig(const UlilToonSecondaryMotionAsset& Source, UControlRigRuntimeAsset& Rig,
	FlilToonSecondaryMotionControlRigResult& OutResult);

/** Hash of the rig's graph (nodes, pin values, links) and hierarchy; any edit to the rig changes it. */
FString ComputeSecondaryMotionControlRigFingerprint(UControlRigRuntimeAsset& Rig);

/**
 * True when the rig changed since BuildSecondaryMotionControlRig last wrote it, or was never
 * written by it: re-converting would then discard someone's work.
 */
bool IsSecondaryMotionControlRigEdited(UControlRigRuntimeAsset& Rig);
