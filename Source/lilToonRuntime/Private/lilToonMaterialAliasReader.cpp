#include "lilToonMaterialAliasSync.h"
#include "lilToonUnityRenderState.h"

#if WITH_EDITOR
DEFINE_LOG_CATEGORY_STATIC(LoglilToonMaterialAliases, Log, All);

namespace lilToon::MaterialAliases
{
bool IslilToonTransparentLikeBlendMode(ElilToonBlendMode BlendMode)
{
	return BlendMode == ElilToonBlendMode::Transparent ||
		BlendMode == ElilToonBlendMode::Refraction ||
		BlendMode == ElilToonBlendMode::RefractionBlur ||
		BlendMode == ElilToonBlendMode::Gem ||
		BlendMode == ElilToonBlendMode::Fur;
}

bool IslilToonCutoutLikeBlendMode(ElilToonBlendMode BlendMode)
{
	return BlendMode == ElilToonBlendMode::Cutout ||
		BlendMode == ElilToonBlendMode::FurCutout;
}

bool FUnityAliasSynchronizer::Synchronize()
{
	SynchronizeSurface();
	SynchronizeLighting();
	SynchronizeEffects();
	SynchronizeGeometry();
	SynchronizeRenderState();
	return bChanged;
}

void FUnityAliasSynchronizer::SetFloat(float& Target, float Value)
{
	if (!FMath::IsNearlyEqual(Target, Value, KINDA_SMALL_NUMBER))
	{
		Target = Value;
		bChanged = true;
	}

}

void FUnityAliasSynchronizer::SetBool(bool& Target, float Value)
{
	const bool bNewValue = Value > 0.5f;
	if (Target != bNewValue)
	{
		Target = bNewValue;
		bChanged = true;
	}

}

void FUnityAliasSynchronizer::SetColor(FLinearColor& Target, const FLinearColor& Value)
{
	if (!Target.Equals(Value, KINDA_SMALL_NUMBER))
	{
		Target = Value;
		bChanged = true;
	}

}

void FUnityAliasSynchronizer::SetInt(int32& Target, const int32 Value)
{
	if (Target != Value)
	{
		Target = Value;
		bChanged = true;
	}

}

bool FUnityAliasSynchronizer::ReadScalar(const TCHAR* AliasName, float& OutValue)
{
	return MaterialInstance.GetScalarParameterValue(FMaterialParameterInfo(FName(AliasName)), OutValue);

}

bool FUnityAliasSynchronizer::ReadColor(const TCHAR* AliasName, FLinearColor& OutValue)
{
	return MaterialInstance.GetVectorParameterValue(FMaterialParameterInfo(FName(AliasName)), OutValue);

}

bool FUnityAliasSynchronizer::ReadTexture(const TCHAR* AliasName, UTexture*& OutValue)
{
	return MaterialInstance.GetTextureParameterValue(FMaterialParameterInfo(FName(AliasName)), OutValue);

}

void FUnityAliasSynchronizer::SyncScalar(const TCHAR* AliasName, float& Target)
{
	float Value = 0.0f;
	if (ReadScalar(AliasName, Value))
	{
		SetFloat(Target, Value);
	}

}

void FUnityAliasSynchronizer::SyncColorMask(const TCHAR* AliasName, int32& Target)
{
	float Value = 0.0f;
	if (ReadScalar(AliasName, Value) && FMath::IsFinite(Value))
	{
		SetInt(Target, UnityRenderState::ConvertColorMask(Value));
	}
}

void FUnityAliasSynchronizer::SyncInt(const TCHAR* AliasName, int32& Target, const int32 MinValue, const int32 MaxValue)
{
	float Value = 0.0f;
	if (ReadScalar(AliasName, Value))
	{
		SetInt(Target, FMath::Clamp(FMath::RoundToInt(Value), MinValue, MaxValue));
	}

}

void FUnityAliasSynchronizer::SyncBool(const TCHAR* AliasName, bool& Target)
{
	float Value = 0.0f;
	if (ReadScalar(AliasName, Value))
	{
		SetBool(Target, Value);
	}

}

void FUnityAliasSynchronizer::SyncColor(const TCHAR* AliasName, FLinearColor& Target)
{
	FLinearColor Value = FLinearColor::White;
	if (ReadColor(AliasName, Value))
	{
		SetColor(Target, Value);
	}

}

void FUnityAliasSynchronizer::SyncDistanceFade(const TCHAR* AliasName, FLinearColor& Target)
{
	FLinearColor Value = FLinearColor::White;
	if (ReadColor(AliasName, Value))
	{
		SetColor(Target, UnityRenderState::ConvertDistanceFadeToCm(Value));
	}
}

void FUnityAliasSynchronizer::SyncTexture2D(const TCHAR* AliasName, TObjectPtr<UTexture2D>& Target)
{
	UTexture* Texture = nullptr;
	if (ReadTexture(AliasName, Texture))
	{
		UTexture2D* Texture2D = Cast<UTexture2D>(Texture);
		if (Target != Texture2D)
		{
			Target = Texture2D;
			bChanged = true;
		}
	}

}

void FUnityAliasSynchronizer::SyncTextureCube(const TCHAR* AliasName, TObjectPtr<UTextureCube>& Target)
{
	UTexture* Texture = nullptr;
	if (ReadTexture(AliasName, Texture))
	{
		UTextureCube* TextureCube = Cast<UTextureCube>(Texture);
		if (Target != TextureCube)
		{
			Target = TextureCube;
			bChanged = true;
		}
	}

}

void FUnityAliasSynchronizer::SyncBlendOperation(const TCHAR* AliasName, ElilToonBlendOperation& Target)
{
	float Value = 0.0f;
	if (ReadScalar(AliasName, Value))
	{
		const ElilToonBlendOperation NewValue = static_cast<ElilToonBlendOperation>(FMath::Clamp(FMath::RoundToInt(Value), 0, 3));
		if (Target != NewValue)
		{
			Target = NewValue;
			bChanged = true;
		}
	}

}

void FUnityAliasSynchronizer::SyncLayerAlphaMode(const TCHAR* AliasName, ElilToonLayerAlphaMode& Target)
{
	float Value = 0.0f;
	if (ReadScalar(AliasName, Value))
	{
		const ElilToonLayerAlphaMode NewValue = static_cast<ElilToonLayerAlphaMode>(FMath::Clamp(FMath::RoundToInt(Value), 0, 4));
		if (Target != NewValue)
		{
			Target = NewValue;
			bChanged = true;
		}
	}

}

void FUnityAliasSynchronizer::SyncUVMode(const TCHAR* AliasName, ElilToonUVMode& Target, const int32 MaxMode)
{
	float Value = 0.0f;
	if (ReadScalar(AliasName, Value))
	{
		const ElilToonUVMode NewValue = UnityRenderState::ConvertUVMode(Value, MaxMode);
		if (Target != NewValue)
		{
			Target = NewValue;
			bChanged = true;
		}
	}

}

void FUnityAliasSynchronizer::SyncOutlineVertexColorMode(const TCHAR* AliasName, ElilToonOutlineVertexColorMode& Target)
{
	float Value = 0.0f;
	if (ReadScalar(AliasName, Value))
	{
		const ElilToonOutlineVertexColorMode NewValue =
			static_cast<ElilToonOutlineVertexColorMode>(FMath::Clamp(FMath::RoundToInt(Value), 0, 2));
		if (Target != NewValue)
		{
			Target = NewValue;
			bChanged = true;
		}
	}

}

void FUnityAliasSynchronizer::SyncDistanceFadeMode(const TCHAR* AliasName, ElilToonDistanceFadeMode& Target)
{
	float Value = 0.0f;
	if (ReadScalar(AliasName, Value))
	{
		const ElilToonDistanceFadeMode NewValue = static_cast<ElilToonDistanceFadeMode>(FMath::Clamp(FMath::RoundToInt(Value), 0, 1));
		if (Target != NewValue)
		{
			Target = NewValue;
			bChanged = true;
		}
	}

}

void FUnityAliasSynchronizer::SyncAudioLinkUVMode(const TCHAR* AliasName, ElilToonAudioLinkUVMode& Target)
{
	float Value = 0.0f;
	if (ReadScalar(AliasName, Value))
	{
		const ElilToonAudioLinkUVMode NewValue = static_cast<ElilToonAudioLinkUVMode>(FMath::Clamp(FMath::RoundToInt(Value), 0, 5));
		if (Target != NewValue)
		{
			Target = NewValue;
			bChanged = true;
		}
	}

}

void FUnityAliasSynchronizer::SyncAudioLinkVertexUVMode(const TCHAR* AliasName, ElilToonAudioLinkVertexUVMode& Target)
{
	float Value = 0.0f;
	if (ReadScalar(AliasName, Value))
	{
		const ElilToonAudioLinkVertexUVMode NewValue = static_cast<ElilToonAudioLinkVertexUVMode>(FMath::Clamp(FMath::RoundToInt(Value), 0, 3));
		if (Target != NewValue)
		{
			Target = NewValue;
			bChanged = true;
		}
	}

}

void FUnityAliasSynchronizer::SyncIDMaskSource(const TCHAR* AliasName, ElilToonIDMaskSource& Target)
{
	float Value = 0.0f;
	if (ReadScalar(AliasName, Value))
	{
		ElilToonIDMaskSource NewValue = ElilToonIDMaskSource::VertexID;
		switch (FMath::Clamp(FMath::RoundToInt(Value), 0, 8))
		{
		case 0:
			NewValue = ElilToonIDMaskSource::UV0;
			break;
		case 1:
			NewValue = ElilToonIDMaskSource::UV1;
			break;
		case 2:
			NewValue = ElilToonIDMaskSource::UV2;
			break;
		case 3:
			NewValue = ElilToonIDMaskSource::UV3;
			break;
		case 4:
			NewValue = ElilToonIDMaskSource::UV4;
			break;
		case 5:
			NewValue = ElilToonIDMaskSource::UV5;
			break;
		case 6:
			NewValue = ElilToonIDMaskSource::UV6;
			break;
		case 7:
			NewValue = ElilToonIDMaskSource::UV7;
			break;
		case 8:
		default:
			NewValue = ElilToonIDMaskSource::VertexID;
			break;
		}
		if (Target != NewValue)
		{
			Target = NewValue;
			bChanged = true;
		}
	}

}

void FUnityAliasSynchronizer::SyncUDIMDiscardMode(const TCHAR* AliasName, ElilToonUDIMDiscardMode& Target)
{
	float Value = 0.0f;
	if (ReadScalar(AliasName, Value))
	{
		const ElilToonUDIMDiscardMode NewValue = static_cast<ElilToonUDIMDiscardMode>(FMath::Clamp(FMath::RoundToInt(Value), 0, 1));
		if (Target != NewValue)
		{
			Target = NewValue;
			bChanged = true;
		}
	}

}

void FUnityAliasSynchronizer::SyncTransparentPreOutType(const TCHAR* AliasName, ElilToonTransparentPreOutType& Target)
{
	float Value = 0.0f;
	if (ReadScalar(AliasName, Value))
	{
		const ElilToonTransparentPreOutType NewValue = static_cast<ElilToonTransparentPreOutType>(FMath::Clamp(FMath::RoundToInt(Value), 0, 2));
		if (Target != NewValue)
		{
			Target = NewValue;
			bChanged = true;
		}
	}

}

void FUnityAliasSynchronizer::SyncStencilCompare(const TCHAR* AliasName, ElilToonStencilCompare& Target)
{
	float Value = 0.0f;
	if (ReadScalar(AliasName, Value))
	{
		const ElilToonStencilCompare NewValue = static_cast<ElilToonStencilCompare>(FMath::Clamp(FMath::RoundToInt(Value), 0, 8));
		if (Target != NewValue)
		{
			Target = NewValue;
			bChanged = true;
		}
	}

}

void FUnityAliasSynchronizer::SyncStencilOperation(const TCHAR* AliasName, ElilToonStencilOperation& Target)
{
	float Value = 0.0f;
	if (ReadScalar(AliasName, Value))
	{
		const ElilToonStencilOperation NewValue = static_cast<ElilToonStencilOperation>(FMath::Clamp(FMath::RoundToInt(Value), 0, 7));
		if (Target != NewValue)
		{
			Target = NewValue;
			bChanged = true;
		}
	}

}

void FUnityAliasSynchronizer::SyncCullMode(const TCHAR* AliasName, ElilToonCullMode& Target)
{
	float Value = 0.0f;
	if (ReadScalar(AliasName, Value))
	{
		const ElilToonCullMode NewValue = static_cast<ElilToonCullMode>(FMath::Clamp(FMath::RoundToInt(Value), 0, 2));
		if (Target != NewValue)
		{
			Target = NewValue;
			bChanged = true;
		}
	}

}

void FUnityAliasSynchronizer::SyncBlendFactor(const TCHAR* AliasName, ElilToonRenderBlendFactor& Target)
{
	float Value = 0.0f;
	if (ReadScalar(AliasName, Value))
	{
		const ElilToonRenderBlendFactor NewValue = static_cast<ElilToonRenderBlendFactor>(FMath::Clamp(FMath::RoundToInt(Value), 0, 10));
		if (Target != NewValue)
		{
			Target = NewValue;
			bChanged = true;
		}
	}

}

void FUnityAliasSynchronizer::SyncBlendOp(const TCHAR* AliasName, ElilToonRenderBlendOperation& Target)
{
	float Value = 0.0f;
	if (ReadScalar(AliasName, Value))
	{
		const ElilToonRenderBlendOperation NewValue = static_cast<ElilToonRenderBlendOperation>(FMath::Clamp(FMath::RoundToInt(Value), 0, 4));
		if (Target != NewValue)
		{
			Target = NewValue;
			bChanged = true;
		}
	}

}

void FUnityAliasSynchronizer::SyncZTest(const TCHAR* AliasName, ElilToonZTest& Target)
{
	float Value = 0.0f;
	if (ReadScalar(AliasName, Value))
	{
		ElilToonZTest NewValue = Target;
		if (!lilToon::UnityRenderState::TryConvertZTest(Value, NewValue))
		{
			UE_LOG(LoglilToonMaterialAliases, Warning,
				TEXT("Invalid Unity ZTest alias %s=%g; retaining the authored depth comparison."), AliasName, Value);
			return;
		}
		if (Target != NewValue)
		{
			Target = NewValue;
			bChanged = true;
		}
	}

}

void FUnityAliasSynchronizer::SyncForwardAddBlend(
	const TCHAR* SrcAlias, const TCHAR* DstAlias, const TCHAR* OpAlias, ElilToonAdditionalLightBlendMode& Target)
{
	// An absent alias keeps lilToon's Blend One One / BlendOp Max.
	float Values[3] = { 1.0f, 1.0f, 4.0f };
	const TCHAR* const Aliases[3] = { SrcAlias, DstAlias, OpAlias };
	bool bHasAlias = false;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		float Value = 0.0f;
		if (ReadScalar(Aliases[Index], Value))
		{
			Values[Index] = Value;
			bHasAlias = true;
		}
	}
	if (!bHasAlias)
	{
		return;
	}
	const float Src = Values[0];
	const float Dst = Values[1];
	const float Op = Values[2];
	ElilToonAdditionalLightBlendMode NewValue = Target;
	if (!lilToon::UnityRenderState::TryConvertForwardAddBlend(Src, Dst, Op, NewValue))
	{
		UE_LOG(LoglilToonMaterialAliases, Warning,
			TEXT("Unsupported Unity ForwardAdd blend aliases %s=%g, %s=%g, %s=%g; retaining the authored blend mode."),
			SrcAlias, Src, DstAlias, Dst, OpAlias, Op);
		return;
	}
	if (Target != NewValue)
	{
		Target = NewValue;
		bChanged = true;
	}
}

void FUnityAliasSynchronizer::SyncEmissionBlink(const TCHAR* AliasName, float& Strength, bool& bSequence, float& Speed, float& Offset)
{
	FLinearColor Value = FLinearColor::Black;
	if (ReadColor(AliasName, Value))
	{
		SetFloat(Strength, Value.R);
		SetBool(bSequence, Value.G);
		SetFloat(Speed, Value.B);
		SetFloat(Offset, Value.A);
	}

}

void FUnityAliasSynchronizer::SyncDissolveParams(
	const TCHAR* AliasName,
	ElilToonDissolveMode& Mode,
	ElilToonDissolveShape& Shape,
	float& Threshold,
	float& Border)
{
	FLinearColor Value = FLinearColor::Transparent;
	if (!ReadColor(AliasName, Value))
	{
		return;
	}
	const ElilToonDissolveMode NewMode = static_cast<ElilToonDissolveMode>(FMath::Clamp(FMath::RoundToInt(Value.R), 0, 3));
	const ElilToonDissolveShape NewShape = static_cast<ElilToonDissolveShape>(FMath::Clamp(FMath::RoundToInt(Value.G), 0, 1));
	if (Mode != NewMode)
	{
		Mode = NewMode;
		bChanged = true;
	}
	if (Shape != NewShape)
	{
		Shape = NewShape;
		bChanged = true;
	}
	SetFloat(Threshold, Value.B);
	SetFloat(Border, Value.A);
}

void FUnityAliasSynchronizer::SyncUDIMDiscardRowBit(
		const TCHAR* AliasName,
		FLinearColor& Row,
		const int32 ColumnIndex)
{
	float Value = 0.0f;
	if (!ReadScalar(AliasName, Value))
	{
		return;
	}

	// The shader discards a tile above lilToon's 0.001 threshold, so the raw value is kept.
	FLinearColor NewRow = Row;
	switch (ColumnIndex)
	{
	case 0:
		NewRow.R = Value;
		break;
	case 1:
		NewRow.G = Value;
		break;
	case 2:
		NewRow.B = Value;
		break;
	default:
		NewRow.A = Value;
		break;
	}
	SetColor(Row, NewRow);

}

}
#endif
