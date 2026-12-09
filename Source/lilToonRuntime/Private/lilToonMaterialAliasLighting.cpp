#include "lilToonMaterialAliasSync.h"
#include "lilToonUnityRenderState.h"

#if WITH_EDITOR
namespace lilToon::MaterialAliases
{
void FUnityAliasSynchronizer::SynchronizeLighting()
{
	SyncBool(TEXT("_UseShadow"), SyncedParameters.Lighting.bUseShadow);
	SyncColor(TEXT("_ShadowColor"), SyncedParameters.Lighting.ShadowColor1);
	SyncTexture2D(TEXT("_ShadowColorTex"), SyncedParameters.Lighting.ShadowColorTex);
	SyncColor(TEXT("_Shadow2ndColor"), SyncedParameters.Lighting.ShadowColor2);
	SyncTexture2D(TEXT("_Shadow2ndColorTex"), SyncedParameters.Lighting.Shadow2ndColorTex);
	SyncColor(TEXT("_Shadow3rdColor"), SyncedParameters.Lighting.ShadowColor3);
	SyncTexture2D(TEXT("_Shadow3rdColorTex"), SyncedParameters.Lighting.Shadow3rdColorTex);
	SyncColor(TEXT("_ShadowBorderColor"), SyncedParameters.Lighting.ShadowBorderColor);
	SyncScalar(TEXT("_ShadowNormalStrength"), SyncedParameters.Lighting.ShadowNormalStrength);
	SyncScalar(TEXT("_ShadowBorderRange"), SyncedParameters.Lighting.ShadowBorderRange);
	SyncScalar(TEXT("_BackfaceForceShadow"), SyncedParameters.Lighting.BackfaceForceShadow);
	SyncScalar(TEXT("_ShadowMainStrength"), SyncedParameters.Lighting.ShadowMainStrength);
	SyncScalar(TEXT("_ShadowEnvStrength"), SyncedParameters.Lighting.ShadowEnvStrength);
	SyncScalar(TEXT("_ShadowBorder"), SyncedParameters.Lighting.ShadowBorder);
	SyncScalar(TEXT("_ShadowBlur"), SyncedParameters.Lighting.ShadowBlur);
	SyncScalar(TEXT("_Shadow2ndBorder"), SyncedParameters.Lighting.Shadow2ndBorder);
	SyncScalar(TEXT("_Shadow2ndBlur"), SyncedParameters.Lighting.Shadow2ndBlur);
	SyncScalar(TEXT("_Shadow2ndNormalStrength"), SyncedParameters.Lighting.Shadow2ndNormalStrength);
	SyncScalar(TEXT("_Shadow2ndReceive"), SyncedParameters.Lighting.Shadow2ndReceive);
	SyncScalar(TEXT("_Shadow3rdBorder"), SyncedParameters.Lighting.Shadow3rdBorder);
	SyncScalar(TEXT("_Shadow3rdBlur"), SyncedParameters.Lighting.Shadow3rdBlur);
	SyncScalar(TEXT("_Shadow3rdNormalStrength"), SyncedParameters.Lighting.Shadow3rdNormalStrength);
	SyncScalar(TEXT("_Shadow3rdReceive"), SyncedParameters.Lighting.Shadow3rdReceive);
	SyncScalar(TEXT("_ShadowStrength"), SyncedParameters.Lighting.ShadowStrength);
	SyncScalar(TEXT("_ShadowReceive"), SyncedParameters.Lighting.ShadowReceive);
	SyncScalar(TEXT("_ShadowFlatBorder"), SyncedParameters.Lighting.ShadowFlatBorder);
	SyncScalar(TEXT("_ShadowFlatBlur"), SyncedParameters.Lighting.ShadowFlatBlur);
	SyncTexture2D(TEXT("_ShadowStrengthMask"), SyncedParameters.Lighting.ShadowStrengthMask);
	SyncScalar(TEXT("_ShadowStrengthMaskLOD"), SyncedParameters.Lighting.ShadowStrengthMaskLOD);
	SyncTexture2D(TEXT("_ShadowBlurMask"), SyncedParameters.Lighting.ShadowBlurMask);
	SyncScalar(TEXT("_ShadowBlurMaskLOD"), SyncedParameters.Lighting.ShadowBlurMaskLOD);
	SyncTexture2D(TEXT("_ShadowBorderMask"), SyncedParameters.Lighting.ShadowBorderMask);
	SyncScalar(TEXT("_ShadowBorderMaskLOD"), SyncedParameters.Lighting.ShadowBorderMaskLOD);
	SyncColor(TEXT("_ShadowAOShift"), SyncedParameters.Lighting.ShadowAOShift);
	SyncColor(TEXT("_ShadowAOShift2"), SyncedParameters.Lighting.ShadowAOShift2);
	SyncBool(TEXT("_ShadowPostAO"), SyncedParameters.Lighting.bShadowPostAO);
	float ShadowColorTypeValue = 0.0f;
	if (ReadScalar(TEXT("_ShadowColorType"), ShadowColorTypeValue))
	{
		const ElilToonShadowColorType NewValue = static_cast<ElilToonShadowColorType>(FMath::Clamp(FMath::RoundToInt(ShadowColorTypeValue), 0, 1));
		if (SyncedParameters.Lighting.ShadowColorType != NewValue)
		{
			SyncedParameters.Lighting.ShadowColorType = NewValue;
			bChanged = true;
		}
	}
	float ShadowMaskTypeValue = 0.0f;
	if (ReadScalar(TEXT("_ShadowMaskType"), ShadowMaskTypeValue))
	{
		const ElilToonShadowMaskType NewValue = static_cast<ElilToonShadowMaskType>(FMath::Clamp(FMath::RoundToInt(ShadowMaskTypeValue), 0, 2));
		if (SyncedParameters.Lighting.ShadowMaskType != NewValue)
		{
			SyncedParameters.Lighting.ShadowMaskType = NewValue;
			bChanged = true;
		}
	}

	SyncBool(TEXT("_UseRimShade"), SyncedParameters.Lighting.bUseRimShade);
	SyncColor(TEXT("_RimShadeColor"), SyncedParameters.Lighting.RimShadeColor);
	SyncTexture2D(TEXT("_RimShadeMask"), SyncedParameters.Lighting.RimShadeMask);
	SyncScalar(TEXT("_RimShadeNormalStrength"), SyncedParameters.Lighting.RimShadeNormalStrength);
	SyncScalar(TEXT("_RimShadeBorder"), SyncedParameters.Lighting.RimShadeBorder);
	SyncScalar(TEXT("_RimShadeBlur"), SyncedParameters.Lighting.RimShadeBlur);
	SyncScalar(TEXT("_RimShadeFresnelPower"), SyncedParameters.Lighting.RimShadeFresnelPower);

	SyncBool(TEXT("_UseBumpMap"), SyncedParameters.Normal.bUseBumpMap);
	SyncTexture2D(TEXT("_BumpMap"), SyncedParameters.Normal.NormalMap);
	SyncColor(TEXT("_BumpMap_ST"), SyncedParameters.Normal.NormalMap_ST);
	SyncScalar(TEXT("_BumpScale"), SyncedParameters.Normal.NormalMapScale);
	SyncBool(TEXT("_UseBump2ndMap"), SyncedParameters.Normal.bUseBump2ndMap);
	SyncTexture2D(TEXT("_Bump2ndMap"), SyncedParameters.Normal.NormalMap2nd);
	SyncColor(TEXT("_Bump2ndMap_ST"), SyncedParameters.Normal.NormalMap2nd_ST);
	SyncUVMode(TEXT("_Bump2ndMap_UVMode"), SyncedParameters.Normal.NormalMap2ndUVMode, 3);
	SyncScalar(TEXT("_Bump2ndScale"), SyncedParameters.Normal.NormalMap2ndScale);
	SyncTexture2D(TEXT("_Bump2ndScaleMask"), SyncedParameters.Normal.NormalMap2ndScaleMask);
	SyncColor(TEXT("_Bump2ndScaleMask_ST"), SyncedParameters.Normal.NormalMap2ndScaleMask_ST);

	SyncBool(TEXT("_UseParallax"), SyncedParameters.Normal.bUseParallax);
	SyncBool(TEXT("_UsePOM"), SyncedParameters.Normal.bUsePOM);
	SyncTexture2D(TEXT("_ParallaxMap"), SyncedParameters.Normal.ParallaxMap);
	SyncScalar(TEXT("_Parallax"), SyncedParameters.Normal.Parallax);
	SyncScalar(TEXT("_ParallaxOffset"), SyncedParameters.Normal.ParallaxOffset);
	SyncDistanceFadeMode(TEXT("_DistanceFadeMode"), SyncedParameters.Lighting.DistanceFadeMode);

	SyncBool(TEXT("_UseMatCap"), SyncedParameters.MatCap.bUseMatCap);
	SyncTexture2D(TEXT("_MatCapTex"), SyncedParameters.MatCap.MatCapTex);
	SyncColor(TEXT("_MatCapTex_ST"), SyncedParameters.MatCap.MatCapTex_ST);
	SyncColor(TEXT("_MatCapBlendUV1"), SyncedParameters.MatCap.MatCapBlendUV1);
	SyncBool(TEXT("_MatCapZRotCancel"), SyncedParameters.MatCap.bMatCapZRotCancel);
	SyncBool(TEXT("_MatCapPerspective"), SyncedParameters.MatCap.bMatCapPerspective);
	SyncScalar(TEXT("_MatCapVRParallaxStrength"), SyncedParameters.MatCap.MatCapVRParallaxStrength);
	SyncScalar(TEXT("_MatCapLod"), SyncedParameters.MatCap.MatCapLod);
	SyncColor(TEXT("_MatCapColor"), SyncedParameters.MatCap.MatCapColor);
	SyncScalar(TEXT("_MatCapBlend"), SyncedParameters.MatCap.MatCapBlend);
	SyncTexture2D(TEXT("_MatCapBlendMask"), SyncedParameters.MatCap.MatCapBlendMask);
	SyncColor(TEXT("_MatCapBlendMask_ST"), SyncedParameters.MatCap.MatCapBlendMask_ST);
	// Lite blends the MatCap by _MatCapMul (multiply or add); the other shaders by _MatCapBlendMode.
	if (SyncedParameters.Import.ShaderProfile == ElilToonShaderProfile::Lite)
	{
		float MatCapMul = 0.0f;
		if (ReadScalar(TEXT("_MatCapMul"), MatCapMul))
		{
			const ElilToonBlendOperation NewValue = MatCapMul > 0.5f ? ElilToonBlendOperation::Multiply : ElilToonBlendOperation::Add;
			if (SyncedParameters.MatCap.MatCapBlendMode != NewValue)
			{
				SyncedParameters.MatCap.MatCapBlendMode = NewValue;
				bChanged = true;
			}
		}
	}
	else
	{
		SyncBlendOperation(TEXT("_MatCapBlendMode"), SyncedParameters.MatCap.MatCapBlendMode);
	}
	SyncScalar(TEXT("_MatCapEnableLighting"), SyncedParameters.MatCap.MatCapEnableLighting);
	SyncScalar(TEXT("_MatCapShadowMask"), SyncedParameters.MatCap.MatCapShadowMask);
	SyncBool(TEXT("_MatCapApplyTransparency"), SyncedParameters.MatCap.bMatCapApplyTransparency);
	SyncScalar(TEXT("_MatCapMainStrength"), SyncedParameters.MatCap.MatCapMainStrength);
	SyncBool(TEXT("_MatCapBackfaceMask"), SyncedParameters.MatCap.bMatCapBackfaceMask);
	SyncScalar(TEXT("_MatCapNormalStrength"), SyncedParameters.MatCap.MatCapNormalStrength);
	SyncBool(TEXT("_MatCapCustomNormal"), SyncedParameters.MatCap.bMatCapCustomNormal);
	SyncTexture2D(TEXT("_MatCapBumpMap"), SyncedParameters.MatCap.MatCapBumpMap);
	SyncColor(TEXT("_MatCapBumpMap_ST"), SyncedParameters.MatCap.MatCapBumpMap_ST);
	SyncScalar(TEXT("_MatCapBumpScale"), SyncedParameters.MatCap.MatCapBumpScale);
	SyncBool(TEXT("_UseMatCap2nd"), SyncedParameters.MatCap.bUseMatCap2nd);
	SyncTexture2D(TEXT("_MatCap2ndTex"), SyncedParameters.MatCap.MatCap2ndTex);
	SyncColor(TEXT("_MatCap2ndTex_ST"), SyncedParameters.MatCap.MatCap2ndTex_ST);
	SyncColor(TEXT("_MatCap2ndBlendUV1"), SyncedParameters.MatCap.MatCap2ndBlendUV1);
	SyncBool(TEXT("_MatCap2ndZRotCancel"), SyncedParameters.MatCap.bMatCap2ndZRotCancel);
	SyncBool(TEXT("_MatCap2ndPerspective"), SyncedParameters.MatCap.bMatCap2ndPerspective);
	SyncScalar(TEXT("_MatCap2ndVRParallaxStrength"), SyncedParameters.MatCap.MatCap2ndVRParallaxStrength);
	SyncScalar(TEXT("_MatCap2ndLod"), SyncedParameters.MatCap.MatCap2ndLod);
	SyncColor(TEXT("_MatCap2ndColor"), SyncedParameters.MatCap.MatCap2ndColor);
	SyncScalar(TEXT("_MatCap2ndBlend"), SyncedParameters.MatCap.MatCap2ndBlend);
	SyncTexture2D(TEXT("_MatCap2ndBlendMask"), SyncedParameters.MatCap.MatCap2ndBlendMask);
	SyncColor(TEXT("_MatCap2ndBlendMask_ST"), SyncedParameters.MatCap.MatCap2ndBlendMask_ST);
	SyncBlendOperation(TEXT("_MatCap2ndBlendMode"), SyncedParameters.MatCap.MatCap2ndBlendMode);
	SyncScalar(TEXT("_MatCap2ndEnableLighting"), SyncedParameters.MatCap.MatCap2ndEnableLighting);
	SyncScalar(TEXT("_MatCap2ndShadowMask"), SyncedParameters.MatCap.MatCap2ndShadowMask);
	SyncBool(TEXT("_MatCap2ndApplyTransparency"), SyncedParameters.MatCap.bMatCap2ndApplyTransparency);
	SyncScalar(TEXT("_MatCap2ndMainStrength"), SyncedParameters.MatCap.MatCap2ndMainStrength);
	SyncBool(TEXT("_MatCap2ndBackfaceMask"), SyncedParameters.MatCap.bMatCap2ndBackfaceMask);
	SyncScalar(TEXT("_MatCap2ndNormalStrength"), SyncedParameters.MatCap.MatCap2ndNormalStrength);
	SyncBool(TEXT("_MatCap2ndCustomNormal"), SyncedParameters.MatCap.bMatCap2ndCustomNormal);
	SyncTexture2D(TEXT("_MatCap2ndBumpMap"), SyncedParameters.MatCap.MatCap2ndBumpMap);
	SyncColor(TEXT("_MatCap2ndBumpMap_ST"), SyncedParameters.MatCap.MatCap2ndBumpMap_ST);
	SyncScalar(TEXT("_MatCap2ndBumpScale"), SyncedParameters.MatCap.MatCap2ndBumpScale);

	SyncBool(TEXT("_UseAnisotropy"), SyncedParameters.Reflection.bUseAnisotropy);
	SyncTexture2D(TEXT("_AnisotropyTangentMap"), SyncedParameters.Reflection.AnisotropyTangentMap);
	SyncColor(TEXT("_AnisotropyTangentMap_ST"), SyncedParameters.Reflection.AnisotropyTangentMap_ST);
	SyncScalar(TEXT("_AnisotropyScale"), SyncedParameters.Reflection.AnisotropyScale);
	SyncTexture2D(TEXT("_AnisotropyScaleMask"), SyncedParameters.Reflection.AnisotropyScaleMask);
	SyncColor(TEXT("_AnisotropyScaleMask_ST"), SyncedParameters.Reflection.AnisotropyScaleMask_ST);
	SyncScalar(TEXT("_AnisotropyTangentWidth"), SyncedParameters.Reflection.AnisotropyTangentWidth);
	SyncScalar(TEXT("_AnisotropyBitangentWidth"), SyncedParameters.Reflection.AnisotropyBitangentWidth);
	SyncScalar(TEXT("_AnisotropyShift"), SyncedParameters.Reflection.AnisotropyShift);
	SyncScalar(TEXT("_AnisotropyShiftNoiseScale"), SyncedParameters.Reflection.AnisotropyShiftNoiseScale);
	SyncScalar(TEXT("_AnisotropySpecularStrength"), SyncedParameters.Reflection.AnisotropySpecularStrength);
	SyncScalar(TEXT("_Anisotropy2ndTangentWidth"), SyncedParameters.Reflection.Anisotropy2ndTangentWidth);
	SyncScalar(TEXT("_Anisotropy2ndBitangentWidth"), SyncedParameters.Reflection.Anisotropy2ndBitangentWidth);
	SyncScalar(TEXT("_Anisotropy2ndShift"), SyncedParameters.Reflection.Anisotropy2ndShift);
	SyncScalar(TEXT("_Anisotropy2ndShiftNoiseScale"), SyncedParameters.Reflection.Anisotropy2ndShiftNoiseScale);
	SyncScalar(TEXT("_Anisotropy2ndSpecularStrength"), SyncedParameters.Reflection.Anisotropy2ndSpecularStrength);
	SyncTexture2D(TEXT("_AnisotropyShiftNoiseMask"), SyncedParameters.Reflection.AnisotropyShiftNoiseMask);
	SyncColor(TEXT("_AnisotropyShiftNoiseMask_ST"), SyncedParameters.Reflection.AnisotropyShiftNoiseMask_ST);
	SyncBool(TEXT("_Anisotropy2Reflection"), SyncedParameters.Reflection.bAnisotropy2Reflection);
	SyncBool(TEXT("_Anisotropy2MatCap"), SyncedParameters.Reflection.bAnisotropy2MatCap);
	SyncBool(TEXT("_Anisotropy2MatCap2nd"), SyncedParameters.Reflection.bAnisotropy2MatCap2nd);

	SyncBool(TEXT("_UseRim"), SyncedParameters.Rim.bUseRim);
	SyncTexture2D(TEXT("_RimColorTex"), SyncedParameters.Rim.RimColorTex);
	SyncColor(TEXT("_RimColorTex_ST"), SyncedParameters.Rim.RimColorTex_ST);
	SyncColor(TEXT("_RimColor"), SyncedParameters.Rim.RimColor);
	SyncColor(TEXT("_RimIndirColor"), SyncedParameters.Rim.RimIndirColor);
	SyncScalar(TEXT("_RimNormalStrength"), SyncedParameters.Rim.RimNormalStrength);
	SyncScalar(TEXT("_RimMainStrength"), SyncedParameters.Rim.RimMainStrength);
	SyncBool(TEXT("_RimBackfaceMask"), SyncedParameters.Rim.bRimBackfaceMask);
	SyncScalar(TEXT("_RimVRParallaxStrength"), SyncedParameters.Rim.RimVRParallaxStrength);
	SyncScalar(TEXT("_RimFresnelPower"), SyncedParameters.Rim.RimPower);
	SyncScalar(TEXT("_RimBorder"), SyncedParameters.Rim.RimBorder);
	SyncScalar(TEXT("_RimBlur"), SyncedParameters.Rim.RimBlur);
	SyncScalar(TEXT("_RimEnableLighting"), SyncedParameters.Rim.RimEnableLighting);
	SyncScalar(TEXT("_RimShadowMask"), SyncedParameters.Rim.RimShadowMask);
	SyncBool(TEXT("_RimApplyTransparency"), SyncedParameters.Rim.bRimApplyTransparency);
	SyncScalar(TEXT("_RimDirStrength"), SyncedParameters.Rim.RimDirStrength);
	SyncScalar(TEXT("_RimDirRange"), SyncedParameters.Rim.RimDirRange);
	SyncScalar(TEXT("_RimIndirRange"), SyncedParameters.Rim.RimIndirRange);
	SyncScalar(TEXT("_RimIndirBorder"), SyncedParameters.Rim.RimIndirBorder);
	SyncScalar(TEXT("_RimIndirBlur"), SyncedParameters.Rim.RimIndirBlur);
	SyncBlendOperation(TEXT("_RimBlendMode"), SyncedParameters.Rim.RimBlendMode);

	SyncScalar(TEXT("_EnvRimBorder"), SyncedParameters.Lighting.EnvRimBorder);
	SyncScalar(TEXT("_EnvRimBlur"), SyncedParameters.Lighting.EnvRimBlur);

	SyncBool(TEXT("_UseBacklight"), SyncedParameters.Lighting.bUseBacklight);
	SyncColor(TEXT("_BacklightColor"), SyncedParameters.Lighting.BacklightColor);
	SyncTexture2D(TEXT("_BacklightColorTex"), SyncedParameters.Lighting.BacklightColorTex);
	SyncColor(TEXT("_BacklightColorTex_ST"), SyncedParameters.Lighting.BacklightColorTex_ST);
	SyncScalar(TEXT("_BacklightMainStrength"), SyncedParameters.Lighting.BacklightMainStrength);
	SyncScalar(TEXT("_BacklightNormalStrength"), SyncedParameters.Lighting.BacklightNormalStrength);
	SyncScalar(TEXT("_BacklightBorder"), SyncedParameters.Lighting.BacklightBorder);
	SyncScalar(TEXT("_BacklightBlur"), SyncedParameters.Lighting.BacklightBlur);
	SyncScalar(TEXT("_BacklightDirectivity"), SyncedParameters.Lighting.BacklightDirectivity);
	SyncScalar(TEXT("_BacklightViewStrength"), SyncedParameters.Lighting.BacklightViewStrength);
	SyncBool(TEXT("_BacklightReceiveShadow"), SyncedParameters.Lighting.bBacklightReceiveShadow);
	SyncBool(TEXT("_BacklightBackfaceMask"), SyncedParameters.Lighting.bBacklightBackfaceMask);

	SyncBool(TEXT("_UseReflection"), SyncedParameters.Reflection.bUseReflection);
	SyncColor(TEXT("_ReflectionColor"), SyncedParameters.Reflection.ReflectionColor);
	SyncTexture2D(TEXT("_ReflectionColorTex"), SyncedParameters.Reflection.ReflectionColorTex);
	SyncColor(TEXT("_ReflectionColorTex_ST"), SyncedParameters.Reflection.ReflectionColorTex_ST);
	SyncTextureCube(TEXT("_ReflectionCubeTex"), SyncedParameters.Reflection.ReflectionCubeTex);
	SyncColor(TEXT("_ReflectionCubeColor"), SyncedParameters.Reflection.ReflectionCubeColor);
	SyncBool(TEXT("_ReflectionCubeOverride"), SyncedParameters.Reflection.bReflectionCubeOverride);
	SyncScalar(TEXT("_ReflectionCubeEnableLighting"), SyncedParameters.Reflection.ReflectionCubeEnableLighting);
	SyncBool(TEXT("_ApplyReflection"), SyncedParameters.Reflection.bApplyReflection);
	SyncBlendOperation(TEXT("_ReflectionBlendMode"), SyncedParameters.Reflection.ReflectionBlendMode);
	SyncScalar(TEXT("_ReflectionNormalStrength"), SyncedParameters.Reflection.ReflectionNormalStrength);
	SyncBool(TEXT("_ReflectionApplyTransparency"), SyncedParameters.Reflection.bReflectionApplyTransparency);
	SyncBool(TEXT("_ApplySpecular"), SyncedParameters.Reflection.bApplySpecular);
	SyncBool(TEXT("_ApplySpecularFA"), SyncedParameters.Reflection.bApplySpecularFA);
	SyncBool(TEXT("_SpecularToon"), SyncedParameters.Reflection.bSpecularToon);
	SyncScalar(TEXT("_SpecularNormalStrength"), SyncedParameters.Reflection.SpecularNormalStrength);
	SyncScalar(TEXT("_SpecularBorder"), SyncedParameters.Reflection.SpecularBorder);
	SyncScalar(TEXT("_SpecularBlur"), SyncedParameters.Reflection.SpecularBlur);
	SyncScalar(TEXT("_Smoothness"), SyncedParameters.Reflection.Smoothness);
	SyncTexture2D(TEXT("_SmoothnessTex"), SyncedParameters.Reflection.SmoothnessTex);
	SyncColor(TEXT("_SmoothnessTex_ST"), SyncedParameters.Reflection.SmoothnessTex_ST);
	SyncScalar(TEXT("_GSAAStrength"), SyncedParameters.Reflection.GSAAStrength);
	SyncScalar(TEXT("_Metallic"), SyncedParameters.Reflection.Metallic);
	SyncTexture2D(TEXT("_MetallicGlossMap"), SyncedParameters.Reflection.MetallicGlossMap);
	SyncColor(TEXT("_MetallicGlossMap_ST"), SyncedParameters.Reflection.MetallicGlossMap_ST);
	SyncScalar(TEXT("_Reflectance"), SyncedParameters.Reflection.Reflectance);

}
}
#endif
