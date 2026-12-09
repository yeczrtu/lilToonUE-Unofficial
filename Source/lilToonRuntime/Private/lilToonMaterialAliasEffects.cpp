#include "lilToonMaterialAliasSync.h"
#include "lilToonUnityRenderState.h"

#if WITH_EDITOR
namespace lilToon::MaterialAliases
{
void FUnityAliasSynchronizer::SynchronizeEffects()
{
	SyncBool(TEXT("_UseEmission"), SyncedParameters.Emission.bUseEmission);
	SyncTexture2D(TEXT("_EmissionMap"), SyncedParameters.Emission.EmissionTex);
	SyncColor(TEXT("_EmissionMap_ST"), SyncedParameters.Emission.EmissionTex_ST);
	SyncColor(TEXT("_EmissionMap_ScrollRotate"), SyncedParameters.Emission.EmissionTex_ScrollRotate);
	SyncUVMode(TEXT("_EmissionMap_UVMode"), SyncedParameters.Emission.EmissionTexUVMode, 4);
	SyncColor(TEXT("_EmissionColor"), SyncedParameters.Emission.EmissionColor);
	SyncScalar(TEXT("_EmissionBlend"), SyncedParameters.Emission.EmissionStrength);
	SyncTexture2D(TEXT("_EmissionBlendMask"), SyncedParameters.Emission.EmissionBlendMask);
	SyncColor(TEXT("_EmissionBlendMask_ST"), SyncedParameters.Emission.EmissionBlendMask_ST);
	SyncColor(TEXT("_EmissionBlendMask_ScrollRotate"), SyncedParameters.Emission.EmissionBlendMask_ScrollRotate);
	SyncTexture2D(TEXT("_EmissionGradTex"), SyncedParameters.Emission.EmissionGradTex);
	SyncScalar(TEXT("_EmissionParallaxDepth"), SyncedParameters.Emission.EmissionParallaxDepth);
	SyncBool(TEXT("_EmissionUseGrad"), SyncedParameters.Emission.bEmissionUseGrad);
	SyncScalar(TEXT("_EmissionGradSpeed"), SyncedParameters.Emission.EmissionGradSpeed);
	SyncEmissionBlink(
		TEXT("_EmissionBlink"),
		SyncedParameters.Emission.EmissionBlinkStrength,
		SyncedParameters.Emission.bEmissionBlinkSequence,
		SyncedParameters.Emission.EmissionBlinkSpeed,
		SyncedParameters.Emission.EmissionBlinkOffset);
	SyncScalar(TEXT("_EmissionFluorescence"), SyncedParameters.Emission.EmissionFluorescence);
	SyncScalar(TEXT("_EmissionMainStrength"), SyncedParameters.Emission.EmissionMainStrength);
	SyncBlendOperation(TEXT("_EmissionBlendMode"), SyncedParameters.Emission.EmissionBlendMode);
	SyncBool(TEXT("_UseEmission2nd"), SyncedParameters.Emission.bUseEmission2nd);
	SyncTexture2D(TEXT("_Emission2ndMap"), SyncedParameters.Emission.Emission2ndTex);
	SyncColor(TEXT("_Emission2ndMap_ST"), SyncedParameters.Emission.Emission2ndTex_ST);
	SyncColor(TEXT("_Emission2ndMap_ScrollRotate"), SyncedParameters.Emission.Emission2ndTex_ScrollRotate);
	SyncUVMode(TEXT("_Emission2ndMap_UVMode"), SyncedParameters.Emission.Emission2ndTexUVMode, 4);
	SyncColor(TEXT("_Emission2ndColor"), SyncedParameters.Emission.Emission2ndColor);
	SyncScalar(TEXT("_Emission2ndBlend"), SyncedParameters.Emission.Emission2ndStrength);
	SyncTexture2D(TEXT("_Emission2ndBlendMask"), SyncedParameters.Emission.Emission2ndBlendMask);
	SyncColor(TEXT("_Emission2ndBlendMask_ST"), SyncedParameters.Emission.Emission2ndBlendMask_ST);
	SyncColor(TEXT("_Emission2ndBlendMask_ScrollRotate"), SyncedParameters.Emission.Emission2ndBlendMask_ScrollRotate);
	SyncTexture2D(TEXT("_Emission2ndGradTex"), SyncedParameters.Emission.Emission2ndGradTex);
	SyncScalar(TEXT("_Emission2ndParallaxDepth"), SyncedParameters.Emission.Emission2ndParallaxDepth);
	SyncBool(TEXT("_Emission2ndUseGrad"), SyncedParameters.Emission.bEmission2ndUseGrad);
	SyncScalar(TEXT("_Emission2ndGradSpeed"), SyncedParameters.Emission.Emission2ndGradSpeed);
	SyncEmissionBlink(
		TEXT("_Emission2ndBlink"),
		SyncedParameters.Emission.Emission2ndBlinkStrength,
		SyncedParameters.Emission.bEmission2ndBlinkSequence,
		SyncedParameters.Emission.Emission2ndBlinkSpeed,
		SyncedParameters.Emission.Emission2ndBlinkOffset);
	SyncScalar(TEXT("_Emission2ndFluorescence"), SyncedParameters.Emission.Emission2ndFluorescence);
	SyncScalar(TEXT("_Emission2ndMainStrength"), SyncedParameters.Emission.Emission2ndMainStrength);
	SyncBlendOperation(TEXT("_Emission2ndBlendMode"), SyncedParameters.Emission.Emission2ndBlendMode);

	SyncBool(TEXT("_UseGlitter"), SyncedParameters.Glitter.bUseGlitter);
	float GlitterUVModeValue = 0.0f;
	if (ReadScalar(TEXT("_GlitterUVMode"), GlitterUVModeValue))
	{
		// lilToon samples the glitter position from UV1 for any non-zero value.
		const ElilToonUVMode NewValue = GlitterUVModeValue != 0.0f ? ElilToonUVMode::UV1 : ElilToonUVMode::UV0;
		if (SyncedParameters.Glitter.GlitterUVMode != NewValue)
		{
			SyncedParameters.Glitter.GlitterUVMode = NewValue;
			bChanged = true;
		}
	}
	SyncColor(TEXT("_GlitterColor"), SyncedParameters.Glitter.GlitterColor);
	SyncTexture2D(TEXT("_GlitterColorTex"), SyncedParameters.Glitter.GlitterColorTex);
	SyncUVMode(TEXT("_GlitterColorTex_UVMode"), SyncedParameters.Glitter.GlitterColorTexUVMode, 3);
	SyncScalar(TEXT("_GlitterVRParallaxStrength"), SyncedParameters.Glitter.GlitterVRParallaxStrength);
	SyncColor(TEXT("_GlitterColorTex_ST"), SyncedParameters.Glitter.GlitterColorTex_ST);
	SyncScalar(TEXT("_GlitterMainStrength"), SyncedParameters.Glitter.GlitterMainStrength);
	SyncScalar(TEXT("_GlitterNormalStrength"), SyncedParameters.Glitter.GlitterNormalStrength);
	SyncScalar(TEXT("_GlitterScaleRandomize"), SyncedParameters.Glitter.GlitterScaleRandomize);
	SyncBool(TEXT("_GlitterApplyShape"), SyncedParameters.Glitter.bGlitterApplyShape);
	SyncTexture2D(TEXT("_GlitterShapeTex"), SyncedParameters.Glitter.GlitterShapeTex);
	SyncColor(TEXT("_GlitterShapeTex_ST"), SyncedParameters.Glitter.GlitterShapeTex_ST);
	SyncColor(TEXT("_GlitterAtras"), SyncedParameters.Glitter.GlitterAtras);
	SyncBool(TEXT("_GlitterAngleRandomize"), SyncedParameters.Glitter.bGlitterAngleRandomize);
	SyncColor(TEXT("_GlitterParams1"), SyncedParameters.Glitter.GlitterParams1);
	SyncColor(TEXT("_GlitterParams2"), SyncedParameters.Glitter.GlitterParams2);
	SyncScalar(TEXT("_GlitterPostContrast"), SyncedParameters.Glitter.GlitterPostContrast);
	SyncScalar(TEXT("_GlitterSensitivity"), SyncedParameters.Glitter.GlitterSensitivity);
	SyncScalar(TEXT("_GlitterEnableLighting"), SyncedParameters.Glitter.GlitterEnableLighting);
	SyncScalar(TEXT("_GlitterShadowMask"), SyncedParameters.Glitter.GlitterShadowMask);
	SyncBool(TEXT("_GlitterBackfaceMask"), SyncedParameters.Glitter.bGlitterBackfaceMask);
	SyncBool(TEXT("_GlitterApplyTransparency"), SyncedParameters.Glitter.bGlitterApplyTransparency);

	SyncBool(TEXT("_UseAudioLink"), SyncedParameters.AudioLink.bUseAudioLink);
	SyncColor(TEXT("_AudioLinkDefaultValue"), SyncedParameters.AudioLink.AudioLinkDefaultValue);
	SyncAudioLinkUVMode(TEXT("_AudioLinkUVMode"), SyncedParameters.AudioLink.AudioLinkUVMode);
	SyncColor(TEXT("_AudioLinkUVParams"), SyncedParameters.AudioLink.AudioLinkUVParams);
	SyncColor(TEXT("_AudioLinkStart"), SyncedParameters.AudioLink.AudioLinkStart);
	SyncTexture2D(TEXT("_AudioLinkMask"), SyncedParameters.AudioLink.AudioLinkMask);
	SyncColor(TEXT("_AudioLinkMask_ST"), SyncedParameters.AudioLink.AudioLinkMask_ST);
	SyncColor(TEXT("_AudioLinkMask_ScrollRotate"), SyncedParameters.AudioLink.AudioLinkMask_ScrollRotate);
	SyncUVMode(TEXT("_AudioLinkMask_UVMode"), SyncedParameters.AudioLink.AudioLinkMaskUVMode, 3);
	SyncBool(TEXT("_AudioLinkAsLocal"), SyncedParameters.AudioLink.bAudioLinkAsLocal);
	SyncTexture2D(TEXT("_AudioLinkLocalMap"), SyncedParameters.AudioLink.AudioLinkLocalMap);
	SyncColor(TEXT("_AudioLinkLocalMapParams"), SyncedParameters.AudioLink.AudioLinkLocalMapParams);
	SyncBool(TEXT("_AudioLink2Main2nd"), SyncedParameters.AudioLink.bAudioLink2Main2nd);
	SyncBool(TEXT("_AudioLink2Main3rd"), SyncedParameters.AudioLink.bAudioLink2Main3rd);
	SyncBool(TEXT("_AudioLink2Emission"), SyncedParameters.AudioLink.bAudioLink2Emission);
	SyncBool(TEXT("_AudioLink2Emission2nd"), SyncedParameters.AudioLink.bAudioLink2Emission2nd);
	SyncScalar(TEXT("_AudioLink2EmissionGrad"), SyncedParameters.AudioLink.AudioLink2EmissionGrad);
	SyncScalar(TEXT("_AudioLink2Emission2ndGrad"), SyncedParameters.AudioLink.AudioLink2Emission2ndGrad);
	SyncBool(TEXT("_AudioLink2Vertex"), SyncedParameters.AudioLink.bAudioLink2Vertex);
	SyncAudioLinkVertexUVMode(TEXT("_AudioLinkVertexUVMode"), SyncedParameters.AudioLink.AudioLinkVertexUVMode);
	SyncColor(TEXT("_AudioLinkVertexUVParams"), SyncedParameters.AudioLink.AudioLinkVertexUVParams);
	SyncColor(TEXT("_AudioLinkVertexStart"), SyncedParameters.AudioLink.AudioLinkVertexStart);
	SyncColor(TEXT("_AudioLinkVertexStrength"), SyncedParameters.AudioLink.AudioLinkVertexStrength);

	SyncLayerAlphaMode(TEXT("_AlphaMaskMode"), SyncedParameters.Main.AlphaMaskMode);
	SyncBool(TEXT("_UseDither"), SyncedParameters.Main.bUseDither);
	SyncTexture2D(TEXT("_DitherTex"), SyncedParameters.Main.DitherTex);
	SyncScalar(TEXT("_DitherMaxValue"), SyncedParameters.Main.DitherMaxValue);
	SyncTexture2D(TEXT("_AlphaMask"), SyncedParameters.Main.AlphaMask);
	SyncColor(TEXT("_AlphaMask_ST"), SyncedParameters.Main.AlphaMask_ST);
	SyncScalar(TEXT("_AlphaMaskScale"), SyncedParameters.Main.AlphaMaskScale);
	SyncScalar(TEXT("_AlphaMaskValue"), SyncedParameters.Main.AlphaMaskValue);
	SyncScalar(TEXT("_AlphaBoostFA"), SyncedParameters.Main.AlphaBoostFA);
	SyncBool(TEXT("_UDIMDiscardCompile"), SyncedParameters.Main.bUseUDIMDiscard);
	SyncUVMode(TEXT("_UDIMDiscardUV"), SyncedParameters.Main.UDIMDiscardUVMode, 3);
	SyncUDIMDiscardMode(TEXT("_UDIMDiscardMode"), SyncedParameters.Main.UDIMDiscardMode);
	SyncUDIMDiscardRowBit(TEXT("_UDIMDiscardRow0_0"), SyncedParameters.Main.UDIMDiscardRow0, 0);
	SyncUDIMDiscardRowBit(TEXT("_UDIMDiscardRow0_1"), SyncedParameters.Main.UDIMDiscardRow0, 1);
	SyncUDIMDiscardRowBit(TEXT("_UDIMDiscardRow0_2"), SyncedParameters.Main.UDIMDiscardRow0, 2);
	SyncUDIMDiscardRowBit(TEXT("_UDIMDiscardRow0_3"), SyncedParameters.Main.UDIMDiscardRow0, 3);
	SyncUDIMDiscardRowBit(TEXT("_UDIMDiscardRow1_0"), SyncedParameters.Main.UDIMDiscardRow1, 0);
	SyncUDIMDiscardRowBit(TEXT("_UDIMDiscardRow1_1"), SyncedParameters.Main.UDIMDiscardRow1, 1);
	SyncUDIMDiscardRowBit(TEXT("_UDIMDiscardRow1_2"), SyncedParameters.Main.UDIMDiscardRow1, 2);
	SyncUDIMDiscardRowBit(TEXT("_UDIMDiscardRow1_3"), SyncedParameters.Main.UDIMDiscardRow1, 3);
	SyncUDIMDiscardRowBit(TEXT("_UDIMDiscardRow2_0"), SyncedParameters.Main.UDIMDiscardRow2, 0);
	SyncUDIMDiscardRowBit(TEXT("_UDIMDiscardRow2_1"), SyncedParameters.Main.UDIMDiscardRow2, 1);
	SyncUDIMDiscardRowBit(TEXT("_UDIMDiscardRow2_2"), SyncedParameters.Main.UDIMDiscardRow2, 2);
	SyncUDIMDiscardRowBit(TEXT("_UDIMDiscardRow2_3"), SyncedParameters.Main.UDIMDiscardRow2, 3);
	SyncUDIMDiscardRowBit(TEXT("_UDIMDiscardRow3_0"), SyncedParameters.Main.UDIMDiscardRow3, 0);
	SyncUDIMDiscardRowBit(TEXT("_UDIMDiscardRow3_1"), SyncedParameters.Main.UDIMDiscardRow3, 1);
	SyncUDIMDiscardRowBit(TEXT("_UDIMDiscardRow3_2"), SyncedParameters.Main.UDIMDiscardRow3, 2);
	SyncUDIMDiscardRowBit(TEXT("_UDIMDiscardRow3_3"), SyncedParameters.Main.UDIMDiscardRow3, 3);

	SyncBool(TEXT("_IDMaskCompile"), SyncedParameters.Dissolve.bIDMaskCompile);
	SyncIDMaskSource(TEXT("_IDMaskFrom"), SyncedParameters.Dissolve.IDMaskFrom);
	SyncBool(TEXT("_IDMaskIsBitmap"), SyncedParameters.Dissolve.bIDMaskIsBitmap);
	SyncBool(TEXT("_IDMaskControlsDissolve"), SyncedParameters.Dissolve.bIDMaskControlsDissolve);
	SyncBool(TEXT("_IDMask1"), SyncedParameters.Dissolve.bIDMask1);
	SyncBool(TEXT("_IDMask2"), SyncedParameters.Dissolve.bIDMask2);
	SyncBool(TEXT("_IDMask3"), SyncedParameters.Dissolve.bIDMask3);
	SyncBool(TEXT("_IDMask4"), SyncedParameters.Dissolve.bIDMask4);
	SyncBool(TEXT("_IDMask5"), SyncedParameters.Dissolve.bIDMask5);
	SyncBool(TEXT("_IDMask6"), SyncedParameters.Dissolve.bIDMask6);
	SyncBool(TEXT("_IDMask7"), SyncedParameters.Dissolve.bIDMask7);
	SyncBool(TEXT("_IDMask8"), SyncedParameters.Dissolve.bIDMask8);
	SyncInt(TEXT("_IDMaskIndex1"), SyncedParameters.Dissolve.IDMaskIndex1, 0, lilToonIDMaskIndexMax);
	SyncInt(TEXT("_IDMaskIndex2"), SyncedParameters.Dissolve.IDMaskIndex2, 0, lilToonIDMaskIndexMax);
	SyncInt(TEXT("_IDMaskIndex3"), SyncedParameters.Dissolve.IDMaskIndex3, 0, lilToonIDMaskIndexMax);
	SyncInt(TEXT("_IDMaskIndex4"), SyncedParameters.Dissolve.IDMaskIndex4, 0, lilToonIDMaskIndexMax);
	SyncInt(TEXT("_IDMaskIndex5"), SyncedParameters.Dissolve.IDMaskIndex5, 0, lilToonIDMaskIndexMax);
	SyncInt(TEXT("_IDMaskIndex6"), SyncedParameters.Dissolve.IDMaskIndex6, 0, lilToonIDMaskIndexMax);
	SyncInt(TEXT("_IDMaskIndex7"), SyncedParameters.Dissolve.IDMaskIndex7, 0, lilToonIDMaskIndexMax);
	SyncInt(TEXT("_IDMaskIndex8"), SyncedParameters.Dissolve.IDMaskIndex8, 0, lilToonIDMaskIndexMax);
	SyncBool(TEXT("_IDMaskPrior1"), SyncedParameters.Dissolve.bIDMaskPrior1);
	SyncBool(TEXT("_IDMaskPrior2"), SyncedParameters.Dissolve.bIDMaskPrior2);
	SyncBool(TEXT("_IDMaskPrior3"), SyncedParameters.Dissolve.bIDMaskPrior3);
	SyncBool(TEXT("_IDMaskPrior4"), SyncedParameters.Dissolve.bIDMaskPrior4);
	SyncBool(TEXT("_IDMaskPrior5"), SyncedParameters.Dissolve.bIDMaskPrior5);
	SyncBool(TEXT("_IDMaskPrior6"), SyncedParameters.Dissolve.bIDMaskPrior6);
	SyncBool(TEXT("_IDMaskPrior7"), SyncedParameters.Dissolve.bIDMaskPrior7);
	SyncBool(TEXT("_IDMaskPrior8"), SyncedParameters.Dissolve.bIDMaskPrior8);

}
}
#endif
