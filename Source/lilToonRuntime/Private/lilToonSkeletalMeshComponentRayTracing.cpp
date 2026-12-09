#include "lilToonSkeletalMeshComponent.h"

#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/UObjectGlobals.h"
#include "lilToonAudioLinkMaterialBindings.h"
#include "lilToonDynamicMaterial.h"
#include "lilToonMaterialInstance.h"
#include "lilToonMaterialInstanceParameters.h"
#include "lilToonMaterialStreaming.h"

namespace
{
void OverlayParameterOverrides(UMaterialInstanceDynamic* Target, const UMaterialInstance* Source)
{
	if (!Source) { return; }
	// CopyParameterOverrides clears unrelated destination values. Overlay only
	// authored entries and retain material-layer parameter associations.
	for (const auto& Value : Source->ScalarParameterValues) { Target->SetScalarParameterValueByInfo(Value.ParameterInfo, Value.ParameterValue); }
	for (const auto& Value : Source->VectorParameterValues) { Target->SetVectorParameterValueByInfo(Value.ParameterInfo, Value.ParameterValue); }
	for (const auto& Value : Source->DoubleVectorParameterValues) { Target->SetDoubleVectorParameterValue(Value.ParameterInfo.Name, Value.ParameterValue); }
	for (const auto& Value : Source->TextureParameterValues) { Target->SetTextureParameterValueByInfo(Value.ParameterInfo, Value.ParameterValue); }
	for (const auto& Value : Source->FontParameterValues) { Target->SetFontParameterValue(Value.ParameterInfo, Value.FontValue, Value.FontPage); }
}
}

UMaterialInterface* UlilToonSkeletalMeshComponent::GetRayTracingMaterialOverride(const int32 MaterialIndex) const
{
	return SceneProxyMaterials.IsValidIndex(MaterialIndex)
		? SceneProxyMaterials[MaterialIndex].Get()
		: nullptr;
}

bool UlilToonSkeletalMeshComponent::SynchronizeSceneProxyMaterialOverride(const int32 MaterialIndex)
{
	check(IsInGameThread());
	if (MaterialIndex < 0 || MaterialIndex >= GetNumMaterials())
	{
		return false;
	}

	SceneProxyMaterials.SetNum(FMath::Max(SceneProxyMaterials.Num(), MaterialIndex + 1));
	SceneMaterialStateSignatures.SetNumZeroed(FMath::Max(SceneMaterialStateSignatures.Num(), MaterialIndex + 1));
	SceneMaterialDefinitions.SetNum(FMath::Max(SceneMaterialDefinitions.Num(), MaterialIndex + 1));
	UMaterialInterface* PreviousMaterial = SceneProxyMaterials[MaterialIndex];
	UMaterialInstanceDynamic* PreviousMID = Cast<UMaterialInstanceDynamic>(PreviousMaterial);
	UMaterialInterface* NewMaterial = nullptr;
	uint32 NewStateSignature = 0;
	bool bHasDefinition = false;

	// Software Lumen card capture needs the selected material even when HWRT is off.
	if (UsesDedicatedlilToonRenderer())
	{
		UMaterialInterface* SourceMaterial = GetSourceMaterialForState(MaterialIndex);
		if (!SourceMaterial) { SourceMaterial = GetMaterial(MaterialIndex); }
		const UlilToonMaterialInstance* Source = UlilToonMaterialInstance::FindlilToonMaterial(SourceMaterial);
		if (Source)
		{
			bHasDefinition = true;
			const UlilToonDynamicMaterial* Dynamic = GetValidatedDynamicMaterialOverride(MaterialIndex, Source);
			const FlilToonMaterialDefinition& Definition = Dynamic
				? Dynamic->GetMaterialDefinitionRef() : Source->GetMaterialDefinitionRef();
			const bool bLegacyCutoutCoverage =
				(Definition.RenderState.BlendMode == ElilToonBlendMode::Cutout ||
				 Definition.RenderState.BlendMode == ElilToonBlendMode::FurCutout) &&
				SourceMaterial->GetBlendMode() == BLEND_Masked &&
				lilToon::CompiledMaterial::GetRayTracedSoftCutoutUnsupportedFeatures(Definition) ==
					ElilToonRayTracedSoftCutoutUnsupportedFeature::None;
			NewStateSignature = lilToon::MaterialStreaming::Internal::CaptureDefinitionTextures(Definition).GetSignature();
			NewStateSignature = HashCombineFast(NewStateSignature, GetTypeHash(Dynamic));
			NewStateSignature = HashCombineFast(NewStateSignature, GetTypeHash(bLegacyCutoutCoverage));
			// A Parent edit need not change any Definition fields. Include the actual
			// hierarchy/static state so cached card commands and relevance are rebuilt.
			TSet<const UMaterialInterface*> VisitedParents;
			for (const UMaterialInterface* Parent = SourceMaterial; Parent && !VisitedParents.Contains(Parent);)
			{
				VisitedParents.Add(Parent);
				NewStateSignature = HashCombineFast(NewStateSignature, GetTypeHash(Parent));
				const UMaterialInstance* Instance = Cast<UMaterialInstance>(Parent);
				Parent = Instance ? Instance->Parent.Get() : nullptr;
			}
			NewStateSignature = HashCombineFast(NewStateSignature, GetTypeHash(SourceMaterial->GetBlendMode()));
			NewStateSignature = HashCombineFast(NewStateSignature, SourceMaterial->GetShadingModels().GetShadingModelField());
			NewStateSignature = HashCombineFast(NewStateSignature, GetTypeHash(SourceMaterial->IsTwoSided()));
			NewStateSignature = HashCombineFast(NewStateSignature, GetTypeHash(SourceMaterial->GetOpacityMaskClipValue()));
			NewStateSignature = HashCombineFast(NewStateSignature, GetTypeHash(Source->GetMaterialDefinitionRef().RenderState.MaterialRole));

			// UE cannot parent one MID to another. Preserve a caller-owned MID's
			// parameters while keeping this component's instance isolated.
			UMaterialInstanceDynamic* SourceMID = Cast<UMaterialInstanceDynamic>(SourceMaterial);
			UMaterialInterface* InstanceParent = SourceMID ? SourceMID->Parent.Get() : SourceMaterial;
			UMaterialInstanceDynamic* MID = PreviousMID;
			const bool bCreateMID = !MID || MID->Parent != InstanceParent || SceneMaterialStateSignatures[MaterialIndex] != NewStateSignature;
			if (bCreateMID)
			{
				const FName MIDName = MakeUniqueObjectName(this, UMaterialInstanceDynamic::StaticClass(),
					FName(*FString::Printf(TEXT("lilToonUEStandard_%d"), MaterialIndex)));
				MID = InstanceParent ? UMaterialInstanceDynamic::Create(InstanceParent, this, MIDName) : nullptr;
			}
			if (MID)
			{
				if (bCreateMID)
				{
					UlilToonMaterialInstance::ApplyUEStandardParameterOverrides(MID, Source->GetMaterialDefinitionRef());
				}
				else
				{
					// Also remove a previous dynamic value when ResetToParent brings
					// it back to its baseline without replacing the override object.
					lilToon::UEStandardParameters::ApplyChanges(MID, SceneMaterialDefinitions[MaterialIndex], Definition, {});
				}
				OverlayParameterOverrides(MID, SourceMID);
				OverlayParameterOverrides(MID, Source->GetUEStandardRuntimeParameterOverrides());
				if (Dynamic)
				{
					// Reapply active dynamic differences after a caller/state overlay;
					// untouched RGBA channels continue to come from that overlay.
					lilToon::UEStandardParameters::ApplyChanges(MID, Source->GetMaterialDefinitionRef(), Definition, {});
				}
				if (bLegacyCutoutCoverage)
				{
					lilToon::UEStandardParameters::ApplyLegacyCutoutCoverage(MID, Definition,
						bCreateMID ? nullptr : &SceneMaterialDefinitions[MaterialIndex]);
				}
				SceneMaterialDefinitions[MaterialIndex] = Definition;
				NewMaterial = MID;
				UlilToonAudioLinkMaterialBindings::Register(this, MID);
			}
		}
		// Keep the actual UE material; an Unlit choice is never replaced with Lit.
		if (!NewMaterial) { NewMaterial = SourceMaterial; }
	}

	SceneProxyMaterials[MaterialIndex] = NewMaterial;
	if (!bHasDefinition) { SceneMaterialDefinitions[MaterialIndex] = FlilToonMaterialDefinition(); }
	SceneMaterialStateSignatures[MaterialIndex] = NewStateSignature;
	const bool bChanged = PreviousMaterial != NewMaterial;
	if (bChanged)
	{
		UlilToonAudioLinkMaterialBindings::Unregister(this, PreviousMID);
		if (SceneProxy) { MarkRenderStateDirty(); }
	}
	if (SceneProxy && (PreviousMaterial || NewMaterial)) { InvalidateLumenSurfaceCache(); }
	return bChanged;
}

void UlilToonSkeletalMeshComponent::SynchronizeSceneProxyMaterials()
{
	for (int32 Index = GetNumMaterials(); Index < SceneProxyMaterials.Num(); ++Index)
	{
		UlilToonAudioLinkMaterialBindings::Unregister(this, Cast<UMaterialInstanceDynamic>(SceneProxyMaterials[Index]));
	}
	SceneProxyMaterials.SetNum(GetNumMaterials());
	SceneMaterialStateSignatures.SetNumZeroed(GetNumMaterials());
	SceneMaterialDefinitions.SetNum(GetNumMaterials());
	for (int32 MaterialIndex = 0; MaterialIndex < GetNumMaterials(); ++MaterialIndex)
	{
		SynchronizeSceneProxyMaterialOverride(MaterialIndex);
	}
}
