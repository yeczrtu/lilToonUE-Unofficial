#pragma once

#include "CoreMinimal.h"
#include "UnityPackageImportContext.h"

FString MakeUnityPrefabTargetKey(const FString& Guid, int64 FileId);
FString MakeUnityPrefabTargetKey(const FUnityObjectRefLite& Ref);
void AddUnityPrefabTargetKey(TArray<FString>& Keys, const FString& Guid, int64 FileId);
bool FindUnityModelPrefabRootTransformTarget(
	const FlilToonUnityPackageImportContext& Context,
	const FString& ModelGuid,
	int64& OutTransformFileId);
void ParseUnityPrefab(FlilToonUnityPackageImportContext& Context, FUnityPackageFileEntry& Entry);
void SynthesizeUnityModelPrefabRenderers(FlilToonUnityPackageImportContext& Context);
/**
 * Adds a Renderer row for each ModelPrefab node Renderer whose final m_Mesh
 * names another mesh. The placed model's component no longer draws the node's
 * own geometry; this row draws the named mesh with the node's m_Materials.
 */
void SynthesizeUnityModelRendererMeshOverrides(FlilToonUnityPackageImportContext& Context);
void ExpandPrefabVariants(FlilToonUnityPackageImportContext& Context);
