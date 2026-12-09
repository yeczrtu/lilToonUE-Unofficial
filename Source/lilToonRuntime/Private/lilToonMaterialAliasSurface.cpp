#include "lilToonMaterialAliasSync.h"
#include "lilToonUnityRenderState.h"

#if WITH_EDITOR
namespace lilToon::MaterialAliases
{
void FUnityAliasSynchronizer::SynchronizeSurface()
{
	SyncTexture2D(TEXT("_MainTex"), SyncedParameters.Main.MainTex);
	SyncColor(TEXT("_Color"), SyncedParameters.Main.BaseColor);
	SyncColor(TEXT("_MainTex_ST"), SyncedParameters.Main.MainTex_ST);
	SyncColor(TEXT("_MainTex_ScrollRotate"), SyncedParameters.Main.MainTex_ScrollRotate);
	SyncColor(TEXT("_MainTexHSVG"), SyncedParameters.Main.MainTexHSVG);
	SyncTexture2D(TEXT("_MainGradationTex"), SyncedParameters.Main.MainGradationTex);
	SyncScalar(TEXT("_MainGradationStrength"), SyncedParameters.Main.MainGradationStrength);
	SyncTexture2D(TEXT("_MainColorAdjustMask"), SyncedParameters.Main.MainColorAdjustMask);
	SyncTexture2D(TEXT("_TriMask"), SyncedParameters.Main.TriMask);
	SyncBool(TEXT("_Invisible"), SyncedParameters.Main.bInvisible);
	SyncColor(TEXT("_FakeShadowVector"), SyncedParameters.Lighting.FakeShadowVector);
	SyncBool(TEXT("_FlipNormal"), SyncedParameters.Main.bFlipBackfaceNormal);
	SyncBool(TEXT("_ShiftBackfaceUV"), SyncedParameters.Main.bShiftBackfaceUV);
	SyncColor(TEXT("_BackfaceColor"), SyncedParameters.Main.BackfaceColor);

	SyncBool(TEXT("_UseMain2ndTex"), SyncedParameters.Main.bUseMain2ndTex);
	SyncTexture2D(TEXT("_Main2ndTex"), SyncedParameters.Main.Main2ndTex);
	SyncColor(TEXT("_Main2ndTex_ST"), SyncedParameters.Main.Main2ndTex_ST);
	SyncColor(TEXT("_Main2ndTex_ScrollRotate"), SyncedParameters.Main.Main2ndTex_ScrollRotate);
	SyncColor(TEXT("_Color2nd"), SyncedParameters.Main.Main2ndColor);
	SyncTexture2D(TEXT("_Main2ndBlendMask"), SyncedParameters.Main.Main2ndBlendMask);
	SyncBlendOperation(TEXT("_Main2ndTexBlendMode"), SyncedParameters.Main.Main2ndTexBlendMode);
	SyncLayerAlphaMode(TEXT("_Main2ndTexAlphaMode"), SyncedParameters.Main.Main2ndTexAlphaMode);
	SyncScalar(TEXT("_Main2ndEnableLighting"), SyncedParameters.Main.Main2ndEnableLighting);
	SyncScalar(TEXT("_Main2ndTexAngle"), SyncedParameters.Main.Main2ndTexAngle);
	SyncUVMode(TEXT("_Main2ndTex_UVMode"), SyncedParameters.Main.Main2ndTexUVMode, 4);
	SyncCullMode(TEXT("_Main2ndTex_Cull"), SyncedParameters.Main.Main2ndTexCullMode);
	SyncBool(TEXT("_Main2ndTexIsDecal"), SyncedParameters.Main.bMain2ndTexIsDecal);
	SyncBool(TEXT("_Main2ndTexIsLeftOnly"), SyncedParameters.Main.bMain2ndTexIsLeftOnly);
	SyncBool(TEXT("_Main2ndTexIsRightOnly"), SyncedParameters.Main.bMain2ndTexIsRightOnly);
	SyncBool(TEXT("_Main2ndTexShouldCopy"), SyncedParameters.Main.bMain2ndTexShouldCopy);
	SyncBool(TEXT("_Main2ndTexShouldFlipMirror"), SyncedParameters.Main.bMain2ndTexShouldFlipMirror);
	SyncBool(TEXT("_Main2ndTexShouldFlipCopy"), SyncedParameters.Main.bMain2ndTexShouldFlipCopy);
	SyncBool(TEXT("_Main2ndTexIsMSDF"), SyncedParameters.Main.bMain2ndTexIsMSDF);
	SyncColor(TEXT("_Main2ndTexDecalAnimation"), SyncedParameters.Main.Main2ndTexDecalAnimation);
	SyncColor(TEXT("_Main2ndTexDecalSubParam"), SyncedParameters.Main.Main2ndTexDecalSubParam);
	SyncTexture2D(TEXT("_Main2ndDissolveMask"), SyncedParameters.Main.Main2ndDissolveMask);
	SyncColor(TEXT("_Main2ndDissolveMask_ST"), SyncedParameters.Main.Main2ndDissolveMask_ST);
	SyncTexture2D(TEXT("_Main2ndDissolveNoiseMask"), SyncedParameters.Main.Main2ndDissolveNoiseMask);
	SyncColor(TEXT("_Main2ndDissolveNoiseMask_ST"), SyncedParameters.Main.Main2ndDissolveNoiseMask_ST);
	SyncColor(TEXT("_Main2ndDissolveNoiseMask_ScrollRotate"), SyncedParameters.Main.Main2ndDissolveNoiseMask_ScrollRotate);
	SyncScalar(TEXT("_Main2ndDissolveNoiseStrength"), SyncedParameters.Main.Main2ndDissolveNoiseStrength);
	SyncColor(TEXT("_Main2ndDissolveColor"), SyncedParameters.Main.Main2ndDissolveColor);
	SyncDistanceFade(TEXT("_Main2ndDistanceFade"), SyncedParameters.Main.Main2ndDistanceFade);

	SyncBool(TEXT("_UseMain3rdTex"), SyncedParameters.Main.bUseMain3rdTex);
	SyncTexture2D(TEXT("_Main3rdTex"), SyncedParameters.Main.Main3rdTex);
	SyncColor(TEXT("_Main3rdTex_ST"), SyncedParameters.Main.Main3rdTex_ST);
	SyncColor(TEXT("_Main3rdTex_ScrollRotate"), SyncedParameters.Main.Main3rdTex_ScrollRotate);
	SyncColor(TEXT("_Color3rd"), SyncedParameters.Main.Main3rdColor);
	SyncTexture2D(TEXT("_Main3rdBlendMask"), SyncedParameters.Main.Main3rdBlendMask);
	SyncBlendOperation(TEXT("_Main3rdTexBlendMode"), SyncedParameters.Main.Main3rdTexBlendMode);
	SyncLayerAlphaMode(TEXT("_Main3rdTexAlphaMode"), SyncedParameters.Main.Main3rdTexAlphaMode);
	SyncScalar(TEXT("_Main3rdEnableLighting"), SyncedParameters.Main.Main3rdEnableLighting);
	SyncScalar(TEXT("_Main3rdTexAngle"), SyncedParameters.Main.Main3rdTexAngle);
	SyncUVMode(TEXT("_Main3rdTex_UVMode"), SyncedParameters.Main.Main3rdTexUVMode, 4);
	SyncCullMode(TEXT("_Main3rdTex_Cull"), SyncedParameters.Main.Main3rdTexCullMode);
	SyncBool(TEXT("_Main3rdTexIsDecal"), SyncedParameters.Main.bMain3rdTexIsDecal);
	SyncBool(TEXT("_Main3rdTexIsLeftOnly"), SyncedParameters.Main.bMain3rdTexIsLeftOnly);
	SyncBool(TEXT("_Main3rdTexIsRightOnly"), SyncedParameters.Main.bMain3rdTexIsRightOnly);
	SyncBool(TEXT("_Main3rdTexShouldCopy"), SyncedParameters.Main.bMain3rdTexShouldCopy);
	SyncBool(TEXT("_Main3rdTexShouldFlipMirror"), SyncedParameters.Main.bMain3rdTexShouldFlipMirror);
	SyncBool(TEXT("_Main3rdTexShouldFlipCopy"), SyncedParameters.Main.bMain3rdTexShouldFlipCopy);
	SyncBool(TEXT("_Main3rdTexIsMSDF"), SyncedParameters.Main.bMain3rdTexIsMSDF);
	SyncColor(TEXT("_Main3rdTexDecalAnimation"), SyncedParameters.Main.Main3rdTexDecalAnimation);
	SyncColor(TEXT("_Main3rdTexDecalSubParam"), SyncedParameters.Main.Main3rdTexDecalSubParam);
	SyncTexture2D(TEXT("_Main3rdDissolveMask"), SyncedParameters.Main.Main3rdDissolveMask);
	SyncColor(TEXT("_Main3rdDissolveMask_ST"), SyncedParameters.Main.Main3rdDissolveMask_ST);
	SyncTexture2D(TEXT("_Main3rdDissolveNoiseMask"), SyncedParameters.Main.Main3rdDissolveNoiseMask);
	SyncColor(TEXT("_Main3rdDissolveNoiseMask_ST"), SyncedParameters.Main.Main3rdDissolveNoiseMask_ST);
	SyncColor(TEXT("_Main3rdDissolveNoiseMask_ScrollRotate"), SyncedParameters.Main.Main3rdDissolveNoiseMask_ScrollRotate);
	SyncScalar(TEXT("_Main3rdDissolveNoiseStrength"), SyncedParameters.Main.Main3rdDissolveNoiseStrength);
	SyncColor(TEXT("_Main3rdDissolveColor"), SyncedParameters.Main.Main3rdDissolveColor);
	SyncDistanceFade(TEXT("_Main3rdDistanceFade"), SyncedParameters.Main.Main3rdDistanceFade);

}
}
#endif
