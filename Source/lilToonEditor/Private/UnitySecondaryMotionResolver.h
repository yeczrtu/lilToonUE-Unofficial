#pragma once

#include "lilToonSecondaryMotion.h"
#include "lilToonUnityPackageImportData.h"
#include "UnityPackageImportContext.h"

class USkeletalMesh;
class USkeleton;

/** Secondary motion of one prefab or Scene bound to one skeleton, before any asset exists. */
struct FUnitySecondaryMotionPlan
{
	/** Prefab or Scene that holds the components. */
	FString PrefabGuid;
	FString PrefabPath;
	USkeleton* Skeleton = nullptr;
	/** Skinned meshes of the source that use Skeleton. */
	TArray<USkeletalMesh*> Meshes;
	TArray<FlilToonSecondaryMotionSource> Sources;
	TArray<FlilToonSecondaryMotionChain> Chains;
	TArray<FlilToonSecondaryMotionCollider> Colliders;
	TArray<FlilToonSecondaryMotionLink> Links;
	TArray<FlilToonSecondaryMotionUnsupported> Unsupported;
	/** Components that were found but produced no chain or collider. */
	int32 SkippedComponents = 0;
};

struct FUnitySecondaryMotionMessage
{
	ElilToonUnityPackageDiagnosticSeverity Severity = ElilToonUnityPackageDiagnosticSeverity::Info;
	FString Code;
	FString Message;
	FString UnityGuid;
	FString UnityPath;
};

/**
 * Resolves the composed secondary motion components of every prefab and Scene with skinned
 * renderers into skeleton bones and UE bone-relative geometry. Runs after the FBX stage and has
 * no side effects; diagnostics are returned for the caller to commit.
 */
void BuildUnitySecondaryMotionPlans(FlilToonUnityPackageImportContext& Context,
	TArray<FUnitySecondaryMotionPlan>& OutPlans, TArray<FUnitySecondaryMotionMessage>& OutMessages);
