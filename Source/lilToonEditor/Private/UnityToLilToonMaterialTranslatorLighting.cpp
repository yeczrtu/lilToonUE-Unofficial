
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
namespace
{
FString DescribeUnresolvedUnityTextureCube(const FlilToonUnityPackageImportContext& Context, const FString& Guid)
{
	if (const FString* Issue = Context.TextureCubeIssuesByGuid.Find(Guid))
	{
		return *Issue;
	}
	FUnityPackageFileEntry* const* Entry = Context.EntriesByGuid.Find(Guid);
	if (!Entry || !*Entry)
	{
		return FString::Printf(TEXT("The package does not contain the texture (GUID %s)."), *Guid);
	}
	if ((*Entry)->Extension == TEXT("cubemap"))
	{
		return FString::Printf(
			TEXT("%s is a legacy Cubemap asset; only long-lat .hdr and .exr Cube textures become a UTextureCube."),
			*(*Entry)->UnityPath);
	}
	if (Context.TexturesByGuid.Contains(Guid))
	{
		return FString::Printf(TEXT("%s is a 2D texture in Unity (its TextureImporter shape is not Cube)."), *(*Entry)->UnityPath);
	}
	return FString::Printf(
		TEXT("%s is not a Cube texture the importer converts; only long-lat .hdr and .exr Cube textures become a UTextureCube."),
		*(*Entry)->UnityPath);
}
}

void TranslateShadow(const FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params)
{
	Params.Lighting.bUseShadow = ResolvelilToonBool(UnityMaterial, TEXT("_UseShadow"), Params.Lighting.bUseShadow);
	Params.Lighting.ShadowCasterBias = ResolveFloat(
		UnityMaterial,
		TEXT("_lilShadowCasterBias"),
		Params.Lighting.ShadowCasterBias);
	Params.Lighting.ShadowColor1 = ResolveMaterialColor(UnityMaterial, TEXT("_ShadowColor"), Params.Lighting.ShadowColor1);
	Params.Lighting.ShadowColor2 = ResolveMaterialColor(UnityMaterial, TEXT("_Shadow2ndColor"), Params.Lighting.ShadowColor2);
	Params.Lighting.ShadowColor3 = ResolveMaterialColor(UnityMaterial, TEXT("_Shadow3rdColor"), Params.Lighting.ShadowColor3);
	Params.Lighting.ShadowColorType = static_cast<ElilToonShadowColorType>(FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_ShadowColorType"), static_cast<float>(Params.Lighting.ShadowColorType))), 0, 1));
	// _Ramp is declared for other tools; lilToon's passes never sample it.
	MarkUnityPropertiesUsed(UnityMaterial, { TEXT("_Ramp") });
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
	Params.Lighting.RimShadeColor = ResolveMaterialColor(UnityMaterial, TEXT("_RimShadeColor"), Params.Lighting.RimShadeColor);
	Params.Lighting.RimShadeMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_RimShadeMask"));
	Params.Lighting.RimShadeNormalStrength = ResolveFloat(UnityMaterial, TEXT("_RimShadeNormalStrength"), Params.Lighting.RimShadeNormalStrength);
	Params.Lighting.RimShadeBorder = ResolveFloat(UnityMaterial, TEXT("_RimShadeBorder"), Params.Lighting.RimShadeBorder);
	Params.Lighting.RimShadeBlur = ResolveFloat(UnityMaterial, TEXT("_RimShadeBlur"), Params.Lighting.RimShadeBlur);
	Params.Lighting.RimShadeFresnelPower = ResolveFloat(UnityMaterial, TEXT("_RimShadeFresnelPower"), Params.Lighting.RimShadeFresnelPower);

	Params.Normal.bUseBumpMap = ResolvelilToonBool(UnityMaterial, TEXT("_UseBumpMap"), Params.Normal.bUseBumpMap);
	Params.Normal.NormalMap = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_BumpMap"));
	Params.Normal.NormalMap_ST = ResolveST(UnityMaterial, TEXT("_BumpMap"));
	Params.Normal.NormalMapScale = ResolveFloat(UnityMaterial, TEXT("_BumpScale"), Params.Normal.NormalMapScale);
	Params.Normal.bUseBump2ndMap = ResolvelilToonBool(UnityMaterial, TEXT("_UseBump2ndMap"), Params.Normal.bUseBump2ndMap);
	Params.Normal.NormalMap2nd = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_Bump2ndMap"));
	Params.Normal.NormalMap2nd_ST = ResolveST(UnityMaterial, TEXT("_Bump2ndMap"));
	Params.Normal.NormalMap2ndUVMode = ConvertUVMode(ResolveFloat(UnityMaterial, TEXT("_Bump2ndMap_UVMode"), static_cast<float>(Params.Normal.NormalMap2ndUVMode)), 3);
	Params.Normal.NormalMap2ndScale = ResolveFloat(UnityMaterial, TEXT("_Bump2ndScale"), Params.Normal.NormalMap2ndScale);
	Params.Normal.NormalMap2ndScaleMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_Bump2ndScaleMask"));
	Params.Normal.NormalMap2ndScaleMask_ST = ResolveST(UnityMaterial, TEXT("_Bump2ndScaleMask"));

	Params.Normal.bUseParallax = ResolvelilToonBool(UnityMaterial, TEXT("_UseParallax"), Params.Normal.bUseParallax);
	Params.Normal.bUsePOM = ResolvelilToonBool(UnityMaterial, TEXT("_UsePOM"), Params.Normal.bUsePOM);
	Params.Normal.ParallaxMap = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_ParallaxMap"));
	Params.Normal.Parallax = ResolveFloat(UnityMaterial, TEXT("_Parallax"), Params.Normal.Parallax);
	Params.Normal.ParallaxOffset = ResolveFloat(UnityMaterial, TEXT("_ParallaxOffset"), Params.Normal.ParallaxOffset);
	Params.Lighting.DistanceFadeMode = ConvertDistanceFadeMode(ResolveFloat(UnityMaterial, TEXT("_DistanceFadeMode"), static_cast<float>(Params.Lighting.DistanceFadeMode)));
	Params.Lighting.DistanceFade = ResolveUnityDistanceFade(UnityMaterial, TEXT("_DistanceFade"), Params.Lighting.DistanceFade);
	Params.Lighting.DistanceFadeColor = ResolveMaterialColor(UnityMaterial, TEXT("_DistanceFadeColor"), Params.Lighting.DistanceFadeColor);
	Params.Lighting.DistanceFadeRimColor = ResolveMaterialColor(UnityMaterial, TEXT("_DistanceFadeRimColor"), Params.Lighting.DistanceFadeRimColor);
	Params.Lighting.DistanceFadeRimFresnelPower = ResolveFloat(UnityMaterial, TEXT("_DistanceFadeRimFresnelPower"), Params.Lighting.DistanceFadeRimFresnelPower);

}

void TranslateMatCap(const FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params)
{
	Params.MatCap.bUseMatCap = ResolveFeatureToggleWithTextureFallback(UnityMaterial, TEXT("_UseMatCap"), false, { TEXT("_MatCapTex") });
	Params.MatCap.MatCapTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_MatCapTex"));
	Params.MatCap.MatCapTex_ST = ResolveST(UnityMaterial, TEXT("_MatCapTex"));
	Params.MatCap.MatCapBlendUV1 = ResolveColor(UnityMaterial, TEXT("_MatCapBlendUV1"), Params.MatCap.MatCapBlendUV1);
	Params.MatCap.bMatCapZRotCancel = ResolvelilToonBool(UnityMaterial, TEXT("_MatCapZRotCancel"), Params.MatCap.bMatCapZRotCancel);
	Params.MatCap.bMatCapPerspective = ResolvelilToonBool(UnityMaterial, TEXT("_MatCapPerspective"), Params.MatCap.bMatCapPerspective);
	Params.MatCap.MatCapVRParallaxStrength = ResolveFloat(UnityMaterial, TEXT("_MatCapVRParallaxStrength"), Params.MatCap.MatCapVRParallaxStrength);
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
	Params.MatCap.MatCapBumpMap = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_MatCapBumpMap"));
	Params.MatCap.MatCapBumpMap_ST = ResolveST(UnityMaterial, TEXT("_MatCapBumpMap"));
	Params.MatCap.MatCapBumpScale = ResolveFloat(UnityMaterial, TEXT("_MatCapBumpScale"), Params.MatCap.MatCapBumpScale);

	Params.MatCap.bUseMatCap2nd = ResolveFeatureToggleWithTextureFallback(UnityMaterial, TEXT("_UseMatCap2nd"), false, { TEXT("_MatCap2ndTex") });
	Params.MatCap.MatCap2ndTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_MatCap2ndTex"));
	Params.MatCap.MatCap2ndTex_ST = ResolveST(UnityMaterial, TEXT("_MatCap2ndTex"));
	Params.MatCap.MatCap2ndBlendUV1 = ResolveColor(UnityMaterial, TEXT("_MatCap2ndBlendUV1"), Params.MatCap.MatCap2ndBlendUV1);
	Params.MatCap.bMatCap2ndZRotCancel = ResolvelilToonBool(UnityMaterial, TEXT("_MatCap2ndZRotCancel"), Params.MatCap.bMatCap2ndZRotCancel);
	Params.MatCap.bMatCap2ndPerspective = ResolvelilToonBool(UnityMaterial, TEXT("_MatCap2ndPerspective"), Params.MatCap.bMatCap2ndPerspective);
	Params.MatCap.MatCap2ndVRParallaxStrength = ResolveFloat(UnityMaterial, TEXT("_MatCap2ndVRParallaxStrength"), Params.MatCap.MatCap2ndVRParallaxStrength);
	Params.MatCap.MatCap2ndLod = ResolveFloat(UnityMaterial, TEXT("_MatCap2ndLod"), Params.MatCap.MatCap2ndLod);
	Params.MatCap.MatCap2ndColor = ResolveMaterialColor(UnityMaterial, TEXT("_MatCap2ndColor"), Params.MatCap.MatCap2ndColor);
	Params.MatCap.MatCap2ndBlend = ResolveFloat(UnityMaterial, TEXT("_MatCap2ndBlend"), Params.MatCap.MatCap2ndBlend);
	Params.MatCap.MatCap2ndBlendMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_MatCap2ndBlendMask"));
	Params.MatCap.MatCap2ndBlendMask_ST = ResolveST(UnityMaterial, TEXT("_MatCap2ndBlendMask"));
	Params.MatCap.MatCap2ndBlendMode = ConvertBlendOperation(ResolveFloat(UnityMaterial, TEXT("_MatCap2ndBlendMode"), static_cast<float>(Params.MatCap.MatCap2ndBlendMode)));
	Params.MatCap.MatCap2ndEnableLighting = ResolveFloat(UnityMaterial, TEXT("_MatCap2ndEnableLighting"), Params.MatCap.MatCap2ndEnableLighting);
	Params.MatCap.MatCap2ndShadowMask = ResolveFloat(UnityMaterial, TEXT("_MatCap2ndShadowMask"), Params.MatCap.MatCap2ndShadowMask);
	Params.MatCap.bMatCap2ndApplyTransparency = ResolvelilToonBool(UnityMaterial, TEXT("_MatCap2ndApplyTransparency"), Params.MatCap.bMatCap2ndApplyTransparency);
	Params.MatCap.MatCap2ndMainStrength = ResolveFloat(UnityMaterial, TEXT("_MatCap2ndMainStrength"), Params.MatCap.MatCap2ndMainStrength);
	Params.MatCap.bMatCap2ndBackfaceMask = ResolvelilToonBool(UnityMaterial, TEXT("_MatCap2ndBackfaceMask"), Params.MatCap.bMatCap2ndBackfaceMask);
	Params.MatCap.MatCap2ndNormalStrength = ResolveFloat(UnityMaterial, TEXT("_MatCap2ndNormalStrength"), Params.MatCap.MatCap2ndNormalStrength);
	Params.MatCap.bMatCap2ndCustomNormal = ResolvelilToonBool(UnityMaterial, TEXT("_MatCap2ndCustomNormal"), Params.MatCap.bMatCap2ndCustomNormal);
	Params.MatCap.MatCap2ndBumpMap = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_MatCap2ndBumpMap"));
	Params.MatCap.MatCap2ndBumpMap_ST = ResolveST(UnityMaterial, TEXT("_MatCap2ndBumpMap"));
	Params.MatCap.MatCap2ndBumpScale = ResolveFloat(UnityMaterial, TEXT("_MatCap2ndBumpScale"), Params.MatCap.MatCap2ndBumpScale);

	Params.Reflection.bUseAnisotropy = ResolvelilToonBool(UnityMaterial, TEXT("_UseAnisotropy"), Params.Reflection.bUseAnisotropy);
	Params.Reflection.AnisotropyTangentMap = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_AnisotropyTangentMap"));
	Params.Reflection.AnisotropyTangentMap_ST = ResolveST(UnityMaterial, TEXT("_AnisotropyTangentMap"));
	Params.Reflection.AnisotropyScale = ResolveFloat(UnityMaterial, TEXT("_AnisotropyScale"), Params.Reflection.AnisotropyScale);
	Params.Reflection.AnisotropyScaleMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_AnisotropyScaleMask"));
	Params.Reflection.AnisotropyScaleMask_ST = ResolveST(UnityMaterial, TEXT("_AnisotropyScaleMask"));
	Params.Reflection.AnisotropyTangentWidth = ResolveFloat(UnityMaterial, TEXT("_AnisotropyTangentWidth"), Params.Reflection.AnisotropyTangentWidth);
	Params.Reflection.AnisotropyBitangentWidth = ResolveFloat(UnityMaterial, TEXT("_AnisotropyBitangentWidth"), Params.Reflection.AnisotropyBitangentWidth);
	Params.Reflection.AnisotropyShift = ResolveFloat(UnityMaterial, TEXT("_AnisotropyShift"), Params.Reflection.AnisotropyShift);
	Params.Reflection.AnisotropyShiftNoiseScale = ResolveFloat(UnityMaterial, TEXT("_AnisotropyShiftNoiseScale"), Params.Reflection.AnisotropyShiftNoiseScale);
	Params.Reflection.AnisotropySpecularStrength = ResolveFloat(UnityMaterial, TEXT("_AnisotropySpecularStrength"), Params.Reflection.AnisotropySpecularStrength);
	Params.Reflection.Anisotropy2ndTangentWidth = ResolveFloat(UnityMaterial, TEXT("_Anisotropy2ndTangentWidth"), Params.Reflection.Anisotropy2ndTangentWidth);
	Params.Reflection.Anisotropy2ndBitangentWidth = ResolveFloat(UnityMaterial, TEXT("_Anisotropy2ndBitangentWidth"), Params.Reflection.Anisotropy2ndBitangentWidth);
	Params.Reflection.Anisotropy2ndShift = ResolveFloat(UnityMaterial, TEXT("_Anisotropy2ndShift"), Params.Reflection.Anisotropy2ndShift);
	Params.Reflection.Anisotropy2ndShiftNoiseScale = ResolveFloat(UnityMaterial, TEXT("_Anisotropy2ndShiftNoiseScale"), Params.Reflection.Anisotropy2ndShiftNoiseScale);
	Params.Reflection.Anisotropy2ndSpecularStrength = ResolveFloat(UnityMaterial, TEXT("_Anisotropy2ndSpecularStrength"), Params.Reflection.Anisotropy2ndSpecularStrength);
	Params.Reflection.AnisotropyShiftNoiseMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_AnisotropyShiftNoiseMask"));
	Params.Reflection.AnisotropyShiftNoiseMask_ST = ResolveST(UnityMaterial, TEXT("_AnisotropyShiftNoiseMask"));
	Params.Reflection.bAnisotropy2Reflection = ResolvelilToonBool(UnityMaterial, TEXT("_Anisotropy2Reflection"), Params.Reflection.bAnisotropy2Reflection);
	Params.Reflection.bAnisotropy2MatCap = ResolvelilToonBool(UnityMaterial, TEXT("_Anisotropy2MatCap"), Params.Reflection.bAnisotropy2MatCap);
	Params.Reflection.bAnisotropy2MatCap2nd = ResolvelilToonBool(UnityMaterial, TEXT("_Anisotropy2MatCap2nd"), Params.Reflection.bAnisotropy2MatCap2nd);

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
	Params.Rim.RimVRParallaxStrength = ResolveFloat(UnityMaterial, TEXT("_RimVRParallaxStrength"), Params.Rim.RimVRParallaxStrength);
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

	Params.Lighting.EnvRimBorder = ResolveFloat(UnityMaterial, TEXT("_EnvRimBorder"), Params.Lighting.EnvRimBorder);
	Params.Lighting.EnvRimBlur = ResolveFloat(UnityMaterial, TEXT("_EnvRimBlur"), Params.Lighting.EnvRimBlur);

	Params.Lighting.bUseBacklight = ResolveFloat(UnityMaterial, TEXT("_UseBacklight"), 0.0f) > 0.5f;
	Params.Lighting.BacklightColor = ResolveMaterialColor(UnityMaterial, TEXT("_BacklightColor"), Params.Lighting.BacklightColor);
	Params.Lighting.BacklightColorTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_BacklightColorTex"));
	Params.Lighting.BacklightColorTex_ST = ResolveST(UnityMaterial, TEXT("_BacklightColorTex"));
	Params.Lighting.BacklightMainStrength = ResolveFloat(UnityMaterial, TEXT("_BacklightMainStrength"), Params.Lighting.BacklightMainStrength);
	Params.Lighting.BacklightNormalStrength = ResolveFloat(UnityMaterial, TEXT("_BacklightNormalStrength"), Params.Lighting.BacklightNormalStrength);
	Params.Lighting.BacklightBorder = ResolveFloat(UnityMaterial, TEXT("_BacklightBorder"), Params.Lighting.BacklightBorder);
	Params.Lighting.BacklightBlur = ResolveFloat(UnityMaterial, TEXT("_BacklightBlur"), Params.Lighting.BacklightBlur);
	Params.Lighting.BacklightDirectivity = ResolveFloat(UnityMaterial, TEXT("_BacklightDirectivity"), Params.Lighting.BacklightDirectivity);
	Params.Lighting.BacklightViewStrength = ResolveFloat(UnityMaterial, TEXT("_BacklightViewStrength"), Params.Lighting.BacklightViewStrength);
	Params.Lighting.bBacklightReceiveShadow = ResolveFloat(UnityMaterial, TEXT("_BacklightReceiveShadow"), Params.Lighting.bBacklightReceiveShadow ? 1.0f : 0.0f) > 0.5f;
	Params.Lighting.bBacklightBackfaceMask = ResolveFloat(UnityMaterial, TEXT("_BacklightBackfaceMask"), Params.Lighting.bBacklightBackfaceMask ? 1.0f : 0.0f) > 0.5f;

	Params.Reflection.bUseReflection = ResolvelilToonBool(UnityMaterial, TEXT("_UseReflection"), Params.Reflection.bUseReflection);
	Params.Reflection.ReflectionColor = ResolveMaterialColor(UnityMaterial, TEXT("_ReflectionColor"), Params.Reflection.ReflectionColor);
	Params.Reflection.ReflectionColorTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_ReflectionColorTex"));
	Params.Reflection.ReflectionColorTex_ST = ResolveST(UnityMaterial, TEXT("_ReflectionColorTex"));
	Params.Reflection.ReflectionCubeTex = ResolveTextureCubeAndMark(Context, UnityMaterial, TEXT("_ReflectionCubeTex"));
	// lilToon serializes the slot even when it is empty; only a referenced Cube that did not
	// become a UTextureCube needs a warning.
	const FUnityTexEnvLite* ReflectionCubeTexEnv = UnityMaterial.Textures.Find(TEXT("_ReflectionCubeTex"));
	if (ReflectionCubeTexEnv && ReflectionCubeTexEnv->Texture.IsValid() && !Params.Reflection.ReflectionCubeTex)
	{
		const FString& CubeGuid = ReflectionCubeTexEnv->Texture.Guid;
		FUnityPackageFileEntry* const* CubeEntry = Context.EntriesByGuid.Find(CubeGuid);
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("ReflectionCubeUnsupported"),
			FString::Printf(
				TEXT("%s: _ReflectionCubeTex は TextureCube として import できなかったため、UE scene reflection fallback を使用します。%s"),
				*UnityMaterial.Name,
				*DescribeUnresolvedUnityTextureCube(Context, CubeGuid)),
			CubeGuid,
			CubeEntry && *CubeEntry ? (*CubeEntry)->UnityPath : FString());
	}
	Params.Reflection.ReflectionCubeColor = ResolveMaterialColor(UnityMaterial, TEXT("_ReflectionCubeColor"), Params.Reflection.ReflectionCubeColor);
	Params.Reflection.bReflectionCubeOverride = ResolvelilToonBool(UnityMaterial, TEXT("_ReflectionCubeOverride"), Params.Reflection.bReflectionCubeOverride);
	Params.Reflection.ReflectionCubeEnableLighting = ResolveFloat(UnityMaterial, TEXT("_ReflectionCubeEnableLighting"), Params.Reflection.ReflectionCubeEnableLighting);
	Params.Reflection.bApplyReflection = ResolvelilToonBool(UnityMaterial, TEXT("_ApplyReflection"), Params.Reflection.bApplyReflection);
	Params.Reflection.ReflectionBlendMode = ConvertBlendOperation(ResolveFloat(UnityMaterial, TEXT("_ReflectionBlendMode"), static_cast<float>(Params.Reflection.ReflectionBlendMode)));
	Params.Reflection.ReflectionNormalStrength = ResolveFloat(UnityMaterial, TEXT("_ReflectionNormalStrength"), Params.Reflection.ReflectionNormalStrength);
	Params.Reflection.bReflectionApplyTransparency = ResolvelilToonBool(UnityMaterial, TEXT("_ReflectionApplyTransparency"), Params.Reflection.bReflectionApplyTransparency);
	Params.Reflection.bApplySpecular = ResolvelilToonBool(UnityMaterial, TEXT("_ApplySpecular"), Params.Reflection.bApplySpecular);
	Params.Reflection.bApplySpecularFA = ResolvelilToonBool(UnityMaterial, TEXT("_ApplySpecularFA"), Params.Reflection.bApplySpecularFA);
	Params.Reflection.bSpecularToon = ResolvelilToonBool(UnityMaterial, TEXT("_SpecularToon"), Params.Reflection.bSpecularToon);
	Params.Reflection.SpecularNormalStrength = ResolveFloat(UnityMaterial, TEXT("_SpecularNormalStrength"), Params.Reflection.SpecularNormalStrength);
	Params.Reflection.SpecularBorder = ResolveFloat(UnityMaterial, TEXT("_SpecularBorder"), Params.Reflection.SpecularBorder);
	Params.Reflection.SpecularBlur = ResolveFloat(UnityMaterial, TEXT("_SpecularBlur"), Params.Reflection.SpecularBlur);
	Params.Reflection.Smoothness = ResolveFloat(UnityMaterial, TEXT("_Smoothness"), Params.Reflection.Smoothness);
	Params.Reflection.SmoothnessTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_SmoothnessTex"));
	Params.Reflection.SmoothnessTex_ST = ResolveST(UnityMaterial, TEXT("_SmoothnessTex"));
	Params.Reflection.GSAAStrength = ResolveFloat(UnityMaterial, TEXT("_GSAAStrength"), Params.Reflection.GSAAStrength);
	Params.Reflection.Metallic = ResolveFloat(UnityMaterial, TEXT("_Metallic"), Params.Reflection.Metallic);
	Params.Reflection.MetallicGlossMap = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_MetallicGlossMap"));
	Params.Reflection.MetallicGlossMap_ST = ResolveST(UnityMaterial, TEXT("_MetallicGlossMap"));
	Params.Reflection.Reflectance = ResolveFloat(UnityMaterial, TEXT("_Reflectance"), Params.Reflection.Reflectance);

}

}
