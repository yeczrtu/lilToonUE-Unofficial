#include "lilToonMaterialInstance.h"
#include "lilToonMaterialAliasSync.h"
#include "lilToonMaterialInstanceParameters.h"

#include "lilToonUnityRenderState.h"

#include "Materials/MaterialInstanceBasePropertyOverrides.h"
#include "Materials/MaterialInstance.h"

#if WITH_EDITOR
using namespace lilToon::MaterialAliases;

namespace
{
EBlendMode TolilToonPreviewBlendMode(ElilToonBlendMode BlendMode)
{
	if (IslilToonTransparentLikeBlendMode(BlendMode))
	{
		return BLEND_Translucent;
	}

	return IslilToonCutoutLikeBlendMode(BlendMode) ? BLEND_Masked : BLEND_Opaque;
}

FMaterialParameterInfo lilToonParameterInfo(const TCHAR* Name)
{
	return FMaterialParameterInfo(FName(Name));
}

}

void UlilToonMaterialInstance::ApplyUEStandardParameterOverrides(
	UMaterialInstanceConstant* MaterialInstance,
	const FlilToonMaterialDefinition& lilToonParameters)
{
	if (!MaterialInstance)
	{
		return;
	}

	FMaterialInstanceBasePropertyOverrides UEStandardBasePropertyOverrides = MaterialInstance->BasePropertyOverrides;
	UEStandardBasePropertyOverrides.bOverride_BlendMode = true;
	UEStandardBasePropertyOverrides.BlendMode = TolilToonPreviewBlendMode(lilToonParameters.RenderState.BlendMode);
	const bool bMaskedFrontCull = lilToonParameters.RenderState.CullMode == ElilToonCullMode::Front &&
		UEStandardBasePropertyOverrides.BlendMode == BLEND_Opaque;
	if (bMaskedFrontCull)
	{
		UEStandardBasePropertyOverrides.BlendMode = BLEND_Masked;
	}
	UEStandardBasePropertyOverrides.bOverride_OpacityMaskClipValue = true;
	UEStandardBasePropertyOverrides.OpacityMaskClipValue =
		bMaskedFrontCull ? 0.5f :
		(IslilToonCutoutLikeBlendMode(lilToonParameters.RenderState.BlendMode) ? lilToonParameters.Main.AlphaCutoff : 0.0f);
	// The selected parent owns its shading model, including layered shading models.
	// Clear legacy Unlit overrides when the current definition is reapplied.
	UEStandardBasePropertyOverrides.bOverride_ShadingModel = false;
	UEStandardBasePropertyOverrides.bOverride_TwoSided = true;
	UEStandardBasePropertyOverrides.TwoSided =
		lilToonParameters.RenderState.CullMode != ElilToonCullMode::Back;
	MaterialInstance->SetStaticSwitchParameterValueEditorOnly(
		lilToonParameterInfo(TEXT("FakeShadowOnly")),
		lilToonParameters.RenderState.MaterialRole == ElilToonMaterialRole::FakeShadowOnly);
	if (MaterialInstance->Parent)
	{
		// Base-property changes still rebuild the UE Standard preview permutation,
		// but uniform-only Definition edits must not force a global component
		// render-state recreation. Dedicated components consume the new compiled
		// snapshot directly, and fallback components receive the editor parameter
		// updates below through their existing material render proxy.
		MaterialInstance->UpdateStaticPermutation(
			MaterialInstance->GetStaticParameters(),
			UEStandardBasePropertyOverrides,
			false);
	}
	else
	{
		MaterialInstance->BasePropertyOverrides = UEStandardBasePropertyOverrides;
	}

	lilToon::UEStandardParameters::Publish(lilToonParameters,
		[MaterialInstance](const FMaterialParameterInfo& Info, float Value)
		{
			MaterialInstance->SetScalarParameterValueEditorOnly(Info, Value);
		},
		[MaterialInstance](const FMaterialParameterInfo& Info, const FLinearColor& Value, uint8)
		{
			MaterialInstance->SetVectorParameterValueEditorOnly(Info, Value);
		},
		[MaterialInstance](const FMaterialParameterInfo& Info, UTexture* Value)
		{
			if (!Value && MaterialInstance->Parent)
			{
				MaterialInstance->Parent->GetTextureParameterValue(Info, Value);
			}
			MaterialInstance->SetTextureParameterValueEditorOnly(Info, Value);
		});
}

void UlilToonMaterialInstance::ApplyUEStandardParameterOverrides()
{
	ApplyUEStandardParameterOverrides(this, MaterialDefinition);
}

bool UlilToonMaterialInstance::SynclilToonParametersFromUnityAliases()
{
	FlilToonMaterialDefinition SyncedParameters = MaterialDefinition;
	const bool bChanged = lilToon::MaterialAliases::FUnityAliasSynchronizer(*this, SyncedParameters).Synchronize();

	if (!bChanged)
	{
		return false;
	}

	Modify();
	const FLinearColor PreviousBaseColor = MaterialDefinition.Main.BaseColor;
	const FLinearColor PreviousFakeShadowColor =
		MaterialDefinition.Lighting.FakeShadowColor;
	MaterialDefinition = MoveTemp(SyncedParameters);
	SynchronizeFakeShadowOnlyColorEdit(
		PreviousBaseColor,
		PreviousFakeShadowColor);
	ApplyUEStandardParameterOverrides();
	UpdateCachedData();
	NotifyMaterialDefinitionChanged();
	MarkPackageDirty();
	return true;
}

void UlilToonMaterialInstance::PreEditChange(FProperty* PropertyAboutToChange)
{
	PreEditBaseColor = MaterialDefinition.Main.BaseColor;
	PreEditFakeShadowColor = MaterialDefinition.Lighting.FakeShadowColor;
	bHasPreEditFakeShadowColors = true;
	Super::PreEditChange(PropertyAboutToChange);
}

void UlilToonMaterialInstance::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	if (PropertyChangedEvent.GetPropertyName() ==
		GET_MEMBER_NAME_CHECKED(FlilToonRenderStateMaterialParameters, BlendMode))
	{
		lilToon::CompiledMaterial::ApplyBlendModePreset(
			MaterialDefinition, MaterialDefinition.RenderState.BlendMode);
	}
	if (bHasPreEditFakeShadowColors)
	{
		SynchronizeFakeShadowOnlyColorEdit(
			PreEditBaseColor,
			PreEditFakeShadowColor);
		bHasPreEditFakeShadowColors = false;
	}
	lilToon::CompiledMaterial::NormalizeDefinition(MaterialDefinition);
	ApplyUEStandardParameterOverrides();
	Super::PostEditChangeProperty(PropertyChangedEvent);
	UpdateCachedData();
	NotifyMaterialDefinitionChanged();
}

void UlilToonMaterialInstance::PostEditUndo()
{
	Super::PostEditUndo();
	ApplyUEStandardParameterOverrides();
	UpdateCachedData();
	NotifyMaterialDefinitionChanged();
}
#endif
