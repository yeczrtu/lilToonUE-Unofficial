#pragma once

#include "CoreMinimal.h"
#include "Rigs/RigHierarchyCache.h"
#include "Units/RigUnit.h"
#include "RigUnit_lilToonRestoreDynamicsScale.generated.h"

/**
 * Runs after Step Dynamics Solver. ControlRigDynamics writes a particle that has several child
 * particles (and repositions those children) with unit scale, which shrinks everything below it
 * when the armature carries a scale, as in FBX files that fold unit conversion into the bones.
 *
 * Every listed item keeps the rotation and position the solver gave it, and gets back the scale
 * of its parent times its reference-pose local scale. Items must be ordered parents first.
 */
USTRUCT(meta = (DisplayName = "Restore Scale After Dynamics", Category = "lilToon", Keywords = "Dynamics,Scale,Secondary Motion", NodeColor = "0, 0.364706, 1.0"))
struct LILTOONCONTROLRIG_API FRigUnit_lilToonRestoreDynamicsScale : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	virtual void Execute() override;

	/** Items the solver wrote with unit scale, parents before children. */
	UPROPERTY(meta = (Input))
	TArray<FRigElementKey> Items;

	UPROPERTY()
	TArray<FCachedRigElement> CachedItems;
};
