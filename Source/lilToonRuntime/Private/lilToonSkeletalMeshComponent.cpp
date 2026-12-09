#include "lilToonSkeletalMeshComponent.h"
#include "lilToonPlatformSupport.h"
#include "Engine/PointLight.h"
#include "lilToonSkeletalMeshComponentInternal.h"

#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "PSOPrecache.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RenderingThread.h"
#include "SkeletalRenderPublic.h"
#include "lilToonCompiledMaterial.h"
#include "lilToonAdditionalMaterialDrawBindingInternal.h"
#include "lilToonComponentBounds.h"
#include "lilToonDynamicMaterial.h"
#include "lilToonMaterialInstance.h"
#include "lilToonPreviewSupport.h"
#include "lilToonAudioLinkMaterialBindings.h"
#include "lilToonPSOPrecacheState.h"
#include "lilToonRendererSettings.h"
#include "lilToonSkeletalMeshSceneProxy.h"

DEFINE_LOG_CATEGORY(LoglilToonSkeletalMeshComponent);

namespace
{
constexpr float PreviewLightingUpdateIntervalSeconds = 0.1f;

}

UlilToonSkeletalMeshComponent::UlilToonSkeletalMeshComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
	PrimaryComponentTick.TickInterval = 0.0f;
	bTickInEditor = true;

	// Resolve the world-specific policy on registration, not while constructing
	// UObject defaults (which must not access the renderer settings CDO).
	bRenderInMainPass = true;
	bRenderInDepthPass = false;
}

bool UlilToonSkeletalMeshComponent::UsesDedicatedlilToonRenderer() const
{
	if (RenderPath != ElilToonRenderPath::DedicatedReference ||
		!lilToon::Platform::SupportsDedicatedRendering(GetWorld()))
	{
		return false;
	}
#if WITH_EDITOR
	const UWorld* World = GetWorld();
	if (!IsTemplate() && World && World->WorldType == EWorldType::EditorPreview)
	{
		return !GetDefault<UlilToonRendererSettings>()->bUseUEStandardMaterialsInEditorPreviews;
	}
#endif
	return true;
}

FString UlilToonSkeletalMeshComponent::GetRenderPathFallbackReason() const
{
	if (RenderPath != ElilToonRenderPath::DedicatedReference)
	{
		return TEXT("UE Standard was explicitly selected.");
	}
	if (!lilToon::Platform::SupportsDedicatedRendering(GetWorld()))
	{
		return TEXT("The active shader platform is below SM5; using the mobile UE Standard subset.");
	}
	if (!UsesDedicatedlilToonRenderer())
	{
		return TEXT("UE Standard is selected by the editor preview preference.");
	}
	if (const FSkeletalMeshObject* Object = GetMeshObject(); Object && Object->IsNaniteMesh())
	{
		return TEXT("Nanite uses the UE Standard material path.");
	}
	for (int32 Index = 0; Index < GetNumMaterials(); ++Index)
	{
		if (!Cast<UlilToonMaterialInstance>(GetMaterial(Index)))
		{
			return TEXT("A base material is not a direct lilToon material instance.");
		}
	}
	for (int32 Index = 0; Index < AdditionalMaterialDrawBindings.Num(); ++Index)
	{
		// Only materials the scene proxy draws can require the UE Standard path.
		if (GetAdditionalMaterialBindingStatus(Index) != ElilToonAdditionalMaterialBindingStatus::Resolved ||
			!IsAdditionalMaterialBindingVisible(Index)) continue;
		for (UMaterialInterface* Material : lilToon::AdditionalMaterialDraw::Internal::GetEffectiveMaterials(AdditionalMaterialDrawBindings[Index]))
		{
			// A null additional material is not drawn.
			if (Material && !Cast<UlilToonMaterialInstance>(Material))
			{
				return TEXT("An additional material is not a direct lilToon material instance.");
			}
		}
	}
	return FString();
}

ElilToonRenderPath UlilToonSkeletalMeshComponent::GetEffectiveRenderPath() const
{
	return GetRenderPathFallbackReason().IsEmpty()
		? ElilToonRenderPath::DedicatedReference : ElilToonRenderPath::UEStandardFallback;
}

int32 UlilToonSkeletalMeshComponent::FindAdditionalMaterialBinding(const FName MaterialSlotName) const
{
	return lilToon::AdditionalMaterialDraw::Internal::FindBinding(AdditionalMaterialDrawBindings, MaterialSlotName);
}

ElilToonAdditionalMaterialBindingStatus
UlilToonSkeletalMeshComponent::GetAdditionalMaterialBindingStatus(
	const int32 BindingIndex) const
{
	return AdditionalMaterialDrawBindings.IsValidIndex(BindingIndex)
		? lilToon::AdditionalMaterialDraw::Internal::Validate(
			AdditionalMaterialDrawBindings[BindingIndex],
			GetSkeletalMeshAsset())
		: ElilToonAdditionalMaterialBindingStatus::Unresolved;
}

TArray<FlilToonAdditionalMaterialDrawBindingInfo>
UlilToonSkeletalMeshComponent::GetAdditionalMaterialDrawBindings() const
{
	TArray<FlilToonAdditionalMaterialDrawBindingInfo> Result;
	Result.Reserve(AdditionalMaterialDrawBindings.Num());
	for (int32 Index = 0; Index < AdditionalMaterialDrawBindings.Num(); ++Index)
	{
		FlilToonAdditionalMaterialDrawBindingInfo& Info = Result.Add_GetRef(
			lilToon::AdditionalMaterialDraw::Internal::MakeInfo(
				AdditionalMaterialDrawBindings[Index],
				GetAdditionalMaterialBindingStatus(Index)));
		Info.bVisible = IsAdditionalMaterialBindingVisible(Index);
	}
	return Result;
}

bool UlilToonSkeletalMeshComponent::IsAdditionalMaterialBindingVisible(const int32 BindingIndex) const
{
	if (!AdditionalMaterialDrawBindings.IsValidIndex(BindingIndex))
	{
		return false;
	}
	const FlilToonAdditionalMaterialDrawBinding& Binding = AdditionalMaterialDrawBindings[BindingIndex];
	if (const bool* StateVisibility = AdditionalMaterialStateVisibility.Find(Binding.TargetMaterialSlotIndex))
	{
		return *StateVisibility;
	}
	return lilToon::AdditionalMaterialDraw::Internal::IsVisible(Binding);
}

bool UlilToonSkeletalMeshComponent::HasAdditionalMaterialBindingForSlot(const int32 MaterialSlotIndex) const
{
	return MaterialSlotIndex != INDEX_NONE &&
		AdditionalMaterialDrawBindings.ContainsByPredicate(
			[MaterialSlotIndex](const FlilToonAdditionalMaterialDrawBinding& Binding)
			{
				return Binding.TargetMaterialSlotIndex == MaterialSlotIndex;
			});
}

TOptional<bool> UlilToonSkeletalMeshComponent::GetAdditionalMaterialStateVisibility(
	const int32 MaterialSlotIndex) const
{
	const bool* StateVisibility = AdditionalMaterialStateVisibility.Find(MaterialSlotIndex);
	return StateVisibility ? TOptional<bool>(*StateVisibility) : TOptional<bool>();
}

void UlilToonSkeletalMeshComponent::SetAdditionalMaterialStateVisibility(
	const int32 MaterialSlotIndex,
	const TOptional<bool> Visibility)
{
	check(IsInGameThread());
	if (GetAdditionalMaterialStateVisibility(MaterialSlotIndex) == Visibility)
	{
		return;
	}
	TArray<bool, TInlineAllocator<4>> WasVisible;
	for (int32 Index = 0; Index < AdditionalMaterialDrawBindings.Num(); ++Index)
	{
		WasVisible.Add(IsAdditionalMaterialBindingVisible(Index));
	}
	if (Visibility.IsSet())
	{
		AdditionalMaterialStateVisibility.Add(MaterialSlotIndex, Visibility.GetValue());
	}
	else
	{
		AdditionalMaterialStateVisibility.Remove(MaterialSlotIndex);
	}
	for (int32 Index = 0; Index < AdditionalMaterialDrawBindings.Num(); ++Index)
	{
		if (WasVisible[Index] != IsAdditionalMaterialBindingVisible(Index))
		{
			HandleAdditionalMaterialVisibilityChanged();
			return;
		}
	}
}

bool UlilToonSkeletalMeshComponent::SetAdditionalMaterialsVisibleForSlot(
	const FName MaterialSlotName,
	const bool bNewVisibility)
{
	const int32 BindingIndex = FindAdditionalMaterialBinding(MaterialSlotName);
	if (!AdditionalMaterialDrawBindings.IsValidIndex(BindingIndex))
	{
		return false;
	}
	FlilToonAdditionalMaterialDrawBinding& Binding = AdditionalMaterialDrawBindings[BindingIndex];
	// An explicit value takes effect at once, also over the Unity State of the Renderer.
	const bool bWasVisible = IsAdditionalMaterialBindingVisible(BindingIndex);
	AdditionalMaterialStateVisibility.Remove(Binding.TargetMaterialSlotIndex);
	if (Binding.bHasVisibilityOverride && Binding.bVisibleOverride == bNewVisibility)
	{
		if (bWasVisible != bNewVisibility)
		{
			HandleAdditionalMaterialVisibilityChanged();
		}
		return true;
	}
	Modify();
	lilToon::AdditionalMaterialDraw::Internal::SetVisibilityOverride(Binding, bNewVisibility);
	HandleAdditionalMaterialBindingsChanged();
	return true;
}

bool UlilToonSkeletalMeshComponent::SetAdditionalMaterialsForSlot(
	const FName MaterialSlotName,
	const TArray<UMaterialInterface*>& InMaterials)
{
	int32 BindingIndex = FindAdditionalMaterialBinding(MaterialSlotName);
	if (BindingIndex == INDEX_NONE)
	{
		FlilToonAdditionalMaterialDrawBinding Binding;
		if (!lilToon::AdditionalMaterialDraw::Internal::CaptureManualProof(
				GetSkeletalMeshAsset(), MaterialSlotName, Binding))
		{
			return false;
		}
		Modify();
		BindingIndex = AdditionalMaterialDrawBindings.Add(MoveTemp(Binding));
	}
	else
	{
		Modify();
		if (GetAdditionalMaterialBindingStatus(BindingIndex) !=
			ElilToonAdditionalMaterialBindingStatus::Resolved &&
			!RebindAdditionalMaterialSlot(MaterialSlotName))
		{
			return false;
		}
	}

	FlilToonAdditionalMaterialDrawBinding& Binding =
		AdditionalMaterialDrawBindings[BindingIndex];
	lilToon::AdditionalMaterialDraw::Internal::SetOverrideMaterials(Binding, InMaterials);
	HandleAdditionalMaterialBindingsChanged();
	return true;
}

bool UlilToonSkeletalMeshComponent::ClearAdditionalMaterialsForSlot(
	const FName MaterialSlotName)
{
	return SetAdditionalMaterialsForSlot(MaterialSlotName, {});
}

bool UlilToonSkeletalMeshComponent::MoveAdditionalMaterialBinding(
	const FName MaterialSlotName,
	const int32 FromIndex,
	const int32 ToIndex)
{
	const int32 BindingIndex = FindAdditionalMaterialBinding(MaterialSlotName);
	if (!AdditionalMaterialDrawBindings.IsValidIndex(BindingIndex))
	{
		return false;
	}
	FlilToonAdditionalMaterialDrawBinding& Binding =
		AdditionalMaterialDrawBindings[BindingIndex];
	if (!lilToon::AdditionalMaterialDraw::Internal::CanMoveMaterial(Binding, FromIndex, ToIndex))
	{
		return false;
	}
	Modify();
	lilToon::AdditionalMaterialDraw::Internal::MoveMaterial(Binding, FromIndex, ToIndex);
	HandleAdditionalMaterialBindingsChanged();
	return true;
}

bool UlilToonSkeletalMeshComponent::ResetAdditionalMaterialsForSlotToImported(
	const FName MaterialSlotName)
{
	const int32 BindingIndex = FindAdditionalMaterialBinding(MaterialSlotName);
	if (!AdditionalMaterialDrawBindings.IsValidIndex(BindingIndex) ||
		AdditionalMaterialDrawBindings[BindingIndex].Source !=
			ElilToonAdditionalMaterialBindingSource::UnityImport)
	{
		return false;
	}
	Modify();
	AdditionalMaterialDrawBindings[BindingIndex].OverrideMaterials.Reset();
	AdditionalMaterialDrawBindings[BindingIndex].bHasUEOverride = false;
	lilToon::AdditionalMaterialDraw::Internal::ClearVisibilityOverride(
		AdditionalMaterialDrawBindings[BindingIndex]);
	HandleAdditionalMaterialBindingsChanged();
	return true;
}

void UlilToonSkeletalMeshComponent::ResetAllAdditionalMaterialsToImported()
{
	bool bChanged = false;
	for (FlilToonAdditionalMaterialDrawBinding& Binding : AdditionalMaterialDrawBindings)
	{
		if (Binding.Source == ElilToonAdditionalMaterialBindingSource::UnityImport &&
			(Binding.bHasUEOverride || Binding.bHasVisibilityOverride))
		{
			if (!bChanged)
			{
				Modify();
			}
			Binding.OverrideMaterials.Reset();
			Binding.bHasUEOverride = false;
			lilToon::AdditionalMaterialDraw::Internal::ClearVisibilityOverride(Binding);
			bChanged = true;
		}
	}
	if (bChanged)
	{
		HandleAdditionalMaterialBindingsChanged();
	}
}

bool UlilToonSkeletalMeshComponent::SetKeepUEOverrideOnReimport(
	const FName MaterialSlotName,
	const bool bKeep)
{
	const int32 BindingIndex = FindAdditionalMaterialBinding(MaterialSlotName);
	if (!AdditionalMaterialDrawBindings.IsValidIndex(BindingIndex) ||
		AdditionalMaterialDrawBindings[BindingIndex].Source !=
			ElilToonAdditionalMaterialBindingSource::UnityImport)
	{
		return false;
	}
	if (AdditionalMaterialDrawBindings[BindingIndex].bKeepUEOverrideOnReimport != bKeep)
	{
		Modify();
		AdditionalMaterialDrawBindings[BindingIndex].bKeepUEOverrideOnReimport = bKeep;
		HandleAdditionalMaterialBindingsChanged();
	}
	return true;
}

bool UlilToonSkeletalMeshComponent::RebindAdditionalMaterialSlot(
	const FName MaterialSlotName)
{
	const int32 BindingIndex = FindAdditionalMaterialBinding(MaterialSlotName);
	if (!AdditionalMaterialDrawBindings.IsValidIndex(BindingIndex))
	{
		return false;
	}
	FlilToonAdditionalMaterialDrawBinding Proof;
	if (!lilToon::AdditionalMaterialDraw::Internal::CaptureManualProof(
			GetSkeletalMeshAsset(), MaterialSlotName, Proof))
	{
		return false;
	}
	FlilToonAdditionalMaterialDrawBinding& Binding =
		AdditionalMaterialDrawBindings[BindingIndex];
	if (Binding.Source == ElilToonAdditionalMaterialBindingSource::UnityImport &&
		!lilToon::AdditionalMaterialDraw::Internal::
			IsUnambiguousImportedRebindProof(Proof))
	{
		return false;
	}
	Modify();
	lilToon::AdditionalMaterialDraw::Internal::ApplyRebindProof(Binding, MoveTemp(Proof));
	HandleAdditionalMaterialBindingsChanged();
	return true;
}

bool UlilToonSkeletalMeshComponent::HasRenderableAdditionalMaterialDraws() const
{
	if (!lilToon::Platform::SupportsDedicatedRendering(GetWorld()))
	{
		return false;
	}
	for (int32 BindingIndex = 0;
		 BindingIndex < AdditionalMaterialDrawBindings.Num();
		 ++BindingIndex)
	{
		if (GetAdditionalMaterialBindingStatus(BindingIndex) ==
				ElilToonAdditionalMaterialBindingStatus::Resolved &&
			!lilToon::AdditionalMaterialDraw::Internal::GetEffectiveMaterials(
				AdditionalMaterialDrawBindings[BindingIndex]).IsEmpty())
		{
			return true;
		}
	}
	return false;
}

UMaterialInterface* UlilToonSkeletalMeshComponent::GetAdditionalMaterialForRendering(
	const int32 BindingIndex,
	const int32 MaterialIndex) const
{
	if (!AdditionalMaterialDrawBindings.IsValidIndex(BindingIndex))
	{
		return nullptr;
	}
	const TArray<TObjectPtr<UMaterialInterface>>& Materials =
		lilToon::AdditionalMaterialDraw::Internal::GetEffectiveMaterials(
			AdditionalMaterialDrawBindings[BindingIndex]);
	return Materials.IsValidIndex(MaterialIndex)
		? Materials[MaterialIndex].Get()
		: nullptr;
}

bool UlilToonSkeletalMeshComponent::RequiresClassicRasterProxy() const
{
	if (!lilToon::Platform::SupportsDedicatedRendering(GetWorld()))
	{
		return false;
	}
	for (int32 MaterialIndex = 0; MaterialIndex < GetNumMaterials(); ++MaterialIndex)
	{
		const TSharedPtr<const FlilToonCompiledMaterialSnapshot, ESPMode::ThreadSafe> Snapshot =
			GetCompiledMaterialSnapshotForSlot(MaterialIndex);
		if (Snapshot && Snapshot->GetDescriptor().bUsesFur)
		{
			return true;
		}
	}
	for (int32 BindingIndex = 0;
		 BindingIndex < AdditionalMaterialDrawBindings.Num();
		 ++BindingIndex)
	{
		if (GetAdditionalMaterialBindingStatus(BindingIndex) !=
			ElilToonAdditionalMaterialBindingStatus::Resolved)
		{
			continue;
		}
		for (UMaterialInterface* Material :
			 lilToon::AdditionalMaterialDraw::Internal::GetEffectiveMaterials(
				 AdditionalMaterialDrawBindings[BindingIndex]))
		{
			const UlilToonMaterialInstance* lilToonMaterial =
				UlilToonMaterialInstance::FindlilToonMaterial(Material);
			if (lilToonMaterial &&
				lilToonMaterial->GetCompiledMaterialSnapshot()->GetDescriptor().bUsesFur)
			{
				return true;
			}
		}
	}
	return HasRenderableAdditionalMaterialDraws();
}

void UlilToonSkeletalMeshComponent::RefreshClassicRasterProxyOverride()
{
	const bool bNeedsClassicProxy = RequiresClassicRasterProxy();
	if (bNeedsClassicProxy)
	{
		if (!bClassicRasterForcedNaniteDisabled)
		{
			bForceDisableNaniteBeforeClassicRaster = IsForceDisableNanite();
			bClassicRasterForcedNaniteDisabled = true;
		}
		if (!IsForceDisableNanite())
		{
			SetForceDisableNanite(true);
		}
	}
	else if (bClassicRasterForcedNaniteDisabled)
	{
		SetForceDisableNanite(bForceDisableNaniteBeforeClassicRaster);
		bClassicRasterForcedNaniteDisabled = false;
		bForceDisableNaniteBeforeClassicRaster = false;
	}
}

void UlilToonSkeletalMeshComponent::HandleAdditionalMaterialBindingsChanged()
{
	RefreshClassicRasterProxyOverride();
	InvalidateMaterialBoundsExpansion();
	UpdateBounds();
	MarkRenderTransformDirty();
	// Like UMeshComponent::SetMaterial: request the PSOs of the materials now drawn.
	PrecachePSOs();
	MarkRenderStateDirty();
	MarkPackageDirty();
}

void UlilToonSkeletalMeshComponent::HandleAdditionalMaterialVisibilityChanged()
{
	// The classic raster proxy, bounds, relevance and used materials count hidden
	// bindings too, so a visibility change never flips Nanite or the proxy class.
	// The render path and the dedicated PSO requests count only drawn bindings.
	PrecachePSOs();
	MarkRenderStateDirty();
}

#if WITH_EDITOR
void UlilToonSkeletalMeshComponent::SetImportedAdditionalMaterialDrawBindings(
	TArray<FlilToonAdditionalMaterialDrawBinding>&& InBindings)
{
	Modify();
	lilToon::AdditionalMaterialDraw::Internal::MergeImportedBindings(AdditionalMaterialDrawBindings, MoveTemp(InBindings));
	HandleAdditionalMaterialBindingsChanged();
}

#endif

void UlilToonSkeletalMeshComponent::SetRenderPath(const ElilToonRenderPath InRenderPath)
{
	const bool bChanged = RenderPath != InRenderPath;
	RenderPath = InRenderPath;
	if (!bChanged)
	{
		return;
	}

	ApplylilToonMainPassPolicy();
	RefreshlilToonPreviewMaterials();
	SynchronizeSceneProxyMaterials();
	UpdatePreviewLightingFromScene(true);
	MarkRenderStateDirty();
}

void UlilToonSkeletalMeshComponent::SetCastlilToonSceneShadow(const bool bInCastSceneShadow)
{
	if (bCastlilToonSceneShadow != bInCastSceneShadow)
	{
		bCastlilToonSceneShadow = bInCastSceneShadow;
		MarkRenderStateDirty();
	}
}

void UlilToonSkeletalMeshComponent::SetGemVertexLights(const TArray<APointLight*>& Lights)
{
	GemVertexLights.Reset();
	for (APointLight* Light : Lights)
	{
		if (GemVertexLights.Num() == 4) break;
		GemVertexLights.Add(Light);
	}
	MarkRenderStateDirty();
}

void UlilToonSkeletalMeshComponent::SetReceivelilToonSceneShadow(const bool bInReceiveSceneShadow)
{
	if (bReceivelilToonSceneShadow != bInReceiveSceneShadow)
	{
		bReceivelilToonSceneShadow = bInReceiveSceneShadow;
		MarkRenderStateDirty();
	}
}

void UlilToonSkeletalMeshComponent::SetSyncPreviewLightingFromScene(const bool bInSyncFromScene)
{
	if (bSyncPreviewLightingFromScene == bInSyncFromScene)
	{
		return;
	}

	bSyncPreviewLightingFromScene = bInSyncFromScene;
	UpdatePreviewLightingFromScene(true);
}

void UlilToonSkeletalMeshComponent::SetPreviewMainLightIntensityScale(const float InIntensityScale)
{
	const float ClampedScale = FMath::Max(InIntensityScale, 0.0f);
	if (FMath::IsNearlyEqual(PreviewMainLightIntensityScale, ClampedScale))
	{
		return;
	}

	PreviewMainLightIntensityScale = ClampedScale;
	UpdatePreviewLightingFromScene(true);
}

void UlilToonSkeletalMeshComponent::TickComponent(
	float DeltaTime,
	ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	if (!UsesDedicatedlilToonRenderer() && bSyncPreviewLightingFromScene)
	{
		PreviewLightingUpdateAccumulator += FMath::Max(DeltaTime, 0.0f);
		if (PreviewLightingUpdateAccumulator >= PreviewLightingUpdateIntervalSeconds)
		{
			PreviewLightingUpdateAccumulator = FMath::Fmod(
				PreviewLightingUpdateAccumulator,
				PreviewLightingUpdateIntervalSeconds);
			UpdatePreviewLightingFromScene(false);
		}
	}
	else
	{
		PreviewLightingUpdateAccumulator = 0.0f;
	}
}

void UlilToonSkeletalMeshComponent::SetSkeletalMesh(
	USkeletalMesh* NewMesh,
	const bool bReinitPose)
{
	Super::SetSkeletalMesh(NewMesh, bReinitPose);
	RefreshClassicRasterProxyOverride();
}

void UlilToonSkeletalMeshComponent::SetSkinnedAssetAndUpdate(USkinnedAsset* NewMesh, const bool bReinitPose)
{
	const bool bAssetChanged = GetSkinnedAsset() != NewMesh;
	if (bAssetChanged)
	{
		RestorelilToonPreviewSourceMaterials();
		for (UlilToonDynamicMaterial* Override : DynamicMaterialOverrides)
		{
			UnbindDynamicMaterialOverride(Override);
		}
		DynamicMaterialOverrides.Reset();
		for (UMaterialInterface* Material : SceneProxyMaterials)
		{
			UlilToonAudioLinkMaterialBindings::Unregister(this, Cast<UMaterialInstanceDynamic>(Material));
		}
		SceneProxyMaterials.Reset();
		SceneMaterialStateSignatures.Reset();
		SceneMaterialDefinitions.Reset();
		InvalidateMaterialBoundsExpansion();
	}

	// UE 5.8's USkeletalMeshComponent::SetSkinnedAssetAndUpdate() dispatches to
	// the virtual SetSkeletalMesh(). Calling it here would enter our override and
	// refresh the classic raster proxy once there and a second time below.
	Super::SetSkeletalMesh(Cast<USkeletalMesh>(NewMesh), bReinitPose);

	if (bAssetChanged)
	{
		RefreshlilToonPreviewMaterials();
		UpdatePreviewLightingFromScene(true);
		SynchronizeSceneProxyMaterials();
		RefreshClassicRasterProxyOverride();
	}
}

void UlilToonSkeletalMeshComponent::Serialize(FArchive& Ar)
{
	// The save dependency harvester must see the same authored material as the
	// final writer. Preview MIDs and their source bookkeeping are transient.
	if (Ar.IsSaving())
	{
		const auto PreviewOverrides = OverrideMaterials;
		for (int32 Index = 0; Index < OverrideMaterials.Num(); ++Index)
		{
			if (lilToonPreviewMaterialInstances.IsValidIndex(Index) && lilToonPreviewMaterialInstances[Index] &&
				OverrideMaterials[Index] == lilToonPreviewMaterialInstances[Index] && lilToonPreviewSourceMaterials.IsValidIndex(Index))
			{
				OverrideMaterials[Index] = lilToonPreviewSourceMaterials[Index];
			}
		}
		Super::Serialize(Ar);
		OverrideMaterials = PreviewOverrides;
		return;
	}
	Super::Serialize(Ar);
}

void UlilToonSkeletalMeshComponent::CreateRenderState_Concurrent(FRegisterComponentContext*)
{
	// Initial registration batches create proxies on parallel workers, which violates
	// the game-thread contract of material snapshot compilation and MID updates.
	Super::CreateRenderState_Concurrent(nullptr);
}

bool UlilToonSkeletalMeshComponent::RequiresGameThreadEndOfFrameRecreate() const
{
	// Dedicated proxy construction refreshes and compiles UObject-backed material snapshots.
	// Keep render-state recreation on the game thread, including in cooked builds.
	return true;
}

FPrimitiveSceneProxy* UlilToonSkeletalMeshComponent::CreateSceneProxy()
{
	if (!lilToon::Platform::SupportsDedicatedRendering(GetWorld()))
	{
		// Never suppress the engine base/depth passes when the dedicated passes
		// cannot run. Additional draws are outside the mobile fallback contract.
		bRenderInMainPass = true;
		bRenderInDepthPass = true;
		if (!bLoggedMobileFallback)
		{
			bLoggedMobileFallback = true;
			UE_LOG(LoglilToonSkeletalMeshComponent, Display,
				TEXT("%s: using the mobile UE Standard material path; dedicated effects, dynamic overrides and additional material draws are unavailable."), *GetPathName());
		}
		return Super::CreateSceneProxy();
	}
	const bool bHasAdditionalDraws = HasRenderableAdditionalMaterialDraws();
	const bool bUseDedicatedPass = GetEffectiveRenderPath() == ElilToonRenderPath::DedicatedReference;
	if (!bUseDedicatedPass && !bHasAdditionalDraws)
	{
		bRenderInDepthPass = true;
		return Super::CreateSceneProxy();
	}
	bRenderInDepthPass = !bUseDedicatedPass;

	if (CheckPSOPrecachingAndBoostPriority() && GetPSOPrecacheProxyCreationStrategy() == EPSOPrecacheProxyCreationStrategy::DelayUntilPSOPrecached)
	{
		UE_LOG(LoglilToonSkeletalMeshComponent, Verbose, TEXT("Skipping CreateSceneProxy for %s while PSOs are compiling."), *GetFullName());
		return nullptr;
	}

	FSkeletalMeshRenderData* SkelMeshRenderData = GetSkeletalMeshRenderData();
	const FSkeletalMeshObject* MeshObjectPtr = GetMeshObject();

	if (!SkelMeshRenderData || !SkelMeshRenderData->LODRenderData.IsValidIndex(GetPredictedLODLevel()) || bHideSkin || !MeshObjectPtr)
	{
		return nullptr;
	}

	if (MeshObjectPtr->IsNaniteMesh())
	{
		bRenderInDepthPass = true;
		return Super::CreateSceneProxy();
	}

	if (bUseDedicatedPass)
	{
		SynchronizeSceneProxyMaterials();
		RefreshMaterialStructuralSignatures();
	}
	return new FlilToonSkeletalMeshSceneProxy(
		this,
		SkelMeshRenderData,
		bUseDedicatedPass);
}

FBoxSphereBounds UlilToonSkeletalMeshComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	const FBoxSphereBounds BaseBounds = Super::CalcBounds(LocalToWorld);
	return lilToonComponentBounds::ExpandBounds(
		BaseBounds,
		GetMaterialBoundsExpansionCm(
			2.0f * BaseBounds.SphereRadius,
			LocalToWorld.GetScale3D().GetAbsMax()));
}

void UlilToonSkeletalMeshComponent::OnRegister()
{
	ApplylilToonMainPassPolicy();
	InvalidateMaterialBoundsExpansion();
	Super::OnRegister();
	lilToonMaterialChangedHandle = UlilToonMaterialInstance::OnlilToonMaterialDefinitionChanged().AddUObject(
		this,
		&UlilToonSkeletalMeshComponent::HandlelilToonMaterialDefinitionChanged);
	for (int32 MaterialIndex = 0; MaterialIndex < DynamicMaterialOverrides.Num(); ++MaterialIndex)
	{
		UlilToonDynamicMaterial* Override = DynamicMaterialOverrides[MaterialIndex];
		if (Override && GetDynamicMaterialOverride(MaterialIndex) == Override)
		{
			BindDynamicMaterialOverride(Override);
		}
		else if (Override)
		{
			UnbindDynamicMaterialOverride(Override);
			DynamicMaterialOverrides[MaterialIndex] = nullptr;
		}
	}
	SynchronizeSceneProxyMaterials();
	RefreshClassicRasterProxyOverride();
	RefreshlilToonPreviewMaterials();
	UpdatePreviewLightingFromScene(true);
}

void UlilToonSkeletalMeshComponent::OnUnregister()
{
	UlilToonAudioLinkMaterialBindings::UnregisterOwner(this);
	UlilToonMaterialInstance::OnlilToonMaterialDefinitionChanged().Remove(lilToonMaterialChangedHandle);
	lilToonMaterialChangedHandle.Reset();
	for (UlilToonDynamicMaterial* Override : DynamicMaterialOverrides)
	{
		UnbindDynamicMaterialOverride(Override);
	}
	RestorelilToonPreviewSourceMaterials();
	if (bClassicRasterForcedNaniteDisabled)
	{
		SetForceDisableNanite(bForceDisableNaniteBeforeClassicRaster);
		bClassicRasterForcedNaniteDisabled = false;
		bForceDisableNaniteBeforeClassicRaster = false;
	}
	Super::OnUnregister();
}

#if WITH_EDITOR
void UlilToonSkeletalMeshComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName PropertyName = PropertyChangedEvent.GetPropertyName();
	const FName MemberPropertyName = PropertyChangedEvent.GetMemberPropertyName();
	if (MemberPropertyName == GET_MEMBER_NAME_CHECKED(UlilToonSkeletalMeshComponent, GemVertexLights) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(UlilToonSkeletalMeshComponent, GemVertexLights) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(UlilToonSkeletalMeshComponent, RenderPath) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(UlilToonSkeletalMeshComponent, bCastlilToonSceneShadow) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(UlilToonSkeletalMeshComponent, bReceivelilToonSceneShadow) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(UlilToonSkeletalMeshComponent, bSyncPreviewLightingFromScene) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(UlilToonSkeletalMeshComponent, PreviewMainLightIntensityScale))
	{
		ApplylilToonMainPassPolicy();
		RefreshlilToonPreviewMaterials();
		UpdatePreviewLightingFromScene(true);
		MarkRenderStateDirty();
	}
}

void UlilToonSkeletalMeshComponent::PostEditUndo()
{
	Super::PostEditUndo();
	RefreshClassicRasterProxyOverride();
	InvalidateMaterialBoundsExpansion();
	UpdateBounds();
	MarkRenderDynamicDataDirty();
	MarkRenderStateDirty();
}
#endif

void UlilToonSkeletalMeshComponent::ApplylilToonMainPassPolicy()
{
	// Ray tracing material hit shaders are gated by ShouldRenderInMainPass().
	// Dedicated lilToon rendering still suppresses raster main/depth passes in the scene proxy view relevance.
	bRenderInMainPass = true;
	bRenderInDepthPass = !UsesDedicatedlilToonRenderer();
}

void UlilToonSkeletalMeshComponent::RefreshlilToonPreviewMaterials()
{
	if (UsesDedicatedlilToonRenderer())
	{
		RestorelilToonPreviewSourceMaterials();
		return;
	}

	lilToon::Preview::RefreshMaterialOverrides(
		this,
		GetNumMaterials(),
		TEXT("lilToonPreviewMID_"),
		[this](const int32 MaterialIndex) { return GetMaterial(MaterialIndex); },
		[this](const int32 MaterialIndex, UMaterialInterface* Material) { SetMaterialInternal(MaterialIndex, Material); },
		lilToonPreviewSourceMaterials,
		lilToonPreviewMaterialInstances);
}

void UlilToonSkeletalMeshComponent::RestorelilToonPreviewSourceMaterials()
{
	for (UMaterialInstanceDynamic* MID : lilToonPreviewMaterialInstances)
	{
		UlilToonAudioLinkMaterialBindings::Unregister(this, MID);
	}
	lilToon::Preview::RestoreMaterialOverrides(
		[this](const int32 MaterialIndex) { return GetMaterial(MaterialIndex); },
		[this](const int32 MaterialIndex, UMaterialInterface* Material) { SetMaterialInternal(MaterialIndex, Material); },
		lilToonPreviewSourceMaterials,
		lilToonPreviewMaterialInstances);
}

void UlilToonSkeletalMeshComponent::UpdatePreviewLightingFromScene(const bool bForceUpdate)
{
	if (bForceUpdate)
	{
		PreviewLightingUpdateAccumulator = 0.0f;
	}

	const lilToon::Preview::FMainLightSample Sample = bSyncPreviewLightingFromScene
		? lilToon::Preview::FindMainDirectionalLight(GetWorld(), PreviewMainLightIntensityScale)
		: lilToon::Preview::FMainLightSample();
	const bool bChanged =
		LastPreviewMainLightName != Sample.Name ||
		!LastPreviewMainLightDirection.Equals(Sample.Direction) ||
		!LastPreviewMainLightColor.Equals(Sample.Color);

	LastPreviewMainLightName = Sample.Name;
	LastPreviewMainLightDirection = Sample.Direction;
	LastPreviewMainLightColor = Sample.Color;
	if (bForceUpdate || bChanged)
	{
		lilToon::Preview::ApplyMainLight(Sample, lilToonPreviewSourceMaterials, lilToonPreviewMaterialInstances);
	}
}

bool UlilToonSkeletalMeshComponent::SetUnityLightingInput(const FlilToonUnityLightingInput& Input, FString& OutError)
{
	if (!Input.Validate(OutError)) return false;
	UnityLightingInput = Input;
	MarkRenderStateDirty();
	return true;
}

bool UlilToonSkeletalMeshComponent::SetUnityReflectionInput(const FlilToonUnityReflectionInput& Input, FString& OutError)
{
	if (!Input.Validate(OutError)) return false;
	UnityReflectionInput = Input;
	MarkRenderStateDirty();
	return true;
}
