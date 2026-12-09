
#include "UnityToLilToonMaterialTranslator.h"

#include "UnityPackageDiagnostics.h"
#include "UnityPackageImportContext.h"
#include "UnityTextureAssetImporter.h"
#include "UnityYamlPrimitives.h"
#include "UnitylilToonShaders.h"

#include "Engine/Texture2D.h"
#include "Engine/TextureCube.h"
#include "lilToonCompiledMaterial.h"
#include "lilToonMaterialDefinition.h"
#include "lilToonUnityPackageImportData.h"
#include "lilToonUnityRenderState.h"
#include "UObject/UObjectGlobals.h"

#include <initializer_list>

#include "UnityToLilToonMaterialTranslatorInternal.h"

namespace UE::lilToon::UnityMaterial::Private
{
void ApplyUnityMaterialColorPolicy(const FlilToonUnityPackageImportContext& Context, FlilToonMaterialDefinition& Params)
{
	// Avatar unitypackages often omit ProjectSettings. Keep the detected or
	// fallback Unity color space with the material, but preserve serialized
	// Color values by default because VRChat/lilToon packages commonly store
	// the same floats the Unity Inspector shows.
	Params.Import.SourceUnityColorSpace = Context.SourceUnityColorSpace;
	Params.Import.RenderPipeline = Context.SourceRenderPipeline;
}

}

using namespace UE::lilToon::UnityMaterial::Private;

bool IsUnityTransparentLikeBlendMode(ElilToonBlendMode BlendMode)
{
	return BlendMode == ElilToonBlendMode::Transparent ||
		BlendMode == ElilToonBlendMode::Refraction ||
		BlendMode == ElilToonBlendMode::RefractionBlur ||
		BlendMode == ElilToonBlendMode::Gem ||
		BlendMode == ElilToonBlendMode::Fur;
}

FlilToonMaterialDefinition BuildlilToonMaterialDefinitionFromUnityMaterial(
	FlilToonUnityPackageImportContext& Context,
	FUnityMaterialData& UnityMaterial)
{
	// A material built from scratch (an animated property probe) has no shader to resolve.
	if (UnityMaterial.Source || !UnityMaterial.ShaderGuid.IsEmpty())
	{
		PrepareUnitylilToonMaterial(Context, UnityMaterial);
	}
	FlilToonMaterialDefinition Params;
	ApplyUnityMaterialColorPolicy(Context, Params);
	TranslateSourceShaderContract(UnityMaterial, Params);
	TranslateBaseAndMainTextures(Context, UnityMaterial, Params);
	TranslateRenderState(Context, UnityMaterial, Params);
	TranslateLayeredMainTextures(Context, UnityMaterial, Params);
	TranslateShadow(Context, UnityMaterial, Params);
	TranslateMatCap(Context, UnityMaterial, Params);
	TranslateRimBacklightReflection(Context, UnityMaterial, Params);
	TranslateEmission(Context, UnityMaterial, Params);
	TranslateFurGemAdvanced(Context, UnityMaterial, Params);
	AddGemVisualParityDiagnostics(Context, UnityMaterial, Params);
	TranslateOutline(Context, UnityMaterial, Params);
	TranslateForwardAddBlend(Context, UnityMaterial, Params);
	ApplyUnitylilToonPassRenderStates(Context, UnityMaterial, Params);
	ApplyUnityMultiKeywords(UnityMaterial, Params);
	FinalizeUsedProperties(Context, UnityMaterial, Params);
	const FUnitylilToonVariant& Variant = GetUnitylilToonVariant(UnityMaterial);
	if (!Variant.bSurface && !Variant.bOutline && !Variant.bFurPasses && !Variant.bFakeShadow)
	{
		// Every pass that draws color is disabled (m_DisabledShaderPasses), so Unity draws nothing.
		Params.Main.bInvisible = true;
	}
	::lilToon::CompiledMaterial::NormalizeDefinition(Params);
	return Params;
}

void RecordUnsupportedMaterialProperties(FlilToonUnityPackageImportContext& Context, const FUnityMaterialData& UnityMaterial)
{
	const TSet<FString>* Defaulted = UnityMaterial.lilToonShader ? &UnityMaterial.lilToonShader->DefaultedProperties : nullptr;
	auto RecordKey = [&Context, &UnityMaterial, Defaulted](const FString& Key)
	{
		// Only saved values are reported; a shader default the translator does not map is not the material's.
		if (!UnityMaterial.UsedProperties.Contains(Key) && Key.StartsWith(TEXT("_")) && !(Defaulted && Defaulted->Contains(Key)))
		{
			Context.Report->UnsupportedlilToonProperties.AddUnique(FString::Printf(TEXT("%s: %s"), *UnityMaterial.Name, *Key));
		}
	};

	for (const TPair<FString, FUnityTexEnvLite>& Pair : UnityMaterial.Textures)
	{
		RecordKey(Pair.Key);
	}
	for (const TPair<FString, float>& Pair : UnityMaterial.Floats)
	{
		RecordKey(Pair.Key);
	}
	for (const TPair<FString, FLinearColor>& Pair : UnityMaterial.Colors)
	{
		RecordKey(Pair.Key);
	}
}
