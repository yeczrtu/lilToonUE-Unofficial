#pragma once

#include "UnityPrefabParser.h"

#include <initializer_list>

static constexpr int32 MaxUnityPrefabRendererArraySize = 1000000;

bool ResolveUnityPrefabTransformToModelAttachment(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPackageFileEntry& Entry,
	const TArray<FUnityPrefabVariantData>& Variants,
	int64 TransformFileId,
	int64 ChildPrefabInstanceFileId,
	const TMap<int64, FUnityPrefabTransformData>& Transforms,
	FTransform& OutTransform,
	FUnityObjectRefLite& OutSourceObject,
	FString& OutInstanceIdentity);

// Root Animator of a ModelPrefab imported with a pre-fileIdsGeneration-2 .meta:
// Animator is class 95, and those .meta tables list it as 9500000 (classID x
// 100000). fileIdsGeneration 2 hashes "//RootNode/root/Animator" instead
// (measured on .meta files Unity 2022.3 writes).
constexpr int64 UnityImportedModelAnimatorComponentFileId = 9500000;

enum class EUnityPrefabRendererArrayOperationType : uint8
{
	ResizeMaterials,
	SetMaterial,
	ResizeBlendShapeWeights,
	SetBlendShapeWeight
};

struct FUnityPrefabRendererArrayOperation
{
	EUnityPrefabRendererArrayOperationType Type =
		EUnityPrefabRendererArrayOperationType::ResizeMaterials;
	int32 Order = 0;
	int32 IndexOrSize = 0;
	FUnityObjectRefLite Material;
	float Weight = 0.0f;
};

struct FUnityPrefabAliasOverrideState
{
	TOptional<FString> NameOverride;
	TOptional<bool> AnimatorRootMotionOverride;
	bool bHasActiveOverride = false;
	bool bActive = true;
	bool bHasRendererEnabledOverride = false;
	bool bRendererEnabled = true;
	TArray<FUnityPrefabRendererArrayOperation> RendererArrayOperations;
	FUnityPrefabTransformOverrideData TransformOverride;
	bool bHasAnimatorAvatarOverride = false;
	bool bHasAnimatorControllerOverride = false;
	FUnityObjectRefLite AnimatorController;
	FString AnimatorAvatarGuid;
	TArray<FUnityAnimatorDescriptorOverride> AnimatorDescriptorOverrides;
};

template <typename ValueType>
static ValueType* FindMutableUnityGuidValue(
	TMap<FString, ValueType>& Values,
	const FString& Guid)
{
	if (ValueType* Exact = Values.Find(Guid))
	{
		return Exact;
	}
	for (TPair<FString, ValueType>& Pair : Values)
	{
		if (Pair.Key.Equals(Guid, ESearchCase::IgnoreCase))
		{
			return &Pair.Value;
		}
	}
	return nullptr;
}

template <typename ValueType>
static const ValueType* FindUnityGuidValue(
	const TMap<FString, ValueType>& Values,
	const FString& Guid)
{
	if (const ValueType* Exact = Values.Find(Guid))
	{
		return Exact;
	}
	for (const TPair<FString, ValueType>& Pair : Values)
	{
		if (Pair.Key.Equals(Guid, ESearchCase::IgnoreCase))
		{
			return &Pair.Value;
		}
	}
	return nullptr;
}

int64 MakeUnityPrefabComposedFileId(int64 SourceFileId, int64 PrefabInstanceFileId);

FString MakeUnityPrefabTargetKey(const FString& Guid, int64 FileId);

FString MakeUnityPrefabTargetKey(const FUnityObjectRefLite& Ref);

void AddUnityPrefabTargetKey(TArray<FString>& Keys, const FString& Guid, int64 FileId);

FString MakeUnityPrefabInstanceSegment(const FString& OuterPrefabGuid, int64 PrefabInstanceFileId);

FString AppendUnityPrefabInstanceIdentity(
	const FString& InnerIdentity,
	const FString& OuterPrefabGuid,
	int64 PrefabInstanceFileId);

FQuat MakeUnityTransformQuat(const FVector4& Rotation);

FVector4 MakeUnityTransformQuatVector(const FQuat& Rotation);

FTransform MakeUnityTransform(const FVector& Position, const FVector4& Rotation, const FVector& Scale);

void StoreUnityTransform(const FTransform& Transform, FVector& OutPosition, FVector4& OutRotation, FVector& OutScale);

void SetUnityTransformOverrideComponent(
	FUnityPrefabTransformOverrideData& Override,
	int32 TransformGroup,
	int32 ComponentIndex,
	float Value);

void ApplyUnityPrefabMaterialOverride(FUnityPrefabRendererData& Renderer, int32 MaterialIndex, const FUnityObjectRefLite& MaterialRef);

bool IsUnityModelSourceGuidForPrefabSynthesis(const FlilToonUnityPackageImportContext& Context, const FString& SourceGuid);

bool BuildUnityPrefabRootTransformOverride(
	const FUnityPrefabVariantData& Variant,
	const FUnityPrefabRendererData& BaseRenderer,
	FUnityPrefabTransformOverrideData& OutOverride);

void ApplyUnityTransformOverride(
	const FUnityPrefabTransformOverrideData& Override,
	FVector& InOutPosition,
	FVector4& InOutRotation,
	FVector& InOutScale);

bool IsUnityTransformScaleInvertible(const FVector& Scale);

void ApplyUnityPrefabInstanceTransform(
	const FUnityPrefabVariantData& Variant,
	const FUnityPrefabRendererData& BaseRenderer,
	FUnityPrefabRendererData& VariantRenderer);

bool FindUnityModelPrefabRootTransformTarget(
	const FlilToonUnityPackageImportContext& Context,
	const FString& ModelGuid,
	int64& OutTransformFileId);

void BuildUnityPrefabObjectAliasGraph(FlilToonUnityPackageImportContext& Context);
void ApplyFinalUnityPrefabAliasStatesToRenderers(FlilToonUnityPackageImportContext& Context);
