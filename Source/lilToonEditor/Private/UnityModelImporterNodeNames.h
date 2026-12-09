#pragma once

#include "CoreMinimal.h"

/**
 * ModelImporter .meta key nodeNameCollisionStrategy: how Unity makes FBX node names
 * unique before it builds the ModelPrefab hierarchy and hashes its object
 * fileIDs. Measured with Unity 2022.3.62f3.
 */
enum class EUnityNodeNameCollisionStrategy : uint8
{
	/** Serialized 0, and the upgrade default below serializedVersion 21202: one name set for the whole hierarchy. */
	WholeHierarchy,
	/** Serialized 1, the default for new imports: names are unique among siblings only. */
	Siblings,
	/** The .meta does not prove the strategy; only names both strategies agree on resolve. */
	Unknown,
};

/** One FBX scene node for ModelImporter naming. */
struct FUnityModelImporterNameNode
{
	/** Authored FBX name. Empty names are kept as-is and never take part in uniquing. */
	FString Name;
	/** Child indices in FBX Connections order, the order the FBX SDK enumerates them. */
	TArray<int32> Children;
	/** False when the file does not prove that order (uFBX order is used instead). */
	bool bChildOrderProven = true;
};

/**
 * Returns the GameObject name ModelImporter gives every node below
 * Nodes[RootIndex]; the scene root itself keeps its name and reserves none.
 * An unset entry means the name depends on an order or setting that is not
 * proven. Nodes that cannot be reached from the root are unset.
 */
TArray<TOptional<FString>> MakeUnityModelImporterNodeNames(
	TConstArrayView<FUnityModelImporterNameNode> Nodes,
	int32 RootIndex,
	EUnityNodeNameCollisionStrategy Strategy);
