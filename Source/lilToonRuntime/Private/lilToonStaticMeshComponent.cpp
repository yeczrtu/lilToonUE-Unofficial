#include "lilToonStaticMeshComponent.h"
#include "lilToonPlatformSupport.h"

#include "Engine/StaticMesh.h"
#include "LocalVertexFactory.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "PSOPrecache.h"
#include "StaticMeshComponentLODInfo.h"
#include "StaticMeshResources.h"
#include "lilToonAdditionalMaterialDrawBindingInternal.h"
#include "lilToonComponentBounds.h"
#include "lilToonMaterialInstance.h"
#include "lilToonMaterialStreaming.h"
#include "lilToonPSOPrecacheState.h"
#include "lilToonPreviewSupport.h"
#include "lilToonAudioLinkMaterialBindings.h"
#include "lilToonStaticMeshSceneProxy.h"

UlilToonStaticMeshComponent::UlilToonStaticMeshComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickInterval = 0.1f;
	bTickInEditor = true;

	UpdatePreviewTickEnabled();
}

int32 UlilToonStaticMeshComponent::FindAdditionalMaterialBinding(const FName MaterialSlotName) const
{
	return lilToon::AdditionalMaterialDraw::Internal::FindBinding(AdditionalMaterialDrawBindings, MaterialSlotName);
}

ElilToonAdditionalMaterialBindingStatus
UlilToonStaticMeshComponent::GetAdditionalMaterialBindingStatus(
	const int32 BindingIndex) const
{
	return AdditionalMaterialDrawBindings.IsValidIndex(BindingIndex)
		? lilToon::AdditionalMaterialDraw::Internal::Validate(
			AdditionalMaterialDrawBindings[BindingIndex],
			GetStaticMesh())
		: ElilToonAdditionalMaterialBindingStatus::Unresolved;
}

TArray<FlilToonAdditionalMaterialDrawBindingInfo>
UlilToonStaticMeshComponent::GetAdditionalMaterialDrawBindings() const
{
	TArray<FlilToonAdditionalMaterialDrawBindingInfo> Result;
	Result.Reserve(AdditionalMaterialDrawBindings.Num());
	for (int32 Index = 0; Index < AdditionalMaterialDrawBindings.Num(); ++Index)
	{
		Result.Add(lilToon::AdditionalMaterialDraw::Internal::MakeInfo(
			AdditionalMaterialDrawBindings[Index],
			GetAdditionalMaterialBindingStatus(Index)));
	}
	return Result;
}

bool UlilToonStaticMeshComponent::SetAdditionalMaterialsForSlot(
	const FName MaterialSlotName,
	const TArray<UMaterialInterface*>& InMaterials)
{
	int32 BindingIndex = FindAdditionalMaterialBinding(MaterialSlotName);
	if (BindingIndex == INDEX_NONE)
	{
		FlilToonAdditionalMaterialDrawBinding Binding;
		if (!lilToon::AdditionalMaterialDraw::Internal::CaptureManualProof(
				GetStaticMesh(), MaterialSlotName, Binding))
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

bool UlilToonStaticMeshComponent::ClearAdditionalMaterialsForSlot(
	const FName MaterialSlotName)
{
	return SetAdditionalMaterialsForSlot(MaterialSlotName, {});
}

bool UlilToonStaticMeshComponent::MoveAdditionalMaterialBinding(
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

bool UlilToonStaticMeshComponent::ResetAdditionalMaterialsForSlotToImported(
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
	HandleAdditionalMaterialBindingsChanged();
	return true;
}

void UlilToonStaticMeshComponent::ResetAllAdditionalMaterialsToImported()
{
	bool bChanged = false;
	for (FlilToonAdditionalMaterialDrawBinding& Binding : AdditionalMaterialDrawBindings)
	{
		if (Binding.Source == ElilToonAdditionalMaterialBindingSource::UnityImport &&
			Binding.bHasUEOverride)
		{
			if (!bChanged)
			{
				Modify();
			}
			Binding.OverrideMaterials.Reset();
			Binding.bHasUEOverride = false;
			bChanged = true;
		}
	}
	if (bChanged)
	{
		HandleAdditionalMaterialBindingsChanged();
	}
}

bool UlilToonStaticMeshComponent::SetKeepUEOverrideOnReimport(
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

bool UlilToonStaticMeshComponent::RebindAdditionalMaterialSlot(
	const FName MaterialSlotName)
{
	const int32 BindingIndex = FindAdditionalMaterialBinding(MaterialSlotName);
	if (!AdditionalMaterialDrawBindings.IsValidIndex(BindingIndex))
	{
		return false;
	}
	FlilToonAdditionalMaterialDrawBinding Proof;
	if (!lilToon::AdditionalMaterialDraw::Internal::CaptureManualProof(
			GetStaticMesh(), MaterialSlotName, Proof))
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

bool UlilToonStaticMeshComponent::HasRenderableAdditionalMaterialDraws() const
{
	if (!lilToon::Platform::SupportsDedicatedRendering(GetWorld())) return false;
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

bool UlilToonStaticMeshComponent::UsesDedicatedlilToonRenderer() const
{
	if (!lilToon::Platform::SupportsDedicatedRendering(GetWorld())) return false;
	for (int32 MaterialIndex = 0; MaterialIndex < GetNumMaterials(); ++MaterialIndex)
	{
		if (const UlilToonMaterialInstance* Material =
			UlilToonMaterialInstance::FindlilToonMaterial(GetMaterial(MaterialIndex)))
		{
			if (Material->GetCompiledMaterialSnapshot()->GetDescriptor().RequiresDedicatedStaticRaster())
			{
				return true;
			}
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
				lilToonMaterial->GetCompiledMaterialSnapshot()->GetDescriptor().RequiresDedicatedStaticRaster())
			{
				return true;
			}
		}
	}
	return false;
}

bool UlilToonStaticMeshComponent::RequiresClassicRasterProxy() const
{
	return UsesDedicatedlilToonRenderer() || HasRenderableAdditionalMaterialDraws();
}

UMaterialInterface* UlilToonStaticMeshComponent::GetAdditionalMaterialForRendering(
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

void UlilToonStaticMeshComponent::HandleAdditionalMaterialBindingsChanged()
{
	UpdateBounds();
	MarkRenderTransformDirty();
	MarkRenderStateDirty();
	MarkPackageDirty();
}

#if WITH_EDITOR
void UlilToonStaticMeshComponent::SetImportedAdditionalMaterialDrawBindings(
	TArray<FlilToonAdditionalMaterialDrawBinding>&& InBindings)
{
	Modify();
	lilToon::AdditionalMaterialDraw::Internal::MergeImportedBindings(AdditionalMaterialDrawBindings, MoveTemp(InBindings));
	HandleAdditionalMaterialBindingsChanged();
}

#endif

void UlilToonStaticMeshComponent::SetSyncPreviewLightingFromScene(const bool bInSyncFromScene)
{
	if (bSyncPreviewLightingFromScene == bInSyncFromScene)
	{
		return;
	}

	bSyncPreviewLightingFromScene = bInSyncFromScene;
	UpdatePreviewTickEnabled();
	UpdatePreviewLightingFromScene(true);
}

void UlilToonStaticMeshComponent::SetPreviewMainLightIntensityScale(const float InIntensityScale)
{
	const float ClampedScale = FMath::Max(InIntensityScale, 0.0f);
	if (FMath::IsNearlyEqual(PreviewMainLightIntensityScale, ClampedScale))
	{
		return;
	}

	PreviewMainLightIntensityScale = ClampedScale;
	UpdatePreviewLightingFromScene(true);
}

void UlilToonStaticMeshComponent::TickComponent(
	float DeltaTime,
	ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	if (bSyncPreviewLightingFromScene)
	{
		UpdatePreviewLightingFromScene(false);
	}
}

void UlilToonStaticMeshComponent::Serialize(FArchive& Ar)
{
	// Saving, duplication and Harvest Components must copy authored materials,
	// not renderer-only preview MIDs whose transient owners will disappear.
	// Include the cook dependency harvester (a saving reference collector), so
	// dependency discovery and the final package writer see identical materials.
	if (Ar.IsSaving())
	{
		const auto PreviewOverrides = OverrideMaterials;
		for (int32 I = 0; I < OverrideMaterials.Num(); ++I)
		{
			if (lilToonPreviewMaterialInstances.IsValidIndex(I) && lilToonPreviewMaterialInstances[I] &&
				OverrideMaterials[I] == lilToonPreviewMaterialInstances[I] && lilToonPreviewSourceMaterials.IsValidIndex(I))
			{
				OverrideMaterials[I] = lilToonPreviewSourceMaterials[I];
			}
		}
		Super::Serialize(Ar);
		OverrideMaterials = PreviewOverrides;
		return;
	}
	Super::Serialize(Ar);
}

void UlilToonStaticMeshComponent::SetMaterial(int32 ElementIndex, UMaterialInterface* Material)
{
	if (!bApplyinglilToonPreviewMaterialOverride && ElementIndex >= 0)
	{
		if (lilToonPreviewSourceMaterials.Num() <= ElementIndex)
		{
			lilToonPreviewSourceMaterials.SetNum(ElementIndex + 1);
			lilToonPreviewMaterialInstances.SetNum(ElementIndex + 1);
		}

		UlilToonAudioLinkMaterialBindings::Unregister(this, lilToonPreviewMaterialInstances[ElementIndex]);
		lilToonPreviewSourceMaterials[ElementIndex] = Material;
		lilToonPreviewMaterialInstances[ElementIndex] = nullptr;
	}

	Super::SetMaterial(ElementIndex, Material);

	if (!bApplyinglilToonPreviewMaterialOverride)
	{
		RefreshlilToonPreviewMaterials();
		UpdatePreviewLightingFromScene(true);
	}
}

void UlilToonStaticMeshComponent::SetMaterialByName(FName MaterialSlotName, UMaterialInterface* Material)
{
	const int32 MaterialIndex = GetMaterialIndex(MaterialSlotName);
	if (MaterialIndex != INDEX_NONE)
	{
		SetMaterial(MaterialIndex, Material);
		return;
	}

	Super::SetMaterialByName(MaterialSlotName, Material);
}

bool UlilToonStaticMeshComponent::SetStaticMesh(UStaticMesh* NewMesh)
{
	const bool bChanged = Super::SetStaticMesh(NewMesh);
	if (bChanged)
	{
		RefreshlilToonPreviewMaterials();
		UpdatePreviewLightingFromScene(true);
		UpdateBounds();
		MarkRenderStateDirty();
	}
	return bChanged;
}

FMaterialRelevance UlilToonStaticMeshComponent::GetMaterialRelevance(
	const EShaderPlatform InShaderPlatform) const
{
	FMaterialRelevance Result = Super::GetMaterialRelevance(InShaderPlatform);
	if (!lilToon::Platform::SupportsDedicatedRendering(InShaderPlatform))
	{
		return Result;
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
		const TArray<TObjectPtr<UMaterialInterface>>& Materials =
			lilToon::AdditionalMaterialDraw::Internal::GetEffectiveMaterials(
				AdditionalMaterialDrawBindings[BindingIndex]);
		for (UMaterialInterface* Material : Materials)
		{
			if (Material)
			{
				Result |= Material->GetRelevance_Concurrent(InShaderPlatform);
			}
		}
	}
	return Result;
}

void UlilToonStaticMeshComponent::SetupPrecachePSOParams(FPSOPrecacheParams& Params)
{
	Super::SetupPrecachePSOParams(Params);
	if (!lilToon::Platform::SupportsDedicatedRendering(GetWorld()))
	{
		return;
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
			if (Material && Material->IsUsingWorldPositionOffset_Concurrent(GMaxRHIShaderPlatform))
			{
				Params.bAnyMaterialHasWorldPositionOffset = true;
				return;
			}
		}
	}
}

void UlilToonStaticMeshComponent::GetUsedTextures(
	TArray<UTexture*>& OutTextures,
	const EMaterialQualityLevel::Type QualityLevel)
{
	Super::GetUsedTextures(OutTextures, QualityLevel);
	const auto AppendDefinition = [&OutTextures](const UlilToonMaterialInstance* Source)
	{
		if (!Source) { return; }
		for (const TWeakObjectPtr<UTexture>& Texture :
			lilToon::MaterialStreaming::Internal::CaptureDefinitionTextures(Source->GetMaterialDefinitionRef()).Textures)
		{
			if (UTexture* Asset = Texture.Get()) { OutTextures.AddUnique(Asset); }
		}
	};
	if (RequiresClassicRasterProxy())
	{
		for (int32 MaterialIndex = 0; MaterialIndex < GetNumMaterials(); ++MaterialIndex)
		{
			AppendDefinition(UlilToonMaterialInstance::FindlilToonMaterial(GetMaterial(MaterialIndex)));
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
			if (!Material)
			{
				continue;
			}
			TArray<UTexture*> AdditionalTextures;
			Material->GetUsedTextures(
				AdditionalTextures,
				TOptional<EMaterialQualityLevel::Type>(QualityLevel),
				TOptional<EShaderPlatform>());
			for (UTexture* Texture : AdditionalTextures)
			{
				OutTextures.AddUnique(Texture);
			}
			if (RequiresClassicRasterProxy()) { AppendDefinition(UlilToonMaterialInstance::FindlilToonMaterial(Material)); }
		}
	}
}

void UlilToonStaticMeshComponent::GetStreamingRenderAssetInfo(
	FStreamingTextureLevelContext& LevelContext,
	TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamingRenderAssets) const
{
	Super::GetStreamingRenderAssetInfo(LevelContext, OutStreamingRenderAssets);
	if (!RequiresClassicRasterProxy() || !GetStaticMesh()) { return; }
	const auto Append = [this, &OutStreamingRenderAssets](UMaterialInterface* Material, const int32 SlotIndex)
	{
		const UlilToonMaterialInstance* Source = UlilToonMaterialInstance::FindlilToonMaterial(Material);
		if (!Source) { return; }
		static const FMeshUVChannelInfo FallbackUVChannelData(1.0f);
		const FMeshUVChannelInfo* UVChannelData = GetStaticMesh()->GetUVChannelData(SlotIndex);
		lilToon::MaterialStreaming::Internal::AppendDefinitionStreamingInfo(
			lilToon::MaterialStreaming::Internal::CaptureDefinitionTextures(Source->GetMaterialDefinitionRef()), Bounds,
			UVChannelData ? *UVChannelData : FallbackUVChannelData, OutStreamingRenderAssets, StreamingDistanceMultiplier);
	};
	for (int32 MaterialIndex = 0; MaterialIndex < GetNumMaterials(); ++MaterialIndex) { Append(GetMaterial(MaterialIndex), MaterialIndex); }
	for (int32 BindingIndex = 0; BindingIndex < AdditionalMaterialDrawBindings.Num(); ++BindingIndex)
	{
		if (GetAdditionalMaterialBindingStatus(BindingIndex) != ElilToonAdditionalMaterialBindingStatus::Resolved) { continue; }
		const FlilToonAdditionalMaterialDrawBinding& Binding = AdditionalMaterialDrawBindings[BindingIndex];
		TSet<int32> Slots;
		for (const FlilToonAdditionalMaterialDrawSection& Section : Binding.Sections) { Slots.Add(Section.ExpectedMaterialSlotIndex); }
		for (UMaterialInterface* Material : lilToon::AdditionalMaterialDraw::Internal::GetEffectiveMaterials(Binding))
		{
			for (const int32 SlotIndex : Slots) { Append(Material, SlotIndex); }
		}
	}
}

void UlilToonStaticMeshComponent::OnRegister()
{
	Super::OnRegister();
	lilToonMaterialChangedHandle = UlilToonMaterialInstance::OnlilToonMaterialDefinitionChanged().AddUObject(
		this,
		&UlilToonStaticMeshComponent::HandlelilToonMaterialDefinitionChanged);
	RefreshlilToonPreviewMaterials();
	UpdatePreviewLightingFromScene(true);
	UpdatePreviewTickEnabled();
}

void UlilToonStaticMeshComponent::OnUnregister()
{
	UlilToonAudioLinkMaterialBindings::UnregisterOwner(this);
	UlilToonMaterialInstance::OnlilToonMaterialDefinitionChanged().Remove(lilToonMaterialChangedHandle);
	lilToonMaterialChangedHandle.Reset();
	RestorelilToonPreviewSourceMaterials();
	Super::OnUnregister();
}

FBoxSphereBounds UlilToonStaticMeshComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	const FBoxSphereBounds BaseBounds = Super::CalcBounds(LocalToWorld);
	const float BaseDiameterCm = 2.0f * BaseBounds.SphereRadius;
	const float MaxComponentScale = LocalToWorld.GetScale3D().GetAbsMax();
	float ExpansionCm = lilToonComponentBounds::GetComponentExpansionCm(
		*this,
		BaseDiameterCm,
		MaxComponentScale);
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
			if (const UlilToonMaterialInstance* lilToonMaterial =
				UlilToonMaterialInstance::FindlilToonMaterial(Material))
			{
				ExpansionCm = FMath::Max(
					ExpansionCm,
					lilToonComponentBounds::GetMaterialExpansionCm(
						lilToonMaterial->GetMaterialDefinitionRef(),
						BaseDiameterCm,
						MaxComponentScale));
			}
		}
	}
	return lilToonComponentBounds::ExpandBounds(BaseBounds, ExpansionCm);
}

void UlilToonStaticMeshComponent::CollectPSOPrecacheData(
	const FPSOPrecacheParams& BasePrecachePSOParams,
	FMaterialInterfacePSOPrecacheParamsList& OutParams)
{
	const int32 FirstEntry = OutParams.Num();
	if (!lilToon::Platform::SupportsDedicatedRendering(GetWorld()))
	{
		Super::CollectPSOPrecacheData(BasePrecachePSOParams, OutParams);
		return;
	}
	if (RequiresClassicRasterProxy())
	{
		// CreateStaticMeshSceneProxy selects the classic proxy while an exact
		// component-local redraw is active. Collect the matching local vertex
		// factory even when the mesh asset itself also has Nanite data.
		const UStaticMesh* Mesh = GetStaticMesh();
		const int32 LightMapCoordinateIndex = Mesh
			? Mesh->GetLightMapCoordinateIndex()
			: INDEX_NONE;
		auto GetClassicVertexElements =
			[this, LightMapCoordinateIndex](
				const FStaticMeshLODResources& LODRenderData,
				const int32 LODIndex,
				const bool bSupportsManualVertexFetch,
				FVertexDeclarationElementList& Elements)
		{
			const int32 NumTexCoords = static_cast<int32>(
				LODRenderData.VertexBuffers.StaticMeshVertexBuffer
					.GetNumTexCoords());
			const int32 LODLightMapCoordinateIndex = NumTexCoords > 0
				? FMath::Clamp(
					LightMapCoordinateIndex,
					0,
					NumTexCoords - 1)
				: 0;
			const bool bOverrideColorVertexBuffer =
				LODData.IsValidIndex(LODIndex) &&
				LODData[LODIndex].OverrideVertexColors != nullptr;
			FLocalVertexFactory::FDataType Data;
			LODRenderData.VertexBuffers.InitComponentVF(
				nullptr,
				LODLightMapCoordinateIndex,
				bOverrideColorVertexBuffer,
				Data);
			FLocalVertexFactory::GetVertexElements(
				GMaxRHIFeatureLevel,
				EVertexInputStreamType::Default,
				bSupportsManualVertexFetch,
				Data,
				Elements);
		};
		CollectPSOPrecacheDataImpl(
			&FLocalVertexFactory::StaticType,
			BasePrecachePSOParams,
			GetClassicVertexElements,
			OutParams);
	}
	else
	{
		Super::CollectPSOPrecacheData(BasePrecachePSOParams, OutParams);
	}
	FMaterialInterfacePSOPrecacheParams Template;
	bool bHasTemplate = false;
	for (int32 EntryIndex = FirstEntry; EntryIndex < OutParams.Num(); ++EntryIndex)
	{
		const FMaterialInterfacePSOPrecacheParams& Entry = OutParams[EntryIndex];
		if (!bHasTemplate)
		{
			Template.Priority = Entry.Priority;
			Template.PSOPrecacheParams = Entry.PSOPrecacheParams;
			bHasTemplate = true;
		}
		for (const FPSOPrecacheVertexFactoryData& VertexFactory :
			 Entry.VertexFactoryDataList)
		{
			Template.VertexFactoryDataList.AddUnique(VertexFactory);
		}
	}
	if (!bHasTemplate || Template.VertexFactoryDataList.IsEmpty())
	{
		return;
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
			// A null additional material is not drawn.
			if (!Material)
			{
				continue;
			}
			FMaterialInterfacePSOPrecacheParams Additional = Template;
			Additional.MaterialInterface = Material;
			Additional.PSOPrecacheParams.bCastShadow =
				BasePrecachePSOParams.bCastShadow;
			AddMaterialInterfacePSOPrecacheParamsToList(Additional, OutParams);
		}
	}

	TArray<uint16, TInlineAllocator<8>> ActiveStateIds;
	bool bHasDedicatedPass = false;
	for (int32 MaterialIndex = 0; MaterialIndex < GetNumMaterials(); ++MaterialIndex)
	{
		UMaterialInterface* Material =
			lilToonPreviewSourceMaterials.IsValidIndex(MaterialIndex) &&
				lilToonPreviewSourceMaterials[MaterialIndex]
				? lilToonPreviewSourceMaterials[MaterialIndex].Get()
				: GetMaterial(MaterialIndex);
		const UlilToonMaterialInstance* lilToonMaterial =
			UlilToonMaterialInstance::FindlilToonMaterial(Material);
		if (!lilToonMaterial)
		{
			continue;
		}
		bHasDedicatedPass |=
			lilToonMaterial->GetCompiledMaterialSnapshot()->GetDescriptor().RequiresDedicatedStaticRaster();
		ActiveStateIds.AddUnique(lilToon::PSOPrecacheState::Register(
			lilToonMaterial->GetMaterialDefinitionRef()));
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
			if (!lilToonMaterial)
			{
				continue;
			}
			bHasDedicatedPass |=
				lilToonMaterial->GetCompiledMaterialSnapshot()->GetDescriptor().RequiresDedicatedStaticRaster();
			ActiveStateIds.AddUnique(lilToon::PSOPrecacheState::Register(
				lilToonMaterial->GetMaterialDefinitionRef()));
		}
	}
	if (!bHasDedicatedPass)
	{
		return;
	}

	FMaterialInterfacePSOPrecacheParams HostMaterialParams = Template;
	HostMaterialParams.MaterialInterface = UMaterial::GetDefaultMaterial(MD_Surface);
	if (!HostMaterialParams.MaterialInterface)
	{
		return;
	}
	FPSOPrecacheParams& HostPrecacheParams = HostMaterialParams.PSOPrecacheParams;
	HostPrecacheParams.bDefaultMaterial = true;
	HostPrecacheParams.bRenderInMainPass = false;
	HostPrecacheParams.bRenderInDepthPass = false;
	HostPrecacheParams.bCastShadow = false;
	HostPrecacheParams.bRenderCustomDepth = false;
	HostPrecacheParams.bStaticLighting = false;
	HostPrecacheParams.bAffectDynamicIndirectLighting = false;
	HostPrecacheParams.bAnyMaterialHasWorldPositionOffset = false;
	HostPrecacheParams.bRequireRTDynamicGeometryUpdate = false;
	for (const uint16 StateId : ActiveStateIds)
	{
		FMaterialInterfacePSOPrecacheParams StateMaterialParams = HostMaterialParams;
		StateMaterialParams.PSOPrecacheParams.Unused = StateId;
		AddMaterialInterfacePSOPrecacheParamsToList(StateMaterialParams, OutParams);
	}
}

void UlilToonStaticMeshComponent::CreateRenderState_Concurrent(FRegisterComponentContext*)
{
	// Initial registration batches create proxies on parallel workers, which violates
	// the game-thread contract of material snapshot compilation and MID updates.
	Super::CreateRenderState_Concurrent(nullptr);
}

bool UlilToonStaticMeshComponent::RequiresGameThreadEndOfFrameRecreate() const
{
	// Proxy selection and construction can compile UObject-backed material snapshots.
	// Keep render-state recreation on the game thread, including in cooked builds.
	return true;
}

FPrimitiveSceneProxy* UlilToonStaticMeshComponent::CreateStaticMeshSceneProxy(
	Nanite::FMaterialAudit& NaniteMaterials,
	const bool bCreateNanite)
{
	if (!RequiresClassicRasterProxy())
	{
		return Super::CreateStaticMeshSceneProxy(NaniteMaterials, bCreateNanite);
	}
	FPrimitiveSceneProxy* Proxy = new FlilToonStaticMeshSceneProxy(this);
#if STATICMESH_ENABLE_DEBUG_RENDERING
	SendRenderDebugPhysics(Proxy);
#endif
	return Proxy;
}

#if WITH_EDITOR
void UlilToonStaticMeshComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName PropertyName = PropertyChangedEvent.GetPropertyName();
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UlilToonStaticMeshComponent, bSyncPreviewLightingFromScene) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(UlilToonStaticMeshComponent, PreviewMainLightIntensityScale))
	{
		RefreshlilToonPreviewMaterials();
		UpdatePreviewLightingFromScene(true);
		UpdatePreviewTickEnabled();
		MarkRenderStateDirty();
	}
}

void UlilToonStaticMeshComponent::PostEditUndo()
{
	Super::PostEditUndo();
	RefreshlilToonPreviewMaterials();
	UpdatePreviewLightingFromScene(true);
	UpdateBounds();
	MarkRenderTransformDirty();
	MarkRenderStateDirty();
}
#endif

void UlilToonStaticMeshComponent::UpdatePreviewTickEnabled()
{
	const bool bShouldTickPreview =
		bSyncPreviewLightingFromScene;
	PrimaryComponentTick.bStartWithTickEnabled = bShouldTickPreview;
	SetComponentTickEnabled(bShouldTickPreview);
}

void UlilToonStaticMeshComponent::RefreshlilToonPreviewMaterials()
{
	lilToon::Preview::RefreshMaterialOverrides(
		this,
		GetNumMaterials(),
		TEXT("lilToonStaticPreviewMID_"),
		[this](const int32 MaterialIndex) { return GetMaterial(MaterialIndex); },
		[this](const int32 MaterialIndex, UMaterialInterface* Material) { SetMaterialInternal(MaterialIndex, Material); },
		lilToonPreviewSourceMaterials,
		lilToonPreviewMaterialInstances);
}

void UlilToonStaticMeshComponent::RestorelilToonPreviewSourceMaterials()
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

void UlilToonStaticMeshComponent::UpdatePreviewLightingFromScene(const bool bForceUpdate)
{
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

void UlilToonStaticMeshComponent::HandlelilToonMaterialDefinitionChanged(
	const UlilToonMaterialInstance* Material,
	const uint64 Revision)
{
	(void)Revision;
	bool bUsesChangedMaterial = false;
	for (int32 MaterialIndex = 0; MaterialIndex < GetNumMaterials(); ++MaterialIndex)
	{
		const UMaterialInterface* SourceMaterial = lilToonPreviewSourceMaterials.IsValidIndex(MaterialIndex)
			? lilToonPreviewSourceMaterials[MaterialIndex].Get()
			: GetMaterial(MaterialIndex);
		if (!lilToon::Preview::IsMaterialInParentChain(SourceMaterial, Material))
		{
			continue;
		}

		lilToon::Preview::RefreshRuntimeMaterialBaseProperties(SourceMaterial);
		bUsesChangedMaterial = true;
	}
	// Refresh every dependent runtime wrapper, including additional passes.
	{
		for (int32 BindingIndex = 0;
			 BindingIndex < AdditionalMaterialDrawBindings.Num();
			 ++BindingIndex)
		{
			if (GetAdditionalMaterialBindingStatus(BindingIndex) !=
				ElilToonAdditionalMaterialBindingStatus::Resolved)
			{
				continue;
			}
			for (UMaterialInterface* AdditionalMaterial :
				 lilToon::AdditionalMaterialDraw::Internal::GetEffectiveMaterials(
					 AdditionalMaterialDrawBindings[BindingIndex]))
			{
				if (lilToon::Preview::IsMaterialInParentChain(AdditionalMaterial, Material))
				{
					lilToon::Preview::RefreshRuntimeMaterialBaseProperties(AdditionalMaterial);
					bUsesChangedMaterial = true;
				}
			}
		}
	}
	if (bUsesChangedMaterial)
	{
		RestorelilToonPreviewSourceMaterials();
		RefreshlilToonPreviewMaterials();
		UpdatePreviewLightingFromScene(true);
		UpdateBounds();
		MarkRenderTransformDirty();
		MarkRenderStateDirty();
	}
}

void UlilToonStaticMeshComponent::SetMaterialInternal(int32 ElementIndex, UMaterialInterface* Material)
{
	bApplyinglilToonPreviewMaterialOverride = true;
	Super::SetMaterial(ElementIndex, Material);
	bApplyinglilToonPreviewMaterialOverride = false;
}

bool UlilToonStaticMeshComponent::SetUnityLightingInput(const FlilToonUnityLightingInput& Input, FString& OutError)
{
	if (!Input.Validate(OutError)) return false;
	UnityLightingInput = Input;
	MarkRenderStateDirty();
	return true;
}

bool UlilToonStaticMeshComponent::SetUnityReflectionInput(const FlilToonUnityReflectionInput& Input, FString& OutError)
{
	if (!Input.Validate(OutError)) return false;
	UnityReflectionInput = Input;
	MarkRenderStateDirty();
	return true;
}
