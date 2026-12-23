
#include "UnityToLilToonMaterialTranslator.h"

#include "UnityPackageDiagnostics.h"
#include "UnityPackageImportContext.h"
#include "UnityTextureAssetImporter.h"
#include "UnityYamlPrimitives.h"

#include "Engine/Texture2D.h"
#include "Engine/TextureCube.h"
#include "lilToonMaterialDefinition.h"
#include "lilToonImportReport.h"
#include "lilToonUnityRenderState.h"
#include "UObject/UObjectGlobals.h"

#include <initializer_list>

#include "UnityToLilToonMaterialTranslatorInternal.h"
#include "UnitylilToonShaders.h"

namespace UE::lilToon::UnityMaterial::Private
{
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

void ApplyUnityRenderQueue(FUnityMaterialData& Material, FlilToonMaterialDefinition& Params)
{
	// m_CustomRenderQueue -1 takes the shader's SubShader Queue tag.
	const int32 EffectiveUnityQueue = Material.CustomRenderQueue >= 0
		? Material.CustomRenderQueue
		: Material.ResolvedShaderDefaultRenderQueue;
	Params.Import.UnityRenderQueue = EffectiveUnityQueue >= 0
		? FMath::Clamp(EffectiveUnityQueue, 0, 5000)
		: INDEX_NONE;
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

void TranslateRenderState(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params)
{
	Params.Main.AlphaCutoff = ResolveFloat(UnityMaterial, TEXT("_Cutoff"), Params.Main.AlphaCutoff);
	// The variant's passes decide these; _TransparentMode and _AsOverlay act only through the
	// keywords and disabled passes lilToon sets up for Multi.
	const FUnitylilToonVariant& Variant = GetUnitylilToonVariant(UnityMaterial);
	Params.RenderState.BlendMode = ResolveUnitylilToonBlendMode(UnityMaterial);
	Params.RenderState.bAsOverlay = Variant.bSurface && !Variant.bShadowCaster;
	Params.RenderState.TransparentPassMode = ResolveUnitylilToonTransparentPassMode(UnityMaterial, Params.RenderState.BlendMode);
	Params.RenderState.CullMode = ConvertUnityCullMode(ResolveFloat(UnityMaterial, TEXT("_Cull"), static_cast<float>(static_cast<uint8>(Params.RenderState.CullMode))));
	Params.RenderState.bZWrite = ResolveFloat(UnityMaterial, TEXT("_ZWrite"), Params.RenderState.bZWrite ? 1.0f : 0.0f) > 0.5f;
	Params.RenderState.ZTest = ResolveUnityZTest(Context, UnityMaterial, TEXT("_ZTest"), 4.0f);
	Params.RenderState.SrcBlend = ConvertRenderBlendFactor(ResolveFloat(UnityMaterial, TEXT("_SrcBlend"), static_cast<float>(Params.RenderState.SrcBlend)));
	Params.RenderState.DstBlend = ConvertRenderBlendFactor(ResolveFloat(UnityMaterial, TEXT("_DstBlend"), static_cast<float>(Params.RenderState.DstBlend)));
	Params.RenderState.BlendOp = ConvertRenderBlendOperation(ResolveFloat(UnityMaterial, TEXT("_BlendOp"), static_cast<float>(Params.RenderState.BlendOp)));
	Params.RenderState.ColorMask = ::lilToon::UnityRenderState::ConvertColorMask(ResolveFloat(UnityMaterial, TEXT("_ColorMask"), ::lilToon::UnityRenderState::ReverseColorMaskBits(Params.RenderState.ColorMask)));
	Params.RenderState.StencilRef = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_StencilRef"), Params.RenderState.StencilRef)), 0, 255);
	Params.RenderState.StencilReadMask = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_StencilReadMask"), Params.RenderState.StencilReadMask)), 0, 255);
	Params.RenderState.StencilWriteMask = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_StencilWriteMask"), Params.RenderState.StencilWriteMask)), 0, 255);
	Params.RenderState.StencilComp = ConvertStencilCompare(ResolveFloat(UnityMaterial, TEXT("_StencilComp"), static_cast<float>(Params.RenderState.StencilComp)));
	Params.RenderState.StencilPass = ConvertStencilOperation(ResolveFloat(UnityMaterial, TEXT("_StencilPass"), static_cast<float>(Params.RenderState.StencilPass)));
	Params.RenderState.StencilFail = ConvertStencilOperation(ResolveFloat(UnityMaterial, TEXT("_StencilFail"), static_cast<float>(Params.RenderState.StencilFail)));
	Params.RenderState.StencilZFail = ConvertStencilOperation(ResolveFloat(UnityMaterial, TEXT("_StencilZFail"), static_cast<float>(Params.RenderState.StencilZFail)));
	ApplyUnityRenderQueue(UnityMaterial, Params);

}

}
