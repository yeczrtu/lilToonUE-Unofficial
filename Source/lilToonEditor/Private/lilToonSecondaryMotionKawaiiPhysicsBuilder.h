#pragma once

#include "CoreMinimal.h"
#include "lilToonKawaiiPhysicsSchema.h"
#include "lilToonSecondaryMotionConversionCommon.h"

class UAnimBlueprint;
class UlilToonSecondaryMotionAsset;
struct FReferenceSkeleton;

struct FlilToonSecondaryMotionKawaiiPhysicsResult
{
	TArray<FlilToonSecondaryMotionConversionMessage> Messages;
	int32 Nodes = 0;
	int32 Chains = 0;
	/** Simulated skeleton bones; roots and tip dummies are not counted. */
	int32 Bones = 0;
	int32 Limits = 0;
	int32 BoneConstraints = 0;
};

struct FlilToonSecondaryMotionKawaiiPhysicsNodePlan
{
	FlilToonKawaiiPhysicsNodeSettings Settings;
	/** Source component and chain names, shown as the node's comment. */
	FString Comment;
};

/**
 * One KawaiiPhysics node per source component and nesting level, in evaluation order: nodes of
 * nested chains come after the chains they hang from, so that they follow those chains' simulated
 * pose. Reads only the source-independent model; KawaiiPhysics itself is not needed.
 *
 * Restoring springs and air damping become per-step stiffness and damping with the same free
 * motion (poles); per-bone values become curves keyed at KawaiiPhysics' length rates from the
 * root, so that every simulated bone gets its own value.
 */
TArray<FlilToonSecondaryMotionKawaiiPhysicsNodePlan> PlanSecondaryMotionKawaiiPhysicsNodes(const UlilToonSecondaryMotionAsset& Source,
	const FReferenceSkeleton& RefSkeleton, FlilToonSecondaryMotionKawaiiPhysicsResult& OutResult);

/**
 * Replaces the AnimGraph of a post-process AnimBP with Input Pose -> KawaiiPhysics nodes -> Output
 * Pose, compiles it, tags it as generated and records its fingerprint. Returns false when
 * KawaiiPhysics is unavailable, the source is invalid, nothing could be converted or the AnimBP
 * does not compile.
 */
bool BuildSecondaryMotionKawaiiPhysicsBlueprint(const UlilToonSecondaryMotionAsset& Source, UAnimBlueprint& Blueprint,
	FlilToonSecondaryMotionKawaiiPhysicsResult& OutResult);

/** Name for generated KawaiiPhysics assets: <Prefab>_SecondaryMotion[_<Skeleton>] becomes <Prefab>_KawaiiPhysics[_<Skeleton>]. */
FString GetSecondaryMotionKawaiiPhysicsName(const FString& SecondaryMotionName);

/** Hash of the AnimGraph's nodes, KawaiiPhysics settings, pin values and links; node positions and comments are left out. */
FString ComputeSecondaryMotionKawaiiPhysicsFingerprint(const UAnimBlueprint& Blueprint);

/** True when the AnimBP changed since BuildSecondaryMotionKawaiiPhysicsBlueprint last wrote it, or was never written by it. */
bool IsSecondaryMotionKawaiiPhysicsEdited(const UAnimBlueprint& Blueprint);
