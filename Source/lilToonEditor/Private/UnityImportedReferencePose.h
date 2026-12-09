#pragma once

#include "CoreMinimal.h"
#include "UnityPackageImportContext.h"

class USkeletalMesh;

struct FUnitySerializedSkinBoneBinding
{
	const FUnityPrefabObjectAliasData* Source = nullptr;
	const FUnityPrefabObjectAliasData* Placed = nullptr;
};

/**
 * Exact renderer mesh reference and complete skin hierarchy, also for unpacked Prefabs.
 * bSkipUnmatchedPaths keeps the Transforms that do match instead of failing as a whole;
 * OutFailure then names the first Transform that was skipped.
 */
TArray<FUnitySerializedSkinBoneBinding> ResolveUnitySerializedSkinBones(
	const FlilToonUnityPackageImportContext& Context, const FUnityPrefabRendererData& Renderer, FString& OutFailure,
	bool bSkipUnmatchedPaths = false);

/** Transport an authored Unity local pose through the same FBX basis used for Prefab overrides. */
bool ConvertUnityAnimatedBoneLocalTransform(
	const FUnityModelSourceTransformData& Source,
	const FUnityImportedBoneIdentityBinding& Binding,
	bool bBakeAxisConversion,
	double ImportedNodeUnitsToCentimeters,
	const FTransform& UnityLocalPose,
	FTransform& OutPose);

/**
 * Resolves a canonical ModelImporter joint through the exact mapping captured
 * while UE 5.8's translated Interchange scene graph still exists. No name
 * fallback is permitted.
 */
FName ResolveUnityImportedBoneNameBySourceIdentity(
	FlilToonUnityPackageImportContext& Context,
	const USkeletalMesh* SkeletalMesh,
	const FString& SourceGuid,
	const FUnityModelSourceTransformData& SourceTransform);

/**
 * Bone-local transforms of the bones a Prefab placement moved away from the imported
 * model, in the mesh's reference-pose space. Unresolved overrides are reported and skipped.
 */
TMap<FName, FTransform> ResolveUnityImportedReferencePoseOverrides(
	FlilToonUnityPackageImportContext& Context,
	USkeletalMesh* SkeletalMesh,
	const FUnityPrefabRendererData* RendererData,
	const FString& ReportLabel);
