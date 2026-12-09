
#include "UnityToLilToonMaterialTranslator.h"

#include "UnityPackageDiagnostics.h"
#include "UnityPackageImportContext.h"
#include "UnityTextureAssetImporter.h"
#include "UnityYamlPrimitives.h"

#include "Engine/Texture2D.h"
#include "Engine/TextureCube.h"
#include "lilToonCompiledMaterial.h"
#include "lilToonMaterialDefinition.h"
#include "lilToonUnityPackageImportData.h"
#include "lilToonUnityRenderState.h"
#include "UObject/UObjectGlobals.h"

#include <initializer_list>

#include "UnityToLilToonMaterialTranslatorInternal.h"
#include "UnitylilToonShaders.h"

namespace UE::lilToon::UnityMaterial::Private
{
FLinearColor ResolveUnityDistanceFade(
	FUnityMaterialData& Material,
	const FString& Key,
	const FLinearColor& DefaultValueCm)
{
	if (const FLinearColor* ValueM = Material.Colors.Find(Key))
	{
		Material.UsedProperties.Add(Key);
		return ::lilToon::UnityRenderState::ConvertDistanceFadeToCm(*ValueM);
	}
	return DefaultValueCm;
}

int32 GetUnityDefaultRenderQueueForBlendMode(ElilToonBlendMode BlendMode)
{
	switch (BlendMode)
	{
	case ElilToonBlendMode::Cutout:
	case ElilToonBlendMode::FurCutout:
		return 2450;
	case ElilToonBlendMode::Transparent:
		return 2460;
	case ElilToonBlendMode::Refraction:
	case ElilToonBlendMode::RefractionBlur:
	case ElilToonBlendMode::Gem:
		return 2900;
	case ElilToonBlendMode::Fur:
		return 3000;
	default:
		return 2000;
	}
}

void ApplyUnityRenderQueueSortHint(FUnityMaterialData& Material, FlilToonMaterialDefinition& Params)
{
	// m_CustomRenderQueue -1 takes the shader's SubShader Queue tag.
	const int32 EffectiveUnityQueue = Material.CustomRenderQueue >= 0
		? Material.CustomRenderQueue
		: Material.ResolvedShaderDefaultRenderQueue;
	Params.Import.UnityRenderQueue = EffectiveUnityQueue >= 0
		? FMath::Clamp(EffectiveUnityQueue, 0, 5000)
		: INDEX_NONE;

	if (Material.CustomRenderQueue < 0)
	{
		return;
	}

	const int32 DefaultQueue = GetUnityDefaultRenderQueueForBlendMode(Params.RenderState.BlendMode);
	const int32 QueueDelta = Material.CustomRenderQueue - DefaultQueue;
	if (QueueDelta != 0)
	{
		Params.RenderState.TransparentSortPriority = FMath::Clamp(QueueDelta, -32768, 32767);
	}
}

ElilToonCullMode ConvertUnityCullMode(float Cull)
{
	const int32 Rounded = FMath::RoundToInt(Cull);
	if (Rounded == 0)
	{
		return ElilToonCullMode::Off;
	}
	if (Rounded == 1)
	{
		return ElilToonCullMode::Front;
	}
	return ElilToonCullMode::Back;
}

ElilToonZTest ResolveUnityZTest(
	FlilToonUnityPackageImportContext& Context,
	FUnityMaterialData& Material,
	const TCHAR* Property,
	float DefaultValue)
{
	const float Value = ResolveFloat(Material, Property, DefaultValue);
	ElilToonZTest Result = ElilToonZTest::LessEqual;
	if (!::lilToon::UnityRenderState::TryConvertZTest(Value, Result))
	{
		::lilToon::UnityRenderState::TryConvertZTest(DefaultValue, Result);
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("InvalidUnityZTest"),
			FString::Printf(TEXT("Material '%s': %s=%g is not a Unity CompareFunction (0..8); using the pass default %g."),
				*Material.Name, Property, Value, DefaultValue));
	}
	return Result;
}

ElilToonBlendOperation ConvertBlendOperation(float Value)
{
	switch (FMath::Clamp(FMath::RoundToInt(Value), 0, 3))
	{
	case 1: return ElilToonBlendOperation::Add;
	case 2: return ElilToonBlendOperation::Screen;
	case 3: return ElilToonBlendOperation::Multiply;
	default: return ElilToonBlendOperation::Normal;
	}
}

ElilToonRenderBlendFactor ConvertRenderBlendFactor(float Value)
{
	return static_cast<ElilToonRenderBlendFactor>(FMath::Clamp(FMath::RoundToInt(Value), 0, 10));
}

ElilToonRenderBlendOperation ConvertRenderBlendOperation(float Value)
{
	return static_cast<ElilToonRenderBlendOperation>(FMath::Clamp(FMath::RoundToInt(Value), 0, 4));
}

ElilToonStencilCompare ConvertStencilCompare(float Value)
{
	return static_cast<ElilToonStencilCompare>(FMath::Clamp(FMath::RoundToInt(Value), 0, 8));
}

ElilToonStencilOperation ConvertStencilOperation(float Value)
{
	return static_cast<ElilToonStencilOperation>(FMath::Clamp(FMath::RoundToInt(Value), 0, 7));
}

ElilToonTransparentPreOutType ConvertTransparentPreOutType(float Value)
{
	return static_cast<ElilToonTransparentPreOutType>(FMath::Clamp(FMath::RoundToInt(Value), 0, 2));
}

ElilToonLayerAlphaMode ConvertLayerAlphaMode(float Value)
{
	return static_cast<ElilToonLayerAlphaMode>(FMath::Clamp(FMath::RoundToInt(Value), 0, 4));
}

ElilToonUVMode ConvertUVMode(float Value, int32 MaxMode)
{
	return ::lilToon::UnityRenderState::ConvertUVMode(Value, MaxMode);
}

ElilToonOutlineVertexColorMode ConvertOutlineVertexColorMode(float Value)
{
	return static_cast<ElilToonOutlineVertexColorMode>(FMath::Clamp(FMath::RoundToInt(Value), 0, 2));
}

ElilToonDissolveMode ConvertDissolveMode(float Value)
{
	return static_cast<ElilToonDissolveMode>(FMath::Clamp(FMath::RoundToInt(Value), 0, 3));
}

ElilToonDissolveShape ConvertDissolveShape(float Value)
{
	return static_cast<ElilToonDissolveShape>(FMath::Clamp(FMath::RoundToInt(Value), 0, 1));
}

void ApplyDissolvePackedParams(
	FUnityMaterialData& Material,
	const FString& Key,
	ElilToonDissolveMode& Mode,
	ElilToonDissolveShape& Shape,
	float& Threshold,
	float& Border)
{
	if (Material.Colors.Contains(Key))
	{
		const FLinearColor Packed = ResolveColor(Material, Key, FLinearColor::Transparent);
		Mode = ConvertDissolveMode(Packed.R);
		Shape = ConvertDissolveShape(Packed.G);
		Threshold = Packed.B;
		Border = Packed.A;
	}
}

void ApplyBlinkPackedParams(
	FUnityMaterialData& Material,
	const FString& Key,
	float& Strength,
	bool& bSequence,
	float& Speed,
	float& Offset)
{
	if (Material.Colors.Contains(Key))
	{
		const FLinearColor Packed = ResolveColor(Material, Key, FLinearColor::Transparent);
		Strength = Packed.R;
		bSequence = Packed.G > 0.5f;
		Speed = Packed.B;
		Offset = Packed.A;
	}
}

ElilToonDistanceFadeMode ConvertDistanceFadeMode(float Value)
{
	return static_cast<ElilToonDistanceFadeMode>(FMath::Clamp(FMath::RoundToInt(Value), 0, 1));
}

ElilToonUDIMDiscardMode ConvertUDIMDiscardMode(float Value)
{
	return static_cast<ElilToonUDIMDiscardMode>(FMath::Clamp(FMath::RoundToInt(Value), 0, 1));
}

ElilToonIDMaskSource ConvertIDMaskSource(float Value)
{
	switch (FMath::Clamp(FMath::RoundToInt(Value), 0, 8))
	{
	case 0:
		return ElilToonIDMaskSource::UV0;
	case 1:
		return ElilToonIDMaskSource::UV1;
	case 2:
		return ElilToonIDMaskSource::UV2;
	case 3:
		return ElilToonIDMaskSource::UV3;
	case 4:
		return ElilToonIDMaskSource::UV4;
	case 5:
		return ElilToonIDMaskSource::UV5;
	case 6:
		return ElilToonIDMaskSource::UV6;
	case 7:
		return ElilToonIDMaskSource::UV7;
	case 8:
	default:
		return ElilToonIDMaskSource::VertexID;
	}
}

float ToUnityIDMaskSourceValue(ElilToonIDMaskSource Source)
{
	// Unity numbers UV0..UV7 as 0..7 and VertexID as 8; the UE enum keeps VertexID at 4.
	const int32 Value = static_cast<int32>(Source);
	if (Source == ElilToonIDMaskSource::VertexID)
	{
		return 8.0f;
	}
	return static_cast<float>(Value < 4 ? Value : Value - 1);
}

ElilToonAudioLinkUVMode ConvertAudioLinkUVMode(float Value)
{
	return static_cast<ElilToonAudioLinkUVMode>(FMath::Clamp(FMath::RoundToInt(Value), 0, 5));
}

ElilToonAudioLinkVertexUVMode ConvertAudioLinkVertexUVMode(float Value)
{
	return static_cast<ElilToonAudioLinkVertexUVMode>(FMath::Clamp(FMath::RoundToInt(Value), 0, 3));
}

void TranslateRenderState(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params)
{
	Params.Main.AlphaCutoff = ResolveFloat(UnityMaterial, TEXT("_Cutoff"), Params.Main.AlphaCutoff);
	Params.Main.SubpassCutoff = ResolveFloat(UnityMaterial, TEXT("_SubpassCutoff"), Params.Main.SubpassCutoff);
	// The variant's passes decide these; _TransparentMode and _AsOverlay act only through the
	// keywords and disabled passes lilToon sets up for Multi.
	const FUnitylilToonVariant& Variant = GetUnitylilToonVariant(UnityMaterial);
	MarkUnityPropertiesUsed(UnityMaterial, { TEXT("_TransparentMode"), TEXT("_AsOverlay") });
	Params.RenderState.BlendMode = ResolveUnitylilToonBlendMode(UnityMaterial);
	Params.RenderState.bAsOverlay = Variant.bSurface && !Variant.bShadowCaster;
	Params.RenderState.TransparentPassMode = ResolveUnitylilToonTransparentPassMode(UnityMaterial, Params.RenderState.BlendMode);
	Params.RenderState.CullMode = ConvertUnityCullMode(ResolveFloat(UnityMaterial, TEXT("_Cull"), static_cast<float>(static_cast<uint8>(Params.RenderState.CullMode))));
	Params.RenderState.PreCullMode = ConvertUnityCullMode(ResolveFloat(UnityMaterial, TEXT("_PreCull"), static_cast<float>(static_cast<uint8>(Params.RenderState.CullMode))));
	Params.RenderState.bZWrite = ResolveFloat(UnityMaterial, TEXT("_ZWrite"), Params.RenderState.bZWrite ? 1.0f : 0.0f) > 0.5f;
	Params.RenderState.ZTest = ResolveUnityZTest(Context, UnityMaterial, TEXT("_ZTest"), 4.0f);
	Params.RenderState.SrcBlend = ConvertRenderBlendFactor(ResolveFloat(UnityMaterial, TEXT("_SrcBlend"), static_cast<float>(Params.RenderState.SrcBlend)));
	Params.RenderState.DstBlend = ConvertRenderBlendFactor(ResolveFloat(UnityMaterial, TEXT("_DstBlend"), static_cast<float>(Params.RenderState.DstBlend)));
	Params.RenderState.SrcBlendAlpha = ConvertRenderBlendFactor(ResolveFloat(UnityMaterial, TEXT("_SrcBlendAlpha"), static_cast<float>(Params.RenderState.SrcBlendAlpha)));
	Params.RenderState.DstBlendAlpha = ConvertRenderBlendFactor(ResolveFloat(UnityMaterial, TEXT("_DstBlendAlpha"), static_cast<float>(Params.RenderState.DstBlendAlpha)));
	Params.RenderState.BlendOp = ConvertRenderBlendOperation(ResolveFloat(UnityMaterial, TEXT("_BlendOp"), static_cast<float>(Params.RenderState.BlendOp)));
	Params.RenderState.BlendOpAlpha = ConvertRenderBlendOperation(ResolveFloat(UnityMaterial, TEXT("_BlendOpAlpha"), static_cast<float>(Params.RenderState.BlendOpAlpha)));
	Params.RenderState.bUseClippingCanceller = ResolvelilToonBool(UnityMaterial, TEXT("_UseClippingCanceller"), Params.RenderState.bUseClippingCanceller);
	Params.RenderState.bZClip = ResolvelilToonBool(UnityMaterial, TEXT("_ZClip"), Params.RenderState.bZClip);
	Params.Outline.bOutlineZClip = ResolvelilToonBool(UnityMaterial, TEXT("_OutlineZClip"), Params.Outline.bOutlineZClip);
	Params.RenderState.OffsetFactor = ResolveFloat(UnityMaterial, TEXT("_OffsetFactor"), Params.RenderState.OffsetFactor);
	Params.RenderState.OffsetUnits = ResolveFloat(UnityMaterial, TEXT("_OffsetUnits"), Params.RenderState.OffsetUnits);
	Params.RenderState.bAlphaToMask = ResolvelilToonBool(UnityMaterial, TEXT("_AlphaToMask"), Params.RenderState.bAlphaToMask);
	Params.RenderState.ColorMask = ::lilToon::UnityRenderState::ConvertColorMask(ResolveFloat(UnityMaterial, TEXT("_ColorMask"), ::lilToon::UnityRenderState::ReverseColorMaskBits(Params.RenderState.ColorMask)));
	Params.RenderState.StencilRef = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_StencilRef"), Params.RenderState.StencilRef)), 0, 255);
	Params.RenderState.StencilReadMask = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_StencilReadMask"), Params.RenderState.StencilReadMask)), 0, 255);
	Params.RenderState.StencilWriteMask = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_StencilWriteMask"), Params.RenderState.StencilWriteMask)), 0, 255);
	Params.RenderState.StencilComp = ConvertStencilCompare(ResolveFloat(UnityMaterial, TEXT("_StencilComp"), static_cast<float>(Params.RenderState.StencilComp)));
	Params.RenderState.StencilPass = ConvertStencilOperation(ResolveFloat(UnityMaterial, TEXT("_StencilPass"), static_cast<float>(Params.RenderState.StencilPass)));
	Params.RenderState.StencilFail = ConvertStencilOperation(ResolveFloat(UnityMaterial, TEXT("_StencilFail"), static_cast<float>(Params.RenderState.StencilFail)));
	Params.RenderState.StencilZFail = ConvertStencilOperation(ResolveFloat(UnityMaterial, TEXT("_StencilZFail"), static_cast<float>(Params.RenderState.StencilZFail)));
	ApplyUnityRenderQueueSortHint(UnityMaterial, Params);
	Params.RenderState.PreColor = ResolveMaterialColor(UnityMaterial, TEXT("_PreColor"), Params.RenderState.PreColor);
	Params.RenderState.PreOutType = ConvertTransparentPreOutType(ResolveFloat(UnityMaterial, TEXT("_PreOutType"), static_cast<float>(Params.RenderState.PreOutType)));
	Params.RenderState.PreCutoff = ResolveFloat(UnityMaterial, TEXT("_PreCutoff"), Params.RenderState.PreCutoff);
	Params.RenderState.PreSrcBlend = ConvertRenderBlendFactor(ResolveFloat(UnityMaterial, TEXT("_PreSrcBlend"), static_cast<float>(Params.RenderState.PreSrcBlend)));
	Params.RenderState.PreDstBlend = ConvertRenderBlendFactor(ResolveFloat(UnityMaterial, TEXT("_PreDstBlend"), static_cast<float>(Params.RenderState.PreDstBlend)));
	Params.RenderState.PreSrcBlendAlpha = ConvertRenderBlendFactor(ResolveFloat(UnityMaterial, TEXT("_PreSrcBlendAlpha"), static_cast<float>(Params.RenderState.PreSrcBlendAlpha)));
	Params.RenderState.PreDstBlendAlpha = ConvertRenderBlendFactor(ResolveFloat(UnityMaterial, TEXT("_PreDstBlendAlpha"), static_cast<float>(Params.RenderState.PreDstBlendAlpha)));
	Params.RenderState.PreBlendOp = ConvertRenderBlendOperation(ResolveFloat(UnityMaterial, TEXT("_PreBlendOp"), static_cast<float>(Params.RenderState.PreBlendOp)));
	Params.RenderState.PreBlendOpAlpha = ConvertRenderBlendOperation(ResolveFloat(UnityMaterial, TEXT("_PreBlendOpAlpha"), static_cast<float>(Params.RenderState.PreBlendOpAlpha)));
	Params.RenderState.bPreZClip = ResolvelilToonBool(UnityMaterial, TEXT("_PreZClip"), Params.RenderState.bPreZClip);
	Params.RenderState.bPreZWrite = ResolvelilToonBool(UnityMaterial, TEXT("_PreZWrite"), Params.RenderState.bPreZWrite);
	Params.RenderState.PreZTest = ResolveUnityZTest(Context, UnityMaterial, TEXT("_PreZTest"), 4.0f);
	Params.RenderState.PreOffsetFactor = ResolveFloat(UnityMaterial, TEXT("_PreOffsetFactor"), Params.RenderState.PreOffsetFactor);
	Params.RenderState.PreOffsetUnits = ResolveFloat(UnityMaterial, TEXT("_PreOffsetUnits"), Params.RenderState.PreOffsetUnits);
	Params.RenderState.bPreAlphaToMask = ResolvelilToonBool(UnityMaterial, TEXT("_PreAlphaToMask"), Params.RenderState.bPreAlphaToMask);
	Params.RenderState.PreColorMask = ::lilToon::UnityRenderState::ConvertColorMask(ResolveFloat(UnityMaterial, TEXT("_PreColorMask"), ::lilToon::UnityRenderState::ReverseColorMaskBits(Params.RenderState.PreColorMask)));
	Params.RenderState.PreStencilRef = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_PreStencilRef"), Params.RenderState.PreStencilRef)), 0, 255);
	Params.RenderState.PreStencilReadMask = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_PreStencilReadMask"), Params.RenderState.PreStencilReadMask)), 0, 255);
	Params.RenderState.PreStencilWriteMask = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_PreStencilWriteMask"), Params.RenderState.PreStencilWriteMask)), 0, 255);
	Params.RenderState.PreStencilComp = ConvertStencilCompare(ResolveFloat(UnityMaterial, TEXT("_PreStencilComp"), static_cast<float>(Params.RenderState.PreStencilComp)));
	Params.RenderState.PreStencilPass = ConvertStencilOperation(ResolveFloat(UnityMaterial, TEXT("_PreStencilPass"), static_cast<float>(Params.RenderState.PreStencilPass)));
	Params.RenderState.PreStencilFail = ConvertStencilOperation(ResolveFloat(UnityMaterial, TEXT("_PreStencilFail"), static_cast<float>(Params.RenderState.PreStencilFail)));
	Params.RenderState.PreStencilZFail = ConvertStencilOperation(ResolveFloat(UnityMaterial, TEXT("_PreStencilZFail"), static_cast<float>(Params.RenderState.PreStencilZFail)));

}

void TranslateForwardAddBlend(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params)
{
	// lilToon's Built-in FORWARD_ADD, FORWARD_ADD_OUTLINE and FORWARD_ADD_FUR(_PRE)
	// blends. The Pre variants have no pass (FORWARD_BACK has no ForwardAdd),
	// and the alpha variants only reach the target alpha under the fixed `Zero One`.
	MarkUnityPropertiesUsed(
		UnityMaterial,
		{
			TEXT("_SrcBlendAlphaFA"),
			TEXT("_DstBlendAlphaFA"),
			TEXT("_BlendOpAlphaFA"),
			TEXT("_PreSrcBlendFA"),
			TEXT("_PreDstBlendFA"),
			TEXT("_PreSrcBlendAlphaFA"),
			TEXT("_PreDstBlendAlphaFA"),
			TEXT("_PreBlendOpFA"),
			TEXT("_PreBlendOpAlphaFA"),
			TEXT("_OutlineSrcBlendAlphaFA"),
			TEXT("_OutlineDstBlendAlphaFA"),
			TEXT("_OutlineBlendOpAlphaFA"),
			TEXT("_FurSrcBlendAlphaFA"),
			TEXT("_FurDstBlendAlphaFA"),
			TEXT("_FurBlendOpAlphaFA")
		});

	// Only a Built-in source draws these passes. Warn only where the source shader has one.
	const ElilToonRenderPipeline Pipeline = Context.SourceRenderPipeline == ElilToonMaterialRenderPipeline::ProjectDefault
		? Context.ProjectRenderPipeline : static_cast<ElilToonRenderPipeline>(static_cast<uint8>(Context.SourceRenderPipeline) - 1u);
	const FUnitylilToonVariant& Variant = GetUnitylilToonVariant(UnityMaterial);
	struct FForwardAddPass
	{
		const TCHAR* Name;
		const TCHAR* Prefix;
		ElilToonAdditionalLightBlendMode& Mode;
		bool bHasPass;
	};
	const FForwardAddPass Passes[] = {
		{ TEXT("Main"), TEXT("_"), Params.Lighting.AdditionalLightBlendMode, Variant.bSurface && Variant.bForwardAdd },
		{ TEXT("Outline"), TEXT("_Outline"), Params.Outline.OutlineAdditionalLightBlendMode, Variant.bOutline && Variant.bForwardAddOutline },
		{ TEXT("Fur"), TEXT("_Fur"), Params.Fur.FurAdditionalLightBlendMode, Variant.bForwardAddFur }
	};
	for (const FForwardAddPass& Pass : Passes)
	{
		const FString SrcKey = FString(Pass.Prefix) + TEXT("SrcBlendFA");
		const FString DstKey = FString(Pass.Prefix) + TEXT("DstBlendFA");
		const FString OpKey = FString(Pass.Prefix) + TEXT("BlendOpFA");
		// lilToon 2.3.4 defaults: Blend One One, BlendOp Max.
		const float Src = ResolveFloat(UnityMaterial, SrcKey, 1.0f);
		const float Dst = ResolveFloat(UnityMaterial, DstKey, 1.0f);
		const float Op = ResolveFloat(UnityMaterial, OpKey, 4.0f);
		if (!::lilToon::UnityRenderState::TryConvertForwardAddBlend(Src, Dst, Op, Pass.Mode) &&
			Pipeline == ElilToonRenderPipeline::BuiltIn && Pass.bHasPass)
		{
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("UnsupportedUnityForwardAddBlend"),
				FString::Printf(TEXT("Material '%s': %s ForwardAdd blend %s=%g, %s=%g, %s=%g has no per-light equivalent in one UE pass (only One One Add and Max); using %s."),
					*UnityMaterial.Name, Pass.Name, *SrcKey, Src, *DstKey, Dst, *OpKey, Op,
					Pass.Mode == ElilToonAdditionalLightBlendMode::Add ? TEXT("Add") : TEXT("Lighten (Max)")),
				UnityMaterial.Source ? UnityMaterial.Source->UnityGuid : FString(),
				UnityMaterial.Source ? UnityMaterial.Source->UnityPath : FString());
		}
	}
}

}
