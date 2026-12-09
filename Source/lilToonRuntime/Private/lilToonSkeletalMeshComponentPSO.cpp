#include "lilToonSkeletalMeshComponent.h"
#include "lilToonPlatformSupport.h"
#include "lilToonSkeletalMeshComponentInternal.h"
#include "Animation/AnimCurveTypes.h"
#include "Animation/AnimInstance.h"
#include "AnimationRuntime.h"
#include "BoneContainer.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/Texture2D.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/ScopeExit.h"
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
#include "lilToonPSOPrecacheState.h"
#include "lilToonSkeletalMeshSceneProxy.h"

void UlilToonSkeletalMeshComponent::SetupPrecachePSOParams(FPSOPrecacheParams& Params)
{
	Super::SetupPrecachePSOParams(Params);
	if (!lilToon::Platform::SupportsDedicatedRendering(GetWorld()))
	{
		return;
	}

	if (UsesDedicatedlilToonRenderer())
	{
		Params.bRenderCustomDepth = bRenderCustomDepth;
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

void UlilToonSkeletalMeshComponent::CollectPSOPrecacheData(
	const FPSOPrecacheParams& BasePrecachePSOParams,
	FMaterialInterfacePSOPrecacheParamsList& OutParams)
{
	const int32 FirstSuperEntryIndex = OutParams.Num();
	Super::CollectPSOPrecacheData(BasePrecachePSOParams, OutParams);
	if (!lilToon::Platform::SupportsDedicatedRendering(GetWorld())) return;

	FMaterialInterfacePSOPrecacheParams AdditionalTemplate;
	bool bHasAdditionalTemplate = false;
	for (int32 EntryIndex = FirstSuperEntryIndex; EntryIndex < OutParams.Num(); ++EntryIndex)
	{
		const FMaterialInterfacePSOPrecacheParams& Entry = OutParams[EntryIndex];
		if (!bHasAdditionalTemplate)
		{
			AdditionalTemplate.Priority = Entry.Priority;
			AdditionalTemplate.PSOPrecacheParams = Entry.PSOPrecacheParams;
			bHasAdditionalTemplate = true;
		}
		for (const FPSOPrecacheVertexFactoryData& VertexFactory : Entry.VertexFactoryDataList)
		{
			AdditionalTemplate.VertexFactoryDataList.AddUnique(VertexFactory);
		}
	}
	if (bHasAdditionalTemplate && !AdditionalTemplate.VertexFactoryDataList.IsEmpty())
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
			for (UMaterialInterface* Material :
				 lilToon::AdditionalMaterialDraw::Internal::GetEffectiveMaterials(
					 AdditionalMaterialDrawBindings[BindingIndex]))
			{
				// A null additional material is not drawn.
				if (!Material)
				{
					continue;
				}
				FMaterialInterfacePSOPrecacheParams Additional = AdditionalTemplate;
				Additional.MaterialInterface = Material;
				AddMaterialInterfacePSOPrecacheParamsToList(Additional, OutParams);
			}
		}
	}

	if (GetEffectiveRenderPath() != ElilToonRenderPath::DedicatedReference)
	{
		return;
	}
	// Use the actual selected instance when it is already prepared. Before
	// registration the source entry collected by Super has the same permutation.
	if (bHasAdditionalTemplate && !AdditionalTemplate.VertexFactoryDataList.IsEmpty())
	{
		for (int32 MaterialIndex = 0; MaterialIndex < GetNumMaterials(); ++MaterialIndex)
		{
			if (UMaterialInterface* Material = GetRayTracingMaterialOverride(MaterialIndex))
			{
				FMaterialInterfacePSOPrecacheParams Selected = AdditionalTemplate;
				Selected.MaterialInterface = Material;
				Selected.PSOPrecacheParams.bRenderInMainPass = true;
				Selected.PSOPrecacheParams.bAnyMaterialHasWorldPositionOffset |=
					Material->IsUsingWorldPositionOffset_Concurrent(GMaxRHIShaderPlatform);
				AddMaterialInterfacePSOPrecacheParamsToList(Selected, OutParams);
			}
		}
	}

	TArray<uint16, TInlineAllocator<8>> ActiveStateIds;
	for (int32 MaterialIndex = 0; MaterialIndex < GetNumMaterials(); ++MaterialIndex)
	{
		UlilToonMaterialInstance* Material = Cast<UlilToonMaterialInstance>(GetMaterial(MaterialIndex));
		if (!Material)
		{
			// This is the same fallback condition used by CreateSceneProxy. The
			// standard entries collected above remain valid for the fallback path.
			return;
		}

		const UlilToonDynamicMaterial* DynamicOverride =
			GetValidatedDynamicMaterialOverride(MaterialIndex, Material);
		const FlilToonMaterialDefinition& ActiveDefinition = DynamicOverride
			? DynamicOverride->GetMaterialDefinitionRef()
			: Material->GetMaterialDefinitionRef();
		ActiveStateIds.AddUnique(lilToon::PSOPrecacheState::Register(ActiveDefinition));
	}
	for (int32 BindingIndex = 0;
		 BindingIndex < AdditionalMaterialDrawBindings.Num();
		 ++BindingIndex)
	{
		// The scene proxy draws no material of a hidden binding. Showing it requests these again.
		if (GetAdditionalMaterialBindingStatus(BindingIndex) !=
				ElilToonAdditionalMaterialBindingStatus::Resolved ||
			!IsAdditionalMaterialBindingVisible(BindingIndex))
		{
			continue;
		}
		for (UMaterialInterface* Material :
			 lilToon::AdditionalMaterialDraw::Internal::GetEffectiveMaterials(
				 AdditionalMaterialDrawBindings[BindingIndex]))
		{
			if (!Material)
			{
				// A null additional material is not drawn.
				continue;
			}
			UlilToonMaterialInstance* lilToonMaterial = Cast<UlilToonMaterialInstance>(Material);
			if (!lilToonMaterial)
			{
				return;
			}
			ActiveStateIds.AddUnique(lilToon::PSOPrecacheState::Register(
				lilToonMaterial->GetMaterialDefinitionRef()));
		}
	}

	FMaterialInterfacePSOPrecacheParams HostMaterialParams;
	bool bInitializedHostParams = false;
	for (int32 EntryIndex = FirstSuperEntryIndex; EntryIndex < OutParams.Num(); ++EntryIndex)
	{
		const FMaterialInterfacePSOPrecacheParams& SuperEntry = OutParams[EntryIndex];
		if (!Cast<UlilToonMaterialInstance>(SuperEntry.MaterialInterface))
		{
			continue;
		}

		if (!bInitializedHostParams)
		{
			HostMaterialParams.Priority = SuperEntry.Priority;
			HostMaterialParams.PSOPrecacheParams = SuperEntry.PSOPrecacheParams;
			bInitializedHostParams = true;
		}
		for (const FPSOPrecacheVertexFactoryData& VertexFactoryData : SuperEntry.VertexFactoryDataList)
		{
			HostMaterialParams.VertexFactoryDataList.AddUnique(VertexFactoryData);
		}
	}

	if (!bInitializedHostParams || HostMaterialParams.VertexFactoryDataList.IsEmpty())
	{
		return;
	}

	HostMaterialParams.MaterialInterface = UMaterial::GetDefaultMaterial(MD_Surface);
	if (!HostMaterialParams.MaterialInterface)
	{
		return;
	}

	// The dedicated raster path uses the default surface material only as the
	// host shader map. Keep the normal material requests above for UE passes and
	// RT hit shaders, and add a deliberately non-standard request which only the
	// lilToon collector consumes. Disabling the stock pass flags avoids compiling
	// unrelated default-material PSOs for this artificial entry.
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
