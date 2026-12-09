#pragma once

#include "lilToonUnityPackageImporterInternal.h"
#include "UnityAnimationSequenceBuilder.h"
#include "UnityMaterialSlotResolver.h"
#include "lilToonSkeletalMeshComponent.h"
#include "lilToonStaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Blueprint.h"
#include "NiagaraComponent.h"
#include "lilToonUnityPackageImportData.h"

class FlilToonUnityPackageImporterPrefabComponentAccessor
{
public:
	static void SetImportedAdditionalMaterialDrawBindings(
		UlilToonSkeletalMeshComponent* Component,
		TArray<FlilToonAdditionalMaterialDrawBinding>&& Bindings)
	{
		if (Component)
		{
			Component->SetImportedAdditionalMaterialDrawBindings(
				MoveTemp(Bindings));
		}
	}

	static void SetImportedAdditionalMaterialDrawBindings(
		UlilToonStaticMeshComponent* Component,
		TArray<FlilToonAdditionalMaterialDrawBinding>&& Bindings)
	{
		if (Component)
		{
			Component->SetImportedAdditionalMaterialDrawBindings(
				MoveTemp(Bindings));
		}
	}
};

namespace UE::lilToon::UnityPackage::Private
{
void ApplyUnityPrefabTransformToPreviewComponent(
	USceneComponent* Component,
	const FUnityPrefabRendererData* RendererData,
	bool bApplyPrefabTransform,
	const FUnityPrefabRendererData* TransformOriginRenderer = nullptr);

void ApplyUnityPrefabAttachmentTransformToPreviewComponent(
	const FlilToonUnityPackageImportContext& Context,
	USceneComponent* Component,
	const FUnityPrefabRendererData* RendererData,
	FName AttachBoneName);

template <typename ValueType>
const ValueType* FindUnityGuidMapValue(
	const TMap<FString, ValueType>& ValuesByGuid,
	const FString& Guid)
{
	if (Guid.IsEmpty())
	{
		return nullptr;
	}
	if (const ValueType* Exact = ValuesByGuid.Find(Guid))
	{
		return Exact;
	}
	for (const TPair<FString, ValueType>& Pair : ValuesByGuid)
	{
		if (Pair.Key.Equals(Guid, ESearchCase::IgnoreCase))
		{
			return &Pair.Value;
		}
	}
	return nullptr;
}

bool HasSourceTypedStaticMeshProduct(
	const FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid);

bool TryBuildUnityPrefabSkeletalAttachmentTransform(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer,
	FTransform& OutTransform,
	FString& OutFailureReason);

/**
 * Maps Unity prefab (model) space onto the component space of SkeletalMesh,
 * from the imported model's top-level node basis when it is known.
 */
FUnityToUnrealLocalTransformMapping GetUnityParticlePrefabToComponentMapping(
	const FlilToonUnityPackageImportContext& Context,
	const USkeletalMesh* SkeletalMesh);

/** Emitter frame relative to the preview root component, with a scale of one. */
FTransform BuildUnityParticleRootRelativeTransform(
	const FUnityParticleSystemData& ParticleSystem,
	const FUnityPrefabRendererData* OriginRenderer,
	const FUnityToUnrealLocalTransformMapping& Mapping);

/**
 * Emitter frame relative to an Unreal bone found from a placement anchor, kept
 * at the anchor's Unity offset. TargetComponentTransform is the skeletal
 * component relative to the root.
 */
FTransform BuildUnityParticleBoneRelativeTransform(
	const FUnityParticleSystemData& ParticleSystem,
	const FUnityParticlePlacementAnchor& Anchor,
	const FUnityPrefabRendererData* OriginRenderer,
	const FUnityToUnrealLocalTransformMapping& Mapping,
	const FTransform& TargetComponentTransform,
	const FTransform& BoneComponentTransform);

/** Emitter frame below an imported-model bone resolved from PrefabAttachmentSourceObject. */
bool TryBuildUnityParticleSkeletalAttachmentTransform(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityParticleSystemData& ParticleSystem,
	FTransform& OutTransform,
	FString& OutFailureReason);

/** Emitter frame below the source-model bone that has the anchor's name, in that bone's exact local axes. */
bool TryBuildUnityParticleNamedBoneAttachmentTransform(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityParticleSystemData& ParticleSystem,
	const FUnityParticlePlacementAnchor& Anchor,
	const USkeletalMesh* SkeletalMesh,
	FTransform& OutTransform,
	FString& OutFailureReason);

FName ResolveUnityParticleAnchorBoneName(const USkeletalMesh* SkeletalMesh, const FUnityParticlePlacementAnchor& Anchor);

FTransform GetUnityReferenceBoneComponentTransform(const USkeletalMesh* SkeletalMesh, FName BoneName);

FName ResolveUnityModelAttachmentBoneNameExact(
	FlilToonUnityPackageImportContext& Context,
	const USkeletalMesh* TargetSkeletalMesh,
	const FUnityPrefabRendererData* TargetRenderer,
	const FUnityObjectRefLite& SourceObject);

FName ResolveUnityRendererAttachmentBoneNameLegacy(
	const FlilToonUnityPackageImportContext& Context,
	const USkeletalMesh* PrimarySkeletalMesh,
	const FUnityPrefabRendererData* PrimaryRenderer,
	const FUnityPrefabRendererData& Renderer);

FName ResolveUnityRendererAttachmentBoneNameExact(
	FlilToonUnityPackageImportContext& Context,
	const USkeletalMesh* TargetSkeletalMesh,
	const FUnityPrefabRendererData* TargetRenderer,
	const FUnityPrefabRendererData& AttachedRenderer);

FUnityPrefabRendererData* FindBestRenderer(FlilToonUnityPackageImportContext& Context);

FString GetRendererModelGuid(const FUnityPrefabRendererData& Renderer);

FString FindUniqueSkeletalMeshSourceGuid(
	const FlilToonUnityPackageImportContext& Context,
	const USkeletalMesh* SkeletalMesh);

bool IsPreviewSkeletalRenderer(const FUnityPrefabRendererData& Renderer);

bool HasSkeletalMeshSelectionIdentity(const FUnityPrefabRendererData& Renderer);

USkeletalMesh* FindBestSkeletalMesh(FlilToonUnityPackageImportContext& Context, const FUnityPrefabRendererData* Renderer);

TArray<USkeletalMesh*> GatherSkeletalMeshesForRenderer(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData* Renderer);

UStaticMesh* FindBestStaticMesh(FlilToonUnityPackageImportContext& Context, const FUnityPrefabRendererData* Renderer);

FUnityPrefabRendererData* FindPrimaryRendererForPrefab(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const TSet<const FUnityPrefabRendererData*>* EligibleRenderers = nullptr);

/** Blend-shape weights the active Unity renderers of a placement set, by UE morph target name. */
TMap<FName, float> ResolveInitialMorphDefaults(
	FlilToonUnityPackageImportContext& Context,
	USkeletalMesh* SkeletalMesh,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FUnityPrefabRendererData* PreferredRenderer,
	const FString& ReportLabel);

/** OutInitialBonePoses receives the bones the placement moved away from the mesh's reference pose. */
void ConfigurePreviewComponent(
	FlilToonUnityPackageImportContext& Context,
	UlilToonSkeletalMeshComponent* Component,
	USkeletalMesh* SkeletalMesh,
	const TArray<UMaterialInterface*>& Materials,
	bool bVisible,
	const FString& ReportLabel,
	TMap<FName, FTransform>& OutInitialBonePoses,
	const FUnityPrefabRendererData* RendererData = nullptr,
	bool bApplyPrefabTransform = false,
	const FUnityPrefabRendererData* TransformOriginRenderer = nullptr);

/**
 * Writes the default materials to every imported SkeletalMesh asset. Runs once
 * the slot topology is final, independently of preview Blueprint creation.
 */
void AssignCanonicalSkeletalMeshAssetMaterials(FlilToonUnityPackageImportContext& Context);

void ConfigurePreviewStaticComponent(
	FlilToonUnityPackageImportContext& Context,
	UlilToonStaticMeshComponent* Component,
	UStaticMesh* StaticMesh,
	const TArray<UMaterialInterface*>& Materials,
	bool bVisible,
	const FString& ReportLabel,
	const FUnityPrefabRendererData* RendererData = nullptr,
	bool bApplyPrefabTransform = false,
	const FUnityPrefabRendererData* TransformOriginRenderer = nullptr,
	bool bAssignMeshDefaults = true);

UNiagaraSystem* FindNiagaraSystemForUnityParticle(
	FlilToonUnityPackageImportContext& Context,
	const FUnityParticleSystemData& ParticleSystem);

/** Assigns the system and play state. Placement is chosen by the caller. */
void ConfigurePreviewNiagaraComponent(
	FlilToonUnityPackageImportContext& Context,
	UNiagaraComponent* Component,
	UNiagaraSystem* NiagaraSystem,
	const FUnityParticleSystemData& ParticleSystem,
	const FString& ReportLabel);

using FPreviewRendererInstanceIdentityMap = TMap<const FUnityPrefabRendererData*, FString>;

FPreviewRendererInstanceIdentityMap BuildPreviewRendererInstanceIdentities(
	const TArray<FUnityPrefabRendererData*>& Renderers,
	FlilToonUnityPackageImportContext* Context = nullptr);

TArray<FUnityPrefabRendererData*> GatherPreviewRenderersForInstance(
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FPreviewRendererInstanceIdentityMap& InstanceIdentities,
	const FUnityPrefabRendererData* InstanceRenderer);

TArray<FUnityPrefabRendererData*> GatherPreviewRenderersForInstance(
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FUnityPrefabRendererData* InstanceRenderer);

TArray<FUnityPrefabRendererData*> GatherPreviewSkeletalRenderersForInstance(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FPreviewRendererInstanceIdentityMap& InstanceIdentities,
	const FUnityPrefabRendererData* InstanceRenderer,
	USkeletalMesh* SkeletalMesh,
	bool* bOutHasCompleteRendererInventory = nullptr);

void AppendPreviewSkeletalMaterialSlotRequests(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	TArray<FUnitySkeletalPrefabMaterialSlotRequest>& OutRequests);

bool IsAnyPreviewSkeletalRendererVisible(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& InstanceRenderers,
	USkeletalMesh* SkeletalMesh,
	const FUnityPrefabRendererData* FallbackRenderer,
	bool bHasCompleteRendererInventory);

bool IsAnyPreviewStaticRendererVisible(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& InstanceRenderers,
	UStaticMesh* StaticMesh,
	const FUnityPrefabRendererData* FallbackRenderer);
}
