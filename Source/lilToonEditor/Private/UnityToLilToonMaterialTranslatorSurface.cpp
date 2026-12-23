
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

namespace UE::lilToon::UnityMaterial::Private
{
void TranslateBaseAndMainTextures(const FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params)
{
	Params.Main.MainTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_MainTex"));
	Params.Main.MainTex_ST = ResolveST(UnityMaterial, TEXT("_MainTex"));
	Params.Main.MainTex_ScrollRotate = ResolveColor(UnityMaterial, TEXT("_MainTex_ScrollRotate"), Params.Main.MainTex_ScrollRotate);
	Params.Main.MainTexHSVG = ResolveColor(UnityMaterial, TEXT("_MainTexHSVG"), Params.Main.MainTexHSVG);
	Params.Main.MainGradationStrength = ResolveFloat(UnityMaterial, TEXT("_MainGradationStrength"), Params.Main.MainGradationStrength);
	Params.Main.MainGradationTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_MainGradationTex"));
	Params.Main.MainColorAdjustMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_MainColorAdjustMask"));
	Params.Main.BaseColor = ResolveMaterialColor(UnityMaterial, TEXT("_Color"), Params.Main.BaseColor);
	Params.Main.bInvisible = ResolvelilToonBool(UnityMaterial, TEXT("_Invisible"), Params.Main.bInvisible);
	if (Params.RenderState.MaterialRole == ElilToonMaterialRole::FakeShadowOnly)
	{
		Params.Lighting.FakeShadowColor = ResolveMaterialColor(UnityMaterial, TEXT("_Color"), Params.Main.BaseColor);
	}
	Params.Lighting.FakeShadowVector = ResolveColor(UnityMaterial, TEXT("_FakeShadowVector"), Params.Lighting.FakeShadowVector);
	Params.Main.bFlipBackfaceNormal = ResolvelilToonBool(UnityMaterial, TEXT("_FlipNormal"), Params.Main.bFlipBackfaceNormal);
	Params.Main.bShiftBackfaceUV = ResolvelilToonBool(UnityMaterial, TEXT("_ShiftBackfaceUV"), Params.Main.bShiftBackfaceUV);
	Params.Main.BackfaceColor = ResolveMaterialColor(UnityMaterial, TEXT("_BackfaceColor"), Params.Main.BackfaceColor);

}

void TranslateLayeredMainTextures(const FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params)
{
	Params.Main.bUseMain2ndTex = ResolveFeatureToggleWithTextureFallback(UnityMaterial, TEXT("_UseMain2ndTex"), false, { TEXT("_Main2ndTex") });

	Params.Main.bUseMain3rdTex = ResolveFeatureToggleWithTextureFallback(UnityMaterial, TEXT("_UseMain3rdTex"), false, { TEXT("_Main3rdTex") });

}

}
