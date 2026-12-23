
#include "UnityToLilToonMaterialTranslator.h"

#include "UnityPackageDiagnostics.h"
#include "UnityPackageImportContext.h"
#include "UnityTextureAssetImporter.h"
#include "UnityYamlPrimitives.h"
#include "UnitylilToonShaders.h"

#include "Engine/Texture2D.h"
#include "Engine/TextureCube.h"
#include "lilToonMaterialDefinition.h"
#include "lilToonImportReport.h"
#include "lilToonUnityRenderState.h"
#include "UObject/UObjectGlobals.h"

#include <initializer_list>

#include "UnityToLilToonMaterialTranslatorInternal.h"

namespace UE::lilToon::UnityMaterial::Private
{
void ApplyUnityMaterialColorPolicy(const FlilToonUnityPackageImportContext& Context, FlilToonMaterialDefinition& Params)
{
	Params.Import.SourceUnityColorSpace = Context.SourceUnityColorSpace;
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
	TranslateAlphaMask(Context, UnityMaterial, Params);
	TranslateOutline(Context, UnityMaterial, Params);
	ApplyUnitylilToonPassRenderStates(Context, UnityMaterial, Params);
	ApplyUnityMultiKeywords(UnityMaterial, Params);
	TranslateLightLimits(UnityMaterial, Params);
	const FUnitylilToonVariant& Variant = GetUnitylilToonVariant(UnityMaterial);
	if (!Variant.bSurface && !Variant.bOutline && !Variant.bFurPasses && !Variant.bFakeShadow)
	{
		// Every pass that draws color is disabled (m_DisabledShaderPasses), so Unity draws nothing.
		Params.Main.bInvisible = true;
	}
	return Params;
}

