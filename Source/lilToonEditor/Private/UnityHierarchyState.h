#pragma once

#include "UnityPrefabTypes.h"

struct FlilToonUnityPackageImportContext;

void CaptureUnityHierarchyReferences(FUnityPrefabObjectAliasData& Object, const FString& Block);
void CaptureUnityPrefabStructuralOverrides(FUnityPrefabVariantData& Variant, const FString& Block);
void ApplyUnityPrefabStructuralOverrides(const FUnityPrefabVariantData& Variant,
	const TArray<FUnityPrefabObjectAliasData>& Sources, int32 SourceIndex, FUnityPrefabObjectAliasData& Alias);
void RemapUnityHierarchyReferences(FUnityPrefabObjectAliasData& Alias, const FString& SourceGuid,
	const FString& DestinationGuid, const TMap<int64, int64>& LocalIds);
void FinalizeUnityHierarchyState(FlilToonUnityPackageImportContext& Context);
void ApplyUnityHierarchyStateToRenderers(FlilToonUnityPackageImportContext& Context);

FString UnityHierarchyObjectKey(const FString& AssetGuid, const FUnityObjectRefLite& Object, const FString& Instance);
