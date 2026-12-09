#include "lilToonMaterialAliasSync.h"
#include "lilToonUnityRenderState.h"

#if WITH_EDITOR
namespace lilToon::MaterialAliases
{
void FUnityAliasSynchronizer::SynchronizeGeometry()
{
	SyncBool(TEXT("_OutlineDisableInVR"), SyncedParameters.Outline.bOutlineDisableInVR);
	SyncTexture2D(TEXT("_OutlineWidthMask"), SyncedParameters.Outline.OutlineWidthMask);
	SyncColor(TEXT("_OutlineWidthMask_ST"), SyncedParameters.Outline.OutlineWidthMask_ST);
	SyncTexture2D(TEXT("_OutlineVectorTex"), SyncedParameters.Outline.OutlineVectorTex);
	SyncUVMode(TEXT("_OutlineVectorUVMode"), SyncedParameters.Outline.OutlineVectorUVMode, 3);
	SyncScalar(TEXT("_OutlineVectorScale"), SyncedParameters.Outline.OutlineVectorScale);
	SyncTexture2D(TEXT("_OutlineTex"), SyncedParameters.Outline.OutlineColorTex);
	SyncColor(TEXT("_OutlineTex_ST"), SyncedParameters.Outline.OutlineColorTex_ST);
	SyncColor(TEXT("_OutlineTex_ScrollRotate"), SyncedParameters.Outline.OutlineColorTex_ScrollRotate);
	SyncColor(TEXT("_OutlineTexHSVG"), SyncedParameters.Outline.OutlineTexHSVG);
	SyncColor(TEXT("_OutlineColor"), SyncedParameters.Outline.OutlineColor);
	SyncColor(TEXT("_OutlineLitColor"), SyncedParameters.Outline.OutlineLitColor);
	SyncScalar(TEXT("_OutlineWidth"), SyncedParameters.Outline.OutlineWidth);
	SyncScalar(TEXT("_OutlineFixWidth"), SyncedParameters.Outline.OutlineFixWidth);
	SyncScalar(TEXT("_OutlineEnableLighting"), SyncedParameters.Outline.OutlineEnableLighting);
	SyncBool(TEXT("_OutlineLitApplyTex"), SyncedParameters.Outline.bOutlineLitApplyTex);
	SyncScalar(TEXT("_OutlineLitScale"), SyncedParameters.Outline.OutlineLitScale);
	SyncScalar(TEXT("_OutlineLitOffset"), SyncedParameters.Outline.OutlineLitOffset);
	SyncBool(TEXT("_OutlineLitShadowReceive"), SyncedParameters.Outline.bOutlineLitShadowReceive);
	SyncBool(TEXT("_OutlineDeleteMesh"), SyncedParameters.Outline.bOutlineDeleteMesh);
	SyncOutlineVertexColorMode(TEXT("_OutlineVertexR2Width"), SyncedParameters.Outline.OutlineVertexR2Width);
	SyncScalar(TEXT("_OutlineZBias"), SyncedParameters.Outline.OutlineZBias);
	SyncScalar(TEXT("_OutlineOffsetFactor"), SyncedParameters.Outline.OutlineOffsetFactor);
	SyncScalar(TEXT("_OutlineOffsetUnits"), SyncedParameters.Outline.OutlineOffsetUnits);
	SyncCullMode(TEXT("_OutlineCull"), SyncedParameters.Outline.OutlineCullMode);
	SyncBlendFactor(TEXT("_OutlineSrcBlend"), SyncedParameters.Outline.OutlineSrcBlend);
	SyncBlendFactor(TEXT("_OutlineDstBlend"), SyncedParameters.Outline.OutlineDstBlend);
	SyncBlendFactor(TEXT("_OutlineSrcBlendAlpha"), SyncedParameters.Outline.OutlineSrcBlendAlpha);
	SyncBlendFactor(TEXT("_OutlineDstBlendAlpha"), SyncedParameters.Outline.OutlineDstBlendAlpha);
	SyncBlendOp(TEXT("_OutlineBlendOp"), SyncedParameters.Outline.OutlineBlendOp);
	SyncBlendOp(TEXT("_OutlineBlendOpAlpha"), SyncedParameters.Outline.OutlineBlendOpAlpha);
	SyncBool(TEXT("_OutlineZWrite"), SyncedParameters.Outline.bOutlineZWrite);
	SyncZTest(TEXT("_OutlineZTest"), SyncedParameters.Outline.OutlineZTest);
	SyncForwardAddBlend(TEXT("_OutlineSrcBlendFA"), TEXT("_OutlineDstBlendFA"), TEXT("_OutlineBlendOpFA"), SyncedParameters.Outline.OutlineAdditionalLightBlendMode);
	SyncBool(TEXT("_OutlineAlphaToMask"), SyncedParameters.Outline.bOutlineAlphaToMask);
	SyncColorMask(TEXT("_OutlineColorMask"), SyncedParameters.Outline.OutlineColorMask);
	SyncInt(TEXT("_OutlineStencilRef"), SyncedParameters.Outline.OutlineStencilRef, 0, 255);
	SyncInt(TEXT("_OutlineStencilReadMask"), SyncedParameters.Outline.OutlineStencilReadMask, 0, 255);
	SyncInt(TEXT("_OutlineStencilWriteMask"), SyncedParameters.Outline.OutlineStencilWriteMask, 0, 255);
	SyncStencilCompare(TEXT("_OutlineStencilComp"), SyncedParameters.Outline.OutlineStencilComp);
	SyncStencilOperation(TEXT("_OutlineStencilPass"), SyncedParameters.Outline.OutlineStencilPass);
	SyncStencilOperation(TEXT("_OutlineStencilFail"), SyncedParameters.Outline.OutlineStencilFail);
	SyncStencilOperation(TEXT("_OutlineStencilZFail"), SyncedParameters.Outline.OutlineStencilZFail);

	SyncScalar(TEXT("_GemChromaticAberration"), SyncedParameters.Reflection.GemChromaticAberration);
	SyncScalar(TEXT("_GemEnvContrast"), SyncedParameters.Reflection.GemEnvContrast);
	SyncColor(TEXT("_GemEnvColor"), SyncedParameters.Reflection.GemEnvColor);
	SyncScalar(TEXT("_GemParticleLoop"), SyncedParameters.Reflection.GemParticleLoop);
	SyncColor(TEXT("_GemParticleColor"), SyncedParameters.Reflection.GemParticleColor);
	SyncScalar(TEXT("_GemVRParallaxStrength"), SyncedParameters.Reflection.GemVRParallaxStrength);
	SyncScalar(TEXT("_RefractionStrength"), SyncedParameters.Reflection.RefractionStrength);
	SyncScalar(TEXT("_RefractionFresnelPower"), SyncedParameters.Reflection.RefractionFresnelPower);
	SyncBool(TEXT("_RefractionColorFromMain"), SyncedParameters.Reflection.bRefractionColorFromMain);
	SyncColor(TEXT("_RefractionColor"), SyncedParameters.Reflection.RefractionColor);

	SyncTexture2D(TEXT("_FurNoiseMask"), SyncedParameters.Fur.FurNoiseMask);
	SyncColor(TEXT("_FurNoiseMask_ST"), SyncedParameters.Fur.FurNoiseMask_ST);
	SyncTexture2D(TEXT("_FurMask"), SyncedParameters.Fur.FurMask);
	SyncTexture2D(TEXT("_FurLengthMask"), SyncedParameters.Fur.FurLengthMask);
	SyncTexture2D(TEXT("_FurVectorTex"), SyncedParameters.Fur.FurVectorTex);
	SyncColor(TEXT("_FurVector"), SyncedParameters.Fur.FurVector);
	SyncScalar(TEXT("_FurVectorScale"), SyncedParameters.Fur.FurVectorScale);
	SyncScalar(TEXT("_FurRandomize"), SyncedParameters.Fur.FurRandomize);
	SyncBool(TEXT("_VertexColor2FurVector"), SyncedParameters.Fur.bVertexColor2FurVector);
	SyncScalar(TEXT("_FurGravity"), SyncedParameters.Fur.FurGravity);
	SyncScalar(TEXT("_FurAO"), SyncedParameters.Fur.FurAO);
	SyncScalar(TEXT("_FurLayerNum"), SyncedParameters.Fur.FurLayerNum);
	SyncScalar(TEXT("_FurRootOffset"), SyncedParameters.Fur.FurRootOffset);
	SyncScalar(TEXT("_FurCutoutLength"), SyncedParameters.Fur.FurCutoutLength);
	SyncScalar(TEXT("_FurTouchStrength"), SyncedParameters.Fur.FurTouchStrength);
	SyncColor(TEXT("_FurRimColor"), SyncedParameters.Fur.FurRimColor);
	SyncScalar(TEXT("_FurRimFresnelPower"), SyncedParameters.Fur.FurRimFresnelPower);
	SyncScalar(TEXT("_FurRimAntiLight"), SyncedParameters.Fur.FurRimAntiLight);
	SyncCullMode(TEXT("_FurCull"), SyncedParameters.Fur.FurCullMode);
	SyncBlendFactor(TEXT("_FurSrcBlend"), SyncedParameters.Fur.FurSrcBlend);
	SyncBlendFactor(TEXT("_FurDstBlend"), SyncedParameters.Fur.FurDstBlend);
	SyncBlendFactor(TEXT("_FurSrcBlendAlpha"), SyncedParameters.Fur.FurSrcBlendAlpha);
	SyncBlendFactor(TEXT("_FurDstBlendAlpha"), SyncedParameters.Fur.FurDstBlendAlpha);
	SyncBlendOp(TEXT("_FurBlendOp"), SyncedParameters.Fur.FurBlendOp);
	SyncBlendOp(TEXT("_FurBlendOpAlpha"), SyncedParameters.Fur.FurBlendOpAlpha);
	SyncBool(TEXT("_FurZWrite"), SyncedParameters.Fur.bFurZWrite);
	SyncZTest(TEXT("_FurZTest"), SyncedParameters.Fur.FurZTest);
	SyncForwardAddBlend(TEXT("_FurSrcBlendFA"), TEXT("_FurDstBlendFA"), TEXT("_FurBlendOpFA"), SyncedParameters.Fur.FurAdditionalLightBlendMode);
	SyncScalar(TEXT("_FurOffsetFactor"), SyncedParameters.Fur.FurOffsetFactor);
	SyncScalar(TEXT("_FurOffsetUnits"), SyncedParameters.Fur.FurOffsetUnits);
	SyncBool(TEXT("_FurAlphaToMask"), SyncedParameters.Fur.bFurAlphaToMask);
	SyncColorMask(TEXT("_FurColorMask"), SyncedParameters.Fur.FurColorMask);
	SyncInt(TEXT("_FurStencilRef"), SyncedParameters.Fur.FurStencilRef, 0, 255);
	SyncInt(TEXT("_FurStencilReadMask"), SyncedParameters.Fur.FurStencilReadMask, 0, 255);
	SyncInt(TEXT("_FurStencilWriteMask"), SyncedParameters.Fur.FurStencilWriteMask, 0, 255);
	SyncStencilCompare(TEXT("_FurStencilComp"), SyncedParameters.Fur.FurStencilComp);
	SyncStencilOperation(TEXT("_FurStencilPass"), SyncedParameters.Fur.FurStencilPass);
	SyncStencilOperation(TEXT("_FurStencilFail"), SyncedParameters.Fur.FurStencilFail);
	SyncStencilOperation(TEXT("_FurStencilZFail"), SyncedParameters.Fur.FurStencilZFail);

	SyncDistanceFade(TEXT("_DistanceFade"), SyncedParameters.Lighting.DistanceFade);
	SyncColor(TEXT("_DistanceFadeColor"), SyncedParameters.Lighting.DistanceFadeColor);
	SyncColor(TEXT("_DistanceFadeRimColor"), SyncedParameters.Lighting.DistanceFadeRimColor);
	SyncScalar(TEXT("_DistanceFadeRimFresnelPower"), SyncedParameters.Lighting.DistanceFadeRimFresnelPower);
	SyncDistanceFadeMode(TEXT("_DistanceFadeMode"), SyncedParameters.Lighting.DistanceFadeMode);
	SyncTexture2D(TEXT("_DissolveMask"), SyncedParameters.Dissolve.DissolveMask);
	SyncColor(TEXT("_DissolveMask_ST"), SyncedParameters.Dissolve.DissolveMask_ST);
	SyncTexture2D(TEXT("_DissolveNoiseMask"), SyncedParameters.Dissolve.DissolveNoiseMask);
	SyncColor(TEXT("_DissolveNoiseMask_ST"), SyncedParameters.Dissolve.DissolveNoiseMask_ST);
	SyncColor(TEXT("_DissolveNoiseMask_ScrollRotate"), SyncedParameters.Dissolve.DissolveNoiseMask_ScrollRotate);
	SyncColor(TEXT("_DissolveColor"), SyncedParameters.Dissolve.DissolveColor);
	SyncScalar(TEXT("_DissolveNoiseStrength"), SyncedParameters.Dissolve.DissolveNoiseStrength);
	SyncColor(TEXT("_DissolvePos"), SyncedParameters.Dissolve.DissolvePosition);
	SyncDissolveParams(TEXT("_DissolveParams"), SyncedParameters.Dissolve.DissolveMode, SyncedParameters.Dissolve.DissolveShape,
		SyncedParameters.Dissolve.DissolveThreshold, SyncedParameters.Dissolve.DissolveBorder);
	SyncDissolveParams(TEXT("_Main2ndDissolveParams"), SyncedParameters.Main.Main2ndDissolveMode, SyncedParameters.Main.Main2ndDissolveShape,
		SyncedParameters.Main.Main2ndDissolveThreshold, SyncedParameters.Main.Main2ndDissolveBorder);
	SyncDissolveParams(TEXT("_Main3rdDissolveParams"), SyncedParameters.Main.Main3rdDissolveMode, SyncedParameters.Main.Main3rdDissolveShape,
		SyncedParameters.Main.Main3rdDissolveThreshold, SyncedParameters.Main.Main3rdDissolveBorder);
	SyncColor(TEXT("_Main2ndDissolvePos"), SyncedParameters.Main.Main2ndDissolvePosition);
	SyncColor(TEXT("_Main3rdDissolvePos"), SyncedParameters.Main.Main3rdDissolvePosition);

}
}
#endif
