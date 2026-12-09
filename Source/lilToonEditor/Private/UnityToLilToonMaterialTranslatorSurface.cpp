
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

namespace UE::lilToon::UnityMaterial::Private
{
void TranslateBaseAndMainTextures(const FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params)
{
	// lilToon declares _BaseColor, _BaseMap and _BaseColorMap for other pipelines' tools; its passes read _Color and _MainTex.
	MarkUnityPropertiesUsed(UnityMaterial, { TEXT("_BaseColor"), TEXT("_BaseMap"), TEXT("_BaseColorMap") });
	Params.Main.MainTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_MainTex"));
	Params.Main.MainTex_ST = ResolveST(UnityMaterial, TEXT("_MainTex"));
	Params.Main.MainTex_ScrollRotate = ResolveColor(UnityMaterial, TEXT("_MainTex_ScrollRotate"), Params.Main.MainTex_ScrollRotate);
	Params.Main.MainTexHSVG = ResolveColor(UnityMaterial, TEXT("_MainTexHSVG"), Params.Main.MainTexHSVG);
	Params.Main.MainGradationStrength = ResolveFloat(UnityMaterial, TEXT("_MainGradationStrength"), Params.Main.MainGradationStrength);
	Params.Main.MainGradationTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_MainGradationTex"));
	Params.Main.MainColorAdjustMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_MainColorAdjustMask"));
	Params.Main.TriMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_TriMask"));
	Params.Main.BaseColor = ResolveMaterialColor(UnityMaterial, TEXT("_Color"), Params.Main.BaseColor);
	Params.Main.bInvisible = ResolvelilToonBool(UnityMaterial, TEXT("_Invisible"), Params.Main.bInvisible);
	if (Params.RenderState.MaterialRole == ElilToonMaterialRole::FakeShadowOnly)
	{
		Params.Lighting.bUseFakeShadow = true;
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
	Params.Main.Main2ndTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_Main2ndTex"));
	Params.Main.Main2ndTex_ST = ResolveST(UnityMaterial, TEXT("_Main2ndTex"));
	Params.Main.Main2ndTex_ScrollRotate = ResolveColor(UnityMaterial, TEXT("_Main2ndTex_ScrollRotate"), Params.Main.Main2ndTex_ScrollRotate);
	Params.Main.Main2ndColor = ResolveMaterialColor(UnityMaterial, TEXT("_Color2nd"), Params.Main.Main2ndColor);
	Params.Main.Main2ndBlendMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_Main2ndBlendMask"));
	Params.Main.Main2ndTexBlendMode = ConvertBlendOperation(ResolveFloat(UnityMaterial, TEXT("_Main2ndTexBlendMode"), static_cast<float>(Params.Main.Main2ndTexBlendMode)));
	Params.Main.Main2ndTexAlphaMode = ConvertLayerAlphaMode(ResolveFloat(UnityMaterial, TEXT("_Main2ndTexAlphaMode"), static_cast<float>(Params.Main.Main2ndTexAlphaMode)));
	Params.Main.Main2ndEnableLighting = ResolveFloat(UnityMaterial, TEXT("_Main2ndEnableLighting"), Params.Main.Main2ndEnableLighting);
	Params.Main.Main2ndTexAngle = ResolveFloat(UnityMaterial, TEXT("_Main2ndTexAngle"), Params.Main.Main2ndTexAngle);
	Params.Main.Main2ndTexUVMode = ConvertUVMode(ResolveFloat(UnityMaterial, TEXT("_Main2ndTex_UVMode"), static_cast<float>(Params.Main.Main2ndTexUVMode)), 4);
	Params.Main.Main2ndTexCullMode = ConvertUnityCullMode(ResolveFloat(UnityMaterial, TEXT("_Main2ndTex_Cull"), static_cast<float>(static_cast<uint8>(Params.Main.Main2ndTexCullMode))));
	Params.Main.bMain2ndTexIsDecal = ResolvelilToonBool(UnityMaterial, TEXT("_Main2ndTexIsDecal"), Params.Main.bMain2ndTexIsDecal);
	Params.Main.bMain2ndTexIsLeftOnly = ResolvelilToonBool(UnityMaterial, TEXT("_Main2ndTexIsLeftOnly"), Params.Main.bMain2ndTexIsLeftOnly);
	Params.Main.bMain2ndTexIsRightOnly = ResolvelilToonBool(UnityMaterial, TEXT("_Main2ndTexIsRightOnly"), Params.Main.bMain2ndTexIsRightOnly);
	Params.Main.bMain2ndTexShouldCopy = ResolvelilToonBool(UnityMaterial, TEXT("_Main2ndTexShouldCopy"), Params.Main.bMain2ndTexShouldCopy);
	Params.Main.bMain2ndTexShouldFlipMirror = ResolvelilToonBool(UnityMaterial, TEXT("_Main2ndTexShouldFlipMirror"), Params.Main.bMain2ndTexShouldFlipMirror);
	Params.Main.bMain2ndTexShouldFlipCopy = ResolvelilToonBool(UnityMaterial, TEXT("_Main2ndTexShouldFlipCopy"), Params.Main.bMain2ndTexShouldFlipCopy);
	Params.Main.bMain2ndTexIsMSDF = ResolvelilToonBool(UnityMaterial, TEXT("_Main2ndTexIsMSDF"), Params.Main.bMain2ndTexIsMSDF);
	Params.Main.Main2ndTexDecalAnimation = ResolveColor(UnityMaterial, TEXT("_Main2ndTexDecalAnimation"), Params.Main.Main2ndTexDecalAnimation);
	Params.Main.Main2ndTexDecalSubParam = ResolveColor(UnityMaterial, TEXT("_Main2ndTexDecalSubParam"), Params.Main.Main2ndTexDecalSubParam);
	Params.Main.Main2ndDissolveMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_Main2ndDissolveMask"));
	Params.Main.Main2ndDissolveMask_ST = ResolveST(UnityMaterial, TEXT("_Main2ndDissolveMask"));
	Params.Main.Main2ndDissolveNoiseMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_Main2ndDissolveNoiseMask"));
	Params.Main.Main2ndDissolveNoiseMask_ST = ResolveST(UnityMaterial, TEXT("_Main2ndDissolveNoiseMask"));
	Params.Main.Main2ndDissolveNoiseMask_ScrollRotate = ResolveColor(UnityMaterial, TEXT("_Main2ndDissolveNoiseMask_ScrollRotate"), Params.Main.Main2ndDissolveNoiseMask_ScrollRotate);
	Params.Main.Main2ndDissolveNoiseStrength = ResolveFloat(UnityMaterial, TEXT("_Main2ndDissolveNoiseStrength"), Params.Main.Main2ndDissolveNoiseStrength);
	Params.Main.Main2ndDissolveColor = ResolveMaterialColor(UnityMaterial, TEXT("_Main2ndDissolveColor"), Params.Main.Main2ndDissolveColor);
	ApplyDissolvePackedParams(UnityMaterial, TEXT("_Main2ndDissolveParams"), Params.Main.Main2ndDissolveMode, Params.Main.Main2ndDissolveShape, Params.Main.Main2ndDissolveThreshold, Params.Main.Main2ndDissolveBorder);
	Params.Main.Main2ndDissolvePosition = ResolveColor(UnityMaterial, TEXT("_Main2ndDissolvePos"), Params.Main.Main2ndDissolvePosition);
	Params.Main.Main2ndDistanceFade = ResolveUnityDistanceFade(UnityMaterial, TEXT("_Main2ndDistanceFade"), Params.Main.Main2ndDistanceFade);

	Params.Main.bUseMain3rdTex = ResolveFeatureToggleWithTextureFallback(UnityMaterial, TEXT("_UseMain3rdTex"), false, { TEXT("_Main3rdTex") });
	Params.Main.Main3rdTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_Main3rdTex"));
	Params.Main.Main3rdTex_ST = ResolveST(UnityMaterial, TEXT("_Main3rdTex"));
	Params.Main.Main3rdTex_ScrollRotate = ResolveColor(UnityMaterial, TEXT("_Main3rdTex_ScrollRotate"), Params.Main.Main3rdTex_ScrollRotate);
	Params.Main.Main3rdColor = ResolveMaterialColor(UnityMaterial, TEXT("_Color3rd"), Params.Main.Main3rdColor);
	Params.Main.Main3rdBlendMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_Main3rdBlendMask"));
	Params.Main.Main3rdTexBlendMode = ConvertBlendOperation(ResolveFloat(UnityMaterial, TEXT("_Main3rdTexBlendMode"), static_cast<float>(Params.Main.Main3rdTexBlendMode)));
	Params.Main.Main3rdTexAlphaMode = ConvertLayerAlphaMode(ResolveFloat(UnityMaterial, TEXT("_Main3rdTexAlphaMode"), static_cast<float>(Params.Main.Main3rdTexAlphaMode)));
	Params.Main.Main3rdEnableLighting = ResolveFloat(UnityMaterial, TEXT("_Main3rdEnableLighting"), Params.Main.Main3rdEnableLighting);
	Params.Main.Main3rdTexAngle = ResolveFloat(UnityMaterial, TEXT("_Main3rdTexAngle"), Params.Main.Main3rdTexAngle);
	Params.Main.Main3rdTexUVMode = ConvertUVMode(ResolveFloat(UnityMaterial, TEXT("_Main3rdTex_UVMode"), static_cast<float>(Params.Main.Main3rdTexUVMode)), 4);
	Params.Main.Main3rdTexCullMode = ConvertUnityCullMode(ResolveFloat(UnityMaterial, TEXT("_Main3rdTex_Cull"), static_cast<float>(static_cast<uint8>(Params.Main.Main3rdTexCullMode))));
	Params.Main.bMain3rdTexIsDecal = ResolvelilToonBool(UnityMaterial, TEXT("_Main3rdTexIsDecal"), Params.Main.bMain3rdTexIsDecal);
	Params.Main.bMain3rdTexIsLeftOnly = ResolvelilToonBool(UnityMaterial, TEXT("_Main3rdTexIsLeftOnly"), Params.Main.bMain3rdTexIsLeftOnly);
	Params.Main.bMain3rdTexIsRightOnly = ResolvelilToonBool(UnityMaterial, TEXT("_Main3rdTexIsRightOnly"), Params.Main.bMain3rdTexIsRightOnly);
	Params.Main.bMain3rdTexShouldCopy = ResolvelilToonBool(UnityMaterial, TEXT("_Main3rdTexShouldCopy"), Params.Main.bMain3rdTexShouldCopy);
	Params.Main.bMain3rdTexShouldFlipMirror = ResolvelilToonBool(UnityMaterial, TEXT("_Main3rdTexShouldFlipMirror"), Params.Main.bMain3rdTexShouldFlipMirror);

	Params.Main.bMain3rdTexShouldFlipCopy = ResolvelilToonBool(UnityMaterial, TEXT("_Main3rdTexShouldFlipCopy"), Params.Main.bMain3rdTexShouldFlipCopy);
	Params.Main.bMain3rdTexIsMSDF = ResolvelilToonBool(UnityMaterial, TEXT("_Main3rdTexIsMSDF"), Params.Main.bMain3rdTexIsMSDF);
	Params.Main.Main3rdTexDecalAnimation = ResolveColor(UnityMaterial, TEXT("_Main3rdTexDecalAnimation"), Params.Main.Main3rdTexDecalAnimation);
	Params.Main.Main3rdTexDecalSubParam = ResolveColor(UnityMaterial, TEXT("_Main3rdTexDecalSubParam"), Params.Main.Main3rdTexDecalSubParam);
	Params.Main.Main3rdDissolveMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_Main3rdDissolveMask"));
	Params.Main.Main3rdDissolveMask_ST = ResolveST(UnityMaterial, TEXT("_Main3rdDissolveMask"));
	Params.Main.Main3rdDissolveNoiseMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_Main3rdDissolveNoiseMask"));
	Params.Main.Main3rdDissolveNoiseMask_ST = ResolveST(UnityMaterial, TEXT("_Main3rdDissolveNoiseMask"));
	Params.Main.Main3rdDissolveNoiseMask_ScrollRotate = ResolveColor(UnityMaterial, TEXT("_Main3rdDissolveNoiseMask_ScrollRotate"), Params.Main.Main3rdDissolveNoiseMask_ScrollRotate);
	Params.Main.Main3rdDissolveNoiseStrength = ResolveFloat(UnityMaterial, TEXT("_Main3rdDissolveNoiseStrength"), Params.Main.Main3rdDissolveNoiseStrength);
	Params.Main.Main3rdDissolveColor = ResolveMaterialColor(UnityMaterial, TEXT("_Main3rdDissolveColor"), Params.Main.Main3rdDissolveColor);
	ApplyDissolvePackedParams(UnityMaterial, TEXT("_Main3rdDissolveParams"), Params.Main.Main3rdDissolveMode, Params.Main.Main3rdDissolveShape, Params.Main.Main3rdDissolveThreshold, Params.Main.Main3rdDissolveBorder);
	Params.Main.Main3rdDissolvePosition = ResolveColor(UnityMaterial, TEXT("_Main3rdDissolvePos"), Params.Main.Main3rdDissolvePosition);
	Params.Main.Main3rdDistanceFade = ResolveUnityDistanceFade(UnityMaterial, TEXT("_Main3rdDistanceFade"), Params.Main.Main3rdDistanceFade);

}

}
