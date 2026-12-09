#include "lilToonMaterialInstanceParameters.h"

#include "lilToonColor.h"
#include "lilToonMaterialInstance.h"

#include "Containers/StringView.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureCube.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
FLinearColor ConvertStandardColor(const TCHAR* Name, const FLinearColor& Value)
{
	const FStringView Parameter(Name);
	// lilToon 2.3.4 declares only the two emission colours with ShaderLab [HDR].
	// Unity uploads those channels unchanged in Linear projects, including values
	// below one. Every other Color goes through GammaToLinearSpace, including its
	// pow 2.2 branch above one. Alpha is never a colour-space conversion target.
	if (Parameter == TEXT("EmissionColor") || Parameter == TEXT("Emission2ndColor"))
	{
		return Value;
	}
	return lilToon::Color::UnitySerializedToLinear(Value);
}

uint8 WrittenFieldMask(const TCHAR* FieldPath, const FlilToonMaterialDefinition* PreviousDefinition, TConstArrayView<FString> WrittenFields)
{
	if (!PreviousDefinition) { return 15; }
	const FStringView Path(FieldPath);
	uint8 Mask = 0;
	for (const FString& Field : WrittenFields)
	{
		const FStringView Written(Field);
		// CopyMaterialField also accepts whole feature groups and FName's case rules.
		if (Path.Equals(Written, ESearchCase::IgnoreCase) ||
			(Path.Len() > Written.Len() && Path.StartsWith(Written, ESearchCase::IgnoreCase) && Path[Written.Len()] == TEXT('.')))
		{
			return 15;
		}
		if (Written.Len() == Path.Len() + 2 && Written.StartsWith(Path, ESearchCase::IgnoreCase) && Written[Path.Len()] == TEXT('.'))
		{
			switch (FChar::ToUpper(Written[Path.Len() + 1]))
			{
			case TEXT('R'): Mask |= 1; break;
			case TEXT('G'): Mask |= 2; break;
			case TEXT('B'): Mask |= 4; break;
			case TEXT('A'): Mask |= 8; break;
			}
		}
	}
	return Mask;
}

void PublishCoverage(
	const FlilToonMaterialDefinition& Definition,
	TFunctionRef<void(const FMaterialParameterInfo&, float)> SetScalar,
	TFunctionRef<void(const FMaterialParameterInfo&, const FLinearColor&, uint8)> SetVector,
	const FlilToonMaterialDefinition* PreviousDefinition,
	TConstArrayView<FString> WrittenFields,
	bool bLegacyCutoutNames)
{
	const auto& Previous = PreviousDefinition ? *PreviousDefinition : Definition;
	const auto FieldMask = [PreviousDefinition, WrittenFields](const TCHAR* FieldPath)
	{
		return WrittenFieldMask(FieldPath, PreviousDefinition, WrittenFields);
	};
	const auto ParameterInfo = [bLegacyCutoutNames](const TCHAR* Name)
	{
		// Unlit's ordinary fallback intentionally leaves these controls at their
		// saved defaults. Its historical RT cutout path opts into the old names.
		const FString Parameter = bLegacyCutoutNames
			? FString(Name) : FString(TEXT("DefaultLit")) + Name;
		return FMaterialParameterInfo(FName(*Parameter));
	};
	const auto Scalar = [&](const TCHAR* Name, float Value, float OldValue, uint8 ExplicitMask)
	{
		if (ExplicitMask || Value != OldValue) { SetScalar(ParameterInfo(Name), Value); }
	};
	const auto Vector = [&](const TCHAR* Name, const FLinearColor& Value, const FLinearColor& OldValue, uint8 ExplicitMask)
	{
		const uint8 Mask = static_cast<uint8>(ExplicitMask | (Value.R != OldValue.R ? 1 : 0) | (Value.G != OldValue.G ? 2 : 0) |
			(Value.B != OldValue.B ? 4 : 0) | (Value.A != OldValue.A ? 8 : 0));
		if (Mask) { SetVector(ParameterInfo(Name), Value, Mask); }
	};
	// Keep packed coverage controls
	// channel-aware so a state animation cannot reset unrelated MID overrides.
	Scalar(TEXT("UseParallaxMap"), Definition.Normal.ParallaxMap ? 1.0f : 0.0f,
		Previous.Normal.ParallaxMap ? 1.0f : 0.0f, FieldMask(TEXT("Normal.ParallaxMap")));
#define LILTOON_TEXTURE_PRESENCE(Name) \
	Scalar(TEXT("Use" #Name), Definition.Main.Name ? 1.0f : 0.0f, \
		Previous.Main.Name ? 1.0f : 0.0f, FieldMask(TEXT("Main." #Name)));
	LILTOON_TEXTURE_PRESENCE(Main2ndDissolveMask)
	LILTOON_TEXTURE_PRESENCE(Main2ndDissolveNoiseMask)
	LILTOON_TEXTURE_PRESENCE(Main3rdDissolveMask)
	LILTOON_TEXTURE_PRESENCE(Main3rdDissolveNoiseMask)
#undef LILTOON_TEXTURE_PRESENCE

	const auto DistanceFadeControls = [](const FlilToonMaterialDefinition& Value)
	{
		return FLinearColor(Value.Import.ShaderProfile == ElilToonShaderProfile::Full && Value.Lighting.DistanceFade.B > 0.0f ? 1.0f : 0.0f,
			static_cast<float>(Value.Lighting.DistanceFadeMode), Value.Lighting.DistanceFadeColor.A, 0.0f);
	};
	Vector(TEXT("RTCutoutDistanceFadeControls"), DistanceFadeControls(Definition), DistanceFadeControls(Previous),
		!PreviousDefinition ? 15 :
			((FieldMask(TEXT("Import.ShaderProfile")) || (FieldMask(TEXT("Lighting.DistanceFade")) & 4)) ? 1 : 0) |
			(FieldMask(TEXT("Lighting.DistanceFadeMode")) ? 2 : 0) |
			((FieldMask(TEXT("Lighting.DistanceFadeColor")) & 8) ? 4 : 0));
	Vector(TEXT("RTCutoutDistanceFade"), Definition.Lighting.DistanceFade, Previous.Lighting.DistanceFade,
		FieldMask(TEXT("Lighting.DistanceFade")));

	const auto IDMaskControls = [](const FlilToonMaterialDefinition& Value)
	{
		const auto& Mask = Value.Dissolve;
		const bool bEnabled = Mask.bIDMaskCompile || Mask.bIDMask1 || Mask.bIDMask2 || Mask.bIDMask3 || Mask.bIDMask4 ||
			Mask.bIDMask5 || Mask.bIDMask6 || Mask.bIDMask7 || Mask.bIDMask8 || Mask.bIDMaskPrior1 || Mask.bIDMaskPrior2 ||
			Mask.bIDMaskPrior3 || Mask.bIDMaskPrior4 || Mask.bIDMaskPrior5 || Mask.bIDMaskPrior6 || Mask.bIDMaskPrior7 || Mask.bIDMaskPrior8;
		return FLinearColor(bEnabled ? 1.0f : 0.0f, static_cast<float>(Mask.IDMaskFrom), Mask.bIDMaskIsBitmap, Mask.bIDMaskControlsDissolve);
	};
	uint8 IDMaskEnableWritten = FieldMask(TEXT("Dissolve.bIDMaskCompile"));
#define LILTOON_IDMASK_ENABLE_WRITTEN(Index) \
	IDMaskEnableWritten |= FieldMask(TEXT("Dissolve.bIDMask" #Index)) | FieldMask(TEXT("Dissolve.bIDMaskPrior" #Index));
	LILTOON_IDMASK_ENABLE_WRITTEN(1)
	LILTOON_IDMASK_ENABLE_WRITTEN(2)
	LILTOON_IDMASK_ENABLE_WRITTEN(3)
	LILTOON_IDMASK_ENABLE_WRITTEN(4)
	LILTOON_IDMASK_ENABLE_WRITTEN(5)
	LILTOON_IDMASK_ENABLE_WRITTEN(6)
	LILTOON_IDMASK_ENABLE_WRITTEN(7)
	LILTOON_IDMASK_ENABLE_WRITTEN(8)
#undef LILTOON_IDMASK_ENABLE_WRITTEN
	Vector(TEXT("IDMaskControls"), IDMaskControls(Definition), IDMaskControls(Previous),
		(IDMaskEnableWritten ? 1 : 0) | (FieldMask(TEXT("Dissolve.IDMaskFrom")) ? 2 : 0) |
		(FieldMask(TEXT("Dissolve.bIDMaskIsBitmap")) ? 4 : 0) | (FieldMask(TEXT("Dissolve.bIDMaskControlsDissolve")) ? 8 : 0));
#define LILTOON_IDMASK_VECTOR(Parameter, R, G, B, A) \
	Vector(TEXT(Parameter), FLinearColor(Definition.Dissolve.R, Definition.Dissolve.G, Definition.Dissolve.B, Definition.Dissolve.A), \
		FLinearColor(Previous.Dissolve.R, Previous.Dissolve.G, Previous.Dissolve.B, Previous.Dissolve.A), \
		(FieldMask(TEXT("Dissolve." #R)) ? 1 : 0) | (FieldMask(TEXT("Dissolve." #G)) ? 2 : 0) | \
		(FieldMask(TEXT("Dissolve." #B)) ? 4 : 0) | (FieldMask(TEXT("Dissolve." #A)) ? 8 : 0));
	LILTOON_IDMASK_VECTOR("IDMaskFlags0", bIDMask1, bIDMask2, bIDMask3, bIDMask4)
	LILTOON_IDMASK_VECTOR("IDMaskFlags1", bIDMask5, bIDMask6, bIDMask7, bIDMask8)
	LILTOON_IDMASK_VECTOR("IDMaskPriorFlags0", bIDMaskPrior1, bIDMaskPrior2, bIDMaskPrior3, bIDMaskPrior4)
	LILTOON_IDMASK_VECTOR("IDMaskPriorFlags1", bIDMaskPrior5, bIDMaskPrior6, bIDMaskPrior7, bIDMaskPrior8)
	LILTOON_IDMASK_VECTOR("IDMaskIndices0", IDMaskIndex1, IDMaskIndex2, IDMaskIndex3, IDMaskIndex4)
	LILTOON_IDMASK_VECTOR("IDMaskIndices1", IDMaskIndex5, IDMaskIndex6, IDMaskIndex7, IDMaskIndex8)
#undef LILTOON_IDMASK_VECTOR
}

}

namespace lilToon::UEStandardParameters
{
void Publish(
	const FlilToonMaterialDefinition& Definition,
	TFunctionRef<void(const FMaterialParameterInfo&, float)> SetScalar,
	TFunctionRef<void(const FMaterialParameterInfo&, const FLinearColor&, uint8)> SetVector,
	TFunctionRef<void(const FMaterialParameterInfo&, UTexture*)> SetTexture,
	const FlilToonMaterialDefinition* PreviousDefinition,
	TConstArrayView<FString> WrittenFields)
{
	const auto& Previous = PreviousDefinition ? *PreviousDefinition : Definition;
	auto ParameterInfo = [](const TCHAR* Name)
	{
		return FMaterialParameterInfo(FName(Name));
	};
	auto FieldMask = [PreviousDefinition, WrittenFields](const TCHAR* FieldPath)
	{
		return WrittenFieldMask(FieldPath, PreviousDefinition, WrittenFields);
	};
	auto Scalar = [&](const TCHAR* Name, float Value, float OldValue, uint8 ExplicitMask)
	{
		if (ExplicitMask || Value != OldValue) { SetScalar(ParameterInfo(Name), Value); }
	};
	auto Vector = [&](const TCHAR* Name, const FLinearColor& Value, const FLinearColor& OldValue, uint8 ExplicitMask)
	{
		const uint8 Mask = static_cast<uint8>(ExplicitMask | (Value.R != OldValue.R ? 1 : 0) | (Value.G != OldValue.G ? 2 : 0) |
			(Value.B != OldValue.B ? 4 : 0) | (Value.A != OldValue.A ? 8 : 0));
		if (Mask) { SetVector(ParameterInfo(Name), Value, Mask); }
	};
	auto Color = [&](const TCHAR* Field, const TCHAR* Name, const FLinearColor& Value, const FLinearColor& OldValue)
	{
		Vector(Name,
			Definition.Import.SourceUnityColorSpace == ElilToonSourceUnityColorSpace::Linear ? ConvertStandardColor(Name, Value) : Value,
			Previous.Import.SourceUnityColorSpace == ElilToonSourceUnityColorSpace::Linear ? ConvertStandardColor(Name, OldValue) : OldValue,
			static_cast<uint8>(FieldMask(Field) | (FieldMask(TEXT("Import.SourceUnityColorSpace")) ? 7 : 0)));
	};
	auto Texture = [&](const TCHAR* Field, const TCHAR* Name, UTexture* Value, UTexture* OldValue)
	{
		if (FieldMask(Field) || Value != OldValue) { SetTexture(ParameterInfo(Name), Value); }
	};

#define LILTOON_APPLY_PREVIEW_None(Group, Name, ParameterName)
#define LILTOON_APPLY_PREVIEW_Bool(Group, Name, ParameterName) \
	Scalar(ParameterName, Definition.Group.Name ? 1.0f : 0.0f, Previous.Group.Name ? 1.0f : 0.0f, FieldMask(TEXT(#Group "." #Name)));
#define LILTOON_APPLY_PREVIEW_Scalar(Group, Name, ParameterName) \
	Scalar(ParameterName, static_cast<float>(Definition.Group.Name), static_cast<float>(Previous.Group.Name), FieldMask(TEXT(#Group "." #Name)));
#define LILTOON_APPLY_PREVIEW_Vector(Group, Name, ParameterName) \
	Vector(ParameterName, Definition.Group.Name, Previous.Group.Name, FieldMask(TEXT(#Group "." #Name)));
#define LILTOON_APPLY_PREVIEW_Color(Group, Name, ParameterName) \
	Color(TEXT(#Group "." #Name), ParameterName, Definition.Group.Name, Previous.Group.Name);
#define LILTOON_APPLY_PREVIEW_Texture(Group, Name, ParameterName) \
	Texture(TEXT(#Group "." #Name), ParameterName, Definition.Group.Name.Get(), Previous.Group.Name.Get());
#define LILTOON_MATERIAL_PROPERTY(Group, Name, PropertyKind, PreviewKind, PreviewName) \
	LILTOON_APPLY_PREVIEW_##PreviewKind(Group, Name, PreviewName)
#include "lilToonMaterialSchema.inl"
#undef LILTOON_MATERIAL_PROPERTY
#undef LILTOON_APPLY_PREVIEW_Texture
#undef LILTOON_APPLY_PREVIEW_Color
#undef LILTOON_APPLY_PREVIEW_Vector
#undef LILTOON_APPLY_PREVIEW_Scalar
#undef LILTOON_APPLY_PREVIEW_Bool
#undef LILTOON_APPLY_PREVIEW_None

	const float SourceIsGamma = Definition.Import.SourceUnityColorSpace == ElilToonSourceUnityColorSpace::Gamma ? 1.0f : 0.0f;
	const float PreviousSourceIsGamma = Previous.Import.SourceUnityColorSpace == ElilToonSourceUnityColorSpace::Gamma ? 1.0f : 0.0f;
	Scalar(TEXT("GemSourceIsGamma"), SourceIsGamma, PreviousSourceIsGamma, FieldMask(TEXT("Import.SourceUnityColorSpace")));
	Scalar(TEXT("UseGem"), Definition.RenderState.BlendMode == ElilToonBlendMode::Gem ? 1.0f : 0.0f,
		Previous.RenderState.BlendMode == ElilToonBlendMode::Gem ? 1.0f : 0.0f, FieldMask(TEXT("RenderState.BlendMode")));
	Vector(TEXT("ShadowColorTextureFlags"),
		FLinearColor(Definition.Lighting.ShadowColorTex ? 1.0f : 0.0f, Definition.Lighting.Shadow2ndColorTex ? 1.0f : 0.0f, Definition.Lighting.Shadow3rdColorTex ? 1.0f : 0.0f, 0.0f),
		FLinearColor(Previous.Lighting.ShadowColorTex ? 1.0f : 0.0f, Previous.Lighting.Shadow2ndColorTex ? 1.0f : 0.0f, Previous.Lighting.Shadow3rdColorTex ? 1.0f : 0.0f, 0.0f),
		!PreviousDefinition ? 15 : (FieldMask(TEXT("Lighting.ShadowColorTex")) ? 1 : 0) |
			(FieldMask(TEXT("Lighting.Shadow2ndColorTex")) ? 2 : 0) | (FieldMask(TEXT("Lighting.Shadow3rdColorTex")) ? 4 : 0));
	Scalar(TEXT("UseDissolveMaskTexture"), Definition.Dissolve.DissolveMask ? 1.0f : 0.0f,
		Previous.Dissolve.DissolveMask ? 1.0f : 0.0f, FieldMask(TEXT("Dissolve.DissolveMask")));
	Scalar(TEXT("UseDissolveNoiseTexture"), Definition.Dissolve.DissolveNoiseMask ? 1.0f : 0.0f,
		Previous.Dissolve.DissolveNoiseMask ? 1.0f : 0.0f, FieldMask(TEXT("Dissolve.DissolveNoiseMask")));
	Scalar(TEXT("UseDitherTexture"), Definition.Main.DitherTex ? 1.0f : 0.0f,
		Previous.Main.DitherTex ? 1.0f : 0.0f, FieldMask(TEXT("Main.DitherTex")));
	// lilToon has no distance fade toggle; _DistanceFade.z == 0 leaves it inactive.
	Scalar(TEXT("UseDistanceFade"), Definition.Lighting.DistanceFade.B > 0.0f ? 1.0f : 0.0f,
		Previous.Lighting.DistanceFade.B > 0.0f ? 1.0f : 0.0f, FieldMask(TEXT("Lighting.DistanceFade")) & 4);
	// Presence is distinct from the neutral texture supplied for an empty slot.
	// WorldAudioLinkTexture/UseWorldAudioLinkTexture belong to the world binding;
	// material animation and state publication must never overwrite those values.
	Scalar(TEXT("UseAudioLinkTexture"), Definition.AudioLink.AudioLinkTexture ? 1.0f : 0.0f,
		Previous.AudioLink.AudioLinkTexture ? 1.0f : 0.0f, FieldMask(TEXT("AudioLink.AudioLinkTexture")));
	Scalar(TEXT("UseAudioLinkMask"), Definition.AudioLink.AudioLinkMask ? 1.0f : 0.0f,
		Previous.AudioLink.AudioLinkMask ? 1.0f : 0.0f, FieldMask(TEXT("AudioLink.AudioLinkMask")));
	Scalar(TEXT("UseAudioLinkLocalMap"), Definition.AudioLink.AudioLinkLocalMap ? 1.0f : 0.0f,
		Previous.AudioLink.AudioLinkLocalMap ? 1.0f : 0.0f, FieldMask(TEXT("AudioLink.AudioLinkLocalMap")));
	Scalar(TEXT("FakeShadowUnityGammaSource"), SourceIsGamma, PreviousSourceIsGamma, FieldMask(TEXT("Import.SourceUnityColorSpace")));
	PublishCoverage(Definition, SetScalar, SetVector, PreviousDefinition, WrittenFields, false);
}
}

namespace
{
void ApplyRuntimeParameters(
	UMaterialInstanceDynamic* MaterialInstance,
	const FlilToonMaterialDefinition& Definition,
	const FlilToonMaterialDefinition* PreviousDefinition,
	TConstArrayView<FString> WrittenFields,
	bool bLegacyCutoutCoverage = false)
{
	if (!MaterialInstance)
	{
		return;
	}
	check(IsInGameThread());
	UMaterial* BaseMaterial = MaterialInstance->GetMaterial();
	if (!BaseMaterial)
	{
		return;
	}

	const auto SetScalar = [MaterialInstance, BaseMaterial](const FMaterialParameterInfo& Info, float Value)
		{
			float DefaultValue = 0.0f;
			if (BaseMaterial->GetScalarParameterDefaultValue(Info, DefaultValue))
			{
				MaterialInstance->SetScalarParameterValueByInfo(Info, Value);
			}
		};
	const auto SetVector = [MaterialInstance, BaseMaterial](const FMaterialParameterInfo& Info, const FLinearColor& Value, uint8 Mask)
		{
			FLinearColor DefaultValue;
			if (BaseMaterial->GetVectorParameterDefaultValue(Info, DefaultValue))
			{
				FLinearColor Merged = Value;
				if (Mask != 15)
				{
					MaterialInstance->GetVectorParameterValue(Info, DefaultValue);
					if (!(Mask & 1)) { Merged.R = DefaultValue.R; }
					if (!(Mask & 2)) { Merged.G = DefaultValue.G; }
					if (!(Mask & 4)) { Merged.B = DefaultValue.B; }
					if (!(Mask & 8)) { Merged.A = DefaultValue.A; }
				}
				MaterialInstance->SetVectorParameterValueByInfo(Info, Merged);
			}
		};
	// Runtime UE-standard instances can insert transient lilToon wrappers. Resolve
	// the authored source before choosing its parent, otherwise clearing a texture
	// would read the old Definition override back from the source itself.
	const UMaterialInterface* TextureParent = MaterialInstance->Parent;
	if (const auto* Source = UlilToonMaterialInstance::FindlilToonMaterial(TextureParent))
	{
		TSet<const UlilToonMaterialInstance*> Visited;
		while (Source->HasAnyFlags(RF_Transient) && !Visited.Contains(Source))
		{
			Visited.Add(Source);
			const auto* AuthoredSource = UlilToonMaterialInstance::FindlilToonMaterial(Source->Parent);
			if (!AuthoredSource || Visited.Contains(AuthoredSource)) { break; }
			Source = AuthoredSource;
		}
		TextureParent = Source->Parent;
	}
	const auto SetTexture = [MaterialInstance, BaseMaterial, TextureParent](const FMaterialParameterInfo& Info, UTexture* Value)
		{
			UTexture* DefaultTexture = nullptr;
			if (BaseMaterial->GetTextureParameterDefaultValue(Info, DefaultTexture))
			{
				// UE ignores null texture writes. Inherit the selected parent's effective
				// value, including its MIC overrides, instead of retaining the last MID value.
				if (!Value && TextureParent)
				{
					TextureParent->GetTextureParameterValue(Info, DefaultTexture);
				}
				UTexture* PublishedTexture = Value ? Value : DefaultTexture;
				if (PublishedTexture)
				{
					MaterialInstance->SetTextureParameterValueByInfo(Info, PublishedTexture);
				}
			}
		};
	if (bLegacyCutoutCoverage)
	{
		PublishCoverage(Definition, SetScalar, SetVector, PreviousDefinition, WrittenFields, true);
	}
	else
	{
		lilToon::UEStandardParameters::Publish(Definition, SetScalar, SetVector, SetTexture, PreviousDefinition, WrittenFields);
	}
}
}

void UlilToonMaterialInstance::ApplyUEStandardParameterOverrides(
	UMaterialInstanceDynamic* MaterialInstance,
	const FlilToonMaterialDefinition& Definition)
{
	ApplyRuntimeParameters(MaterialInstance, Definition, nullptr, {});
}

void lilToon::UEStandardParameters::ApplyChanges(
	UMaterialInstanceDynamic* MaterialInstance,
	const FlilToonMaterialDefinition& PreviousDefinition,
	const FlilToonMaterialDefinition& Definition,
	TConstArrayView<FString> WrittenFields)
{
	ApplyRuntimeParameters(MaterialInstance, Definition, &PreviousDefinition, WrittenFields);
}

void lilToon::UEStandardParameters::ApplyLegacyCutoutCoverage(
	UMaterialInstanceDynamic* MaterialInstance,
	const FlilToonMaterialDefinition& Definition,
	const FlilToonMaterialDefinition* PreviousDefinition,
	TConstArrayView<FString> WrittenFields)
{
	ApplyRuntimeParameters(MaterialInstance, Definition, PreviousDefinition, WrittenFields, true);
}
