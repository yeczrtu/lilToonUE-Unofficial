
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
void TranslateLightLimits(FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params)
{
	Params.Lighting.LightDirectionOverride = ResolveColor(UnityMaterial, TEXT("_LightDirectionOverride"), Params.Lighting.LightDirectionOverride);
	Params.Lighting.AsUnlit = ResolveFloat(UnityMaterial, TEXT("_AsUnlit"), Params.Lighting.AsUnlit);
	Params.Lighting.MonochromeLighting = ResolveFloat(UnityMaterial, TEXT("_MonochromeLighting"), Params.Lighting.MonochromeLighting);
	Params.Lighting.LightMinLimit = ResolveFloat(UnityMaterial, TEXT("_LightMinLimit"), Params.Lighting.LightMinLimit);
	Params.Lighting.LightMaxLimit = ResolveFloat(UnityMaterial, TEXT("_LightMaxLimit"), Params.Lighting.LightMaxLimit);
	Params.Lighting.AAStrength = ResolveFloat(UnityMaterial, TEXT("_AAStrength"), Params.Lighting.AAStrength);
}

void TranslateShadow(const FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params)
{
	Params.Lighting.bUseShadow = ResolvelilToonBool(UnityMaterial, TEXT("_UseShadow"), Params.Lighting.bUseShadow);
	Params.Lighting.ShadowColor1 = ResolveMaterialColor(UnityMaterial, TEXT("_ShadowColor"), Params.Lighting.ShadowColor1);
	Params.Lighting.ShadowColor2 = ResolveMaterialColor(UnityMaterial, TEXT("_Shadow2ndColor"), Params.Lighting.ShadowColor2);
	Params.Lighting.ShadowColor3 = ResolveMaterialColor(UnityMaterial, TEXT("_Shadow3rdColor"), Params.Lighting.ShadowColor3);
	Params.Lighting.ShadowColorType = static_cast<ElilToonShadowColorType>(FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_ShadowColorType"), static_cast<float>(Params.Lighting.ShadowColorType))), 0, 1));
	Params.Lighting.ShadowColorTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_ShadowColorTex"));
	Params.Lighting.Shadow2ndColorTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_Shadow2ndColorTex"));
	Params.Lighting.Shadow3rdColorTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_Shadow3rdColorTex"));
	Params.Lighting.ShadowBorderColor = ResolveMaterialColor(UnityMaterial, TEXT("_ShadowBorderColor"), Params.Lighting.ShadowBorderColor);
	Params.Lighting.ShadowNormalStrength = ResolveFloat(UnityMaterial, TEXT("_ShadowNormalStrength"), Params.Lighting.ShadowNormalStrength);
	Params.Lighting.ShadowBorderRange = ResolveFloat(UnityMaterial, TEXT("_ShadowBorderRange"), Params.Lighting.ShadowBorderRange);
	Params.Lighting.BackfaceForceShadow = ResolveFloat(UnityMaterial, TEXT("_BackfaceForceShadow"), Params.Lighting.BackfaceForceShadow);
	Params.Lighting.ShadowMainStrength = ResolveFloat(UnityMaterial, TEXT("_ShadowMainStrength"), Params.Lighting.ShadowMainStrength);
	Params.Lighting.ShadowEnvStrength = ResolveFloat(UnityMaterial, TEXT("_ShadowEnvStrength"), Params.Lighting.ShadowEnvStrength);
	Params.Lighting.ShadowBorder = ResolveFloat(UnityMaterial, TEXT("_ShadowBorder"), Params.Lighting.ShadowBorder);
	Params.Lighting.ShadowBlur = ResolveFloat(UnityMaterial, TEXT("_ShadowBlur"), Params.Lighting.ShadowBlur);
	Params.Lighting.Shadow2ndBorder = ResolveFloat(UnityMaterial, TEXT("_Shadow2ndBorder"), Params.Lighting.Shadow2ndBorder);
	Params.Lighting.Shadow2ndBlur = ResolveFloat(UnityMaterial, TEXT("_Shadow2ndBlur"), Params.Lighting.Shadow2ndBlur);
	Params.Lighting.Shadow2ndNormalStrength = ResolveFloat(UnityMaterial, TEXT("_Shadow2ndNormalStrength"), Params.Lighting.Shadow2ndNormalStrength);
	Params.Lighting.Shadow2ndReceive = ResolveFloat(UnityMaterial, TEXT("_Shadow2ndReceive"), Params.Lighting.Shadow2ndReceive);
	Params.Lighting.Shadow3rdBorder = ResolveFloat(UnityMaterial, TEXT("_Shadow3rdBorder"), Params.Lighting.Shadow3rdBorder);
	Params.Lighting.Shadow3rdBlur = ResolveFloat(UnityMaterial, TEXT("_Shadow3rdBlur"), Params.Lighting.Shadow3rdBlur);
	Params.Lighting.Shadow3rdNormalStrength = ResolveFloat(UnityMaterial, TEXT("_Shadow3rdNormalStrength"), Params.Lighting.Shadow3rdNormalStrength);
	Params.Lighting.Shadow3rdReceive = ResolveFloat(UnityMaterial, TEXT("_Shadow3rdReceive"), Params.Lighting.Shadow3rdReceive);
	Params.Lighting.ShadowStrength = ResolveFloat(UnityMaterial, TEXT("_ShadowStrength"), Params.Lighting.ShadowStrength);
	Params.Lighting.ShadowMaskType = static_cast<ElilToonShadowMaskType>(FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_ShadowMaskType"), static_cast<float>(Params.Lighting.ShadowMaskType))), 0, 2));
	Params.Lighting.ShadowReceive = ResolveFloat(UnityMaterial, TEXT("_ShadowReceive"), Params.Lighting.ShadowReceive);
	Params.Lighting.ShadowFlatBorder = ResolveFloat(UnityMaterial, TEXT("_ShadowFlatBorder"), Params.Lighting.ShadowFlatBorder);
	Params.Lighting.ShadowFlatBlur = ResolveFloat(UnityMaterial, TEXT("_ShadowFlatBlur"), Params.Lighting.ShadowFlatBlur);
	Params.Lighting.ShadowStrengthMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_ShadowStrengthMask"));
	Params.Lighting.ShadowStrengthMaskLOD = ResolveFloat(UnityMaterial, TEXT("_ShadowStrengthMaskLOD"), Params.Lighting.ShadowStrengthMaskLOD);
	Params.Lighting.ShadowBlurMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_ShadowBlurMask"));
	Params.Lighting.ShadowBlurMaskLOD = ResolveFloat(UnityMaterial, TEXT("_ShadowBlurMaskLOD"), Params.Lighting.ShadowBlurMaskLOD);
	Params.Lighting.ShadowBorderMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_ShadowBorderMask"));
	Params.Lighting.ShadowBorderMaskLOD = ResolveFloat(UnityMaterial, TEXT("_ShadowBorderMaskLOD"), Params.Lighting.ShadowBorderMaskLOD);
	Params.Lighting.ShadowAOShift = ResolveColor(UnityMaterial, TEXT("_ShadowAOShift"), Params.Lighting.ShadowAOShift);
	Params.Lighting.ShadowAOShift2 = ResolveColor(UnityMaterial, TEXT("_ShadowAOShift2"), Params.Lighting.ShadowAOShift2);
	Params.Lighting.bShadowPostAO = ResolveFloat(UnityMaterial, TEXT("_ShadowPostAO"), Params.Lighting.bShadowPostAO ? 1.0f : 0.0f) > 0.5f;

	Params.Lighting.bUseRimShade = ResolvelilToonBool(UnityMaterial, TEXT("_UseRimShade"), Params.Lighting.bUseRimShade);

	Params.Normal.bUseBumpMap = ResolvelilToonBool(UnityMaterial, TEXT("_UseBumpMap"), Params.Normal.bUseBumpMap);
	Params.Normal.NormalMap = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_BumpMap"));
	Params.Normal.NormalMap_ST = ResolveST(UnityMaterial, TEXT("_BumpMap"));
	Params.Normal.NormalMapScale = ResolveFloat(UnityMaterial, TEXT("_BumpScale"), Params.Normal.NormalMapScale);
	Params.Normal.bUseBump2ndMap = ResolvelilToonBool(UnityMaterial, TEXT("_UseBump2ndMap"), Params.Normal.bUseBump2ndMap);

	Params.Normal.bUseParallax = ResolvelilToonBool(UnityMaterial, TEXT("_UseParallax"), Params.Normal.bUseParallax);
	Params.Lighting.DistanceFade = ResolveColor(UnityMaterial, TEXT("_DistanceFade"), Params.Lighting.DistanceFade);
}

void TranslateMatCap(const FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params)
{
	Params.MatCap.bUseMatCap = ResolveFeatureToggleWithTextureFallback(UnityMaterial, TEXT("_UseMatCap"), false, { TEXT("_MatCapTex") });
	Params.MatCap.MatCapTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_MatCapTex"));
	Params.MatCap.MatCapTex_ST = ResolveST(UnityMaterial, TEXT("_MatCapTex"));
	Params.MatCap.bMatCapZRotCancel = ResolvelilToonBool(UnityMaterial, TEXT("_MatCapZRotCancel"), Params.MatCap.bMatCapZRotCancel);
	Params.MatCap.bMatCapPerspective = ResolvelilToonBool(UnityMaterial, TEXT("_MatCapPerspective"), Params.MatCap.bMatCapPerspective);
	Params.MatCap.MatCapLod = ResolveFloat(UnityMaterial, TEXT("_MatCapLod"), Params.MatCap.MatCapLod);
	Params.MatCap.MatCapColor = ResolveMaterialColor(UnityMaterial, TEXT("_MatCapColor"), Params.MatCap.MatCapColor);
	Params.MatCap.MatCapBlend = ResolveFloat(UnityMaterial, TEXT("_MatCapBlend"), Params.MatCap.MatCapBlend);
	Params.MatCap.MatCapBlendMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_MatCapBlendMask"));
	Params.MatCap.MatCapBlendMask_ST = ResolveST(UnityMaterial, TEXT("_MatCapBlendMask"));
	// Lite blends the MatCap by _MatCapMul (multiply or add); the other shaders by _MatCapBlendMode.
	if (GetUnitylilToonVariant(UnityMaterial).bLite)
	{
		Params.MatCap.MatCapBlendMode = ResolvelilToonBool(
			UnityMaterial, TEXT("_MatCapMul"), Params.MatCap.MatCapBlendMode == ElilToonBlendOperation::Multiply)
			? ElilToonBlendOperation::Multiply
			: ElilToonBlendOperation::Add;
	}
	else
	{
		Params.MatCap.MatCapBlendMode = ConvertBlendOperation(ResolveFloat(UnityMaterial, TEXT("_MatCapBlendMode"), static_cast<float>(Params.MatCap.MatCapBlendMode)));
	}
	Params.MatCap.MatCapEnableLighting = ResolveFloat(UnityMaterial, TEXT("_MatCapEnableLighting"), Params.MatCap.MatCapEnableLighting);
	Params.MatCap.MatCapShadowMask = ResolveFloat(UnityMaterial, TEXT("_MatCapShadowMask"), Params.MatCap.MatCapShadowMask);
	Params.MatCap.bMatCapApplyTransparency = ResolvelilToonBool(UnityMaterial, TEXT("_MatCapApplyTransparency"), Params.MatCap.bMatCapApplyTransparency);
	Params.MatCap.MatCapMainStrength = ResolveFloat(UnityMaterial, TEXT("_MatCapMainStrength"), Params.MatCap.MatCapMainStrength);
	Params.MatCap.bMatCapBackfaceMask = ResolvelilToonBool(UnityMaterial, TEXT("_MatCapBackfaceMask"), Params.MatCap.bMatCapBackfaceMask);
	Params.MatCap.MatCapNormalStrength = ResolveFloat(UnityMaterial, TEXT("_MatCapNormalStrength"), Params.MatCap.MatCapNormalStrength);
	Params.MatCap.bMatCapCustomNormal = ResolvelilToonBool(UnityMaterial, TEXT("_MatCapCustomNormal"), Params.MatCap.bMatCapCustomNormal);

	Params.MatCap.bUseMatCap2nd = ResolveFeatureToggleWithTextureFallback(UnityMaterial, TEXT("_UseMatCap2nd"), false, { TEXT("_MatCap2ndTex") });

	Params.Reflection.bUseAnisotropy = ResolvelilToonBool(UnityMaterial, TEXT("_UseAnisotropy"), Params.Reflection.bUseAnisotropy);
}

void TranslateRimBacklightReflection(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params)
{
	Params.Rim.bUseRim = ResolveFloat(UnityMaterial, TEXT("_UseRim"), 0.0f) > 0.5f;
	Params.Rim.RimColorTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_RimColorTex"));
	Params.Rim.RimColorTex_ST = ResolveST(UnityMaterial, TEXT("_RimColorTex"));
	Params.Rim.RimColor = ResolveMaterialColor(UnityMaterial, TEXT("_RimColor"), Params.Rim.RimColor);
	Params.Rim.RimIndirColor = ResolveMaterialColor(UnityMaterial, TEXT("_RimIndirColor"), Params.Rim.RimIndirColor);
	Params.Rim.RimNormalStrength = ResolveFloat(UnityMaterial, TEXT("_RimNormalStrength"), Params.Rim.RimNormalStrength);
	Params.Rim.RimMainStrength = ResolveFloat(UnityMaterial, TEXT("_RimMainStrength"), Params.Rim.RimMainStrength);
	Params.Rim.bRimBackfaceMask = ResolvelilToonBool(UnityMaterial, TEXT("_RimBackfaceMask"), Params.Rim.bRimBackfaceMask);
	Params.Rim.RimPower = ResolveFloat(UnityMaterial, TEXT("_RimFresnelPower"), Params.Rim.RimPower);
	Params.Rim.RimBorder = ResolveFloat(UnityMaterial, TEXT("_RimBorder"), Params.Rim.RimBorder);
	Params.Rim.RimBlur = ResolveFloat(UnityMaterial, TEXT("_RimBlur"), Params.Rim.RimBlur);
	Params.Rim.RimEnableLighting = ResolveFloat(UnityMaterial, TEXT("_RimEnableLighting"), Params.Rim.RimEnableLighting);
	Params.Rim.RimShadowMask = ResolveFloat(UnityMaterial, TEXT("_RimShadowMask"), Params.Rim.RimShadowMask);
	Params.Rim.bRimApplyTransparency = ResolvelilToonBool(UnityMaterial, TEXT("_RimApplyTransparency"), Params.Rim.bRimApplyTransparency);
	Params.Rim.RimDirStrength = ResolveFloat(UnityMaterial, TEXT("_RimDirStrength"), Params.Rim.RimDirStrength);
	Params.Rim.RimDirRange = ResolveFloat(UnityMaterial, TEXT("_RimDirRange"), Params.Rim.RimDirRange);
	Params.Rim.RimIndirRange = ResolveFloat(UnityMaterial, TEXT("_RimIndirRange"), Params.Rim.RimIndirRange);
	Params.Rim.RimIndirBorder = ResolveFloat(UnityMaterial, TEXT("_RimIndirBorder"), Params.Rim.RimIndirBorder);
	Params.Rim.RimIndirBlur = ResolveFloat(UnityMaterial, TEXT("_RimIndirBlur"), Params.Rim.RimIndirBlur);
	Params.Rim.RimBlendMode = ConvertBlendOperation(ResolveFloat(UnityMaterial, TEXT("_RimBlendMode"), static_cast<float>(Params.Rim.RimBlendMode)));

	Params.Lighting.bUseBacklight = ResolveFloat(UnityMaterial, TEXT("_UseBacklight"), 0.0f) > 0.5f;

	Params.Reflection.bUseReflection = ResolvelilToonBool(UnityMaterial, TEXT("_UseReflection"), Params.Reflection.bUseReflection);
}
}
