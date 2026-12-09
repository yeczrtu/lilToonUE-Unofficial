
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
void TranslateEmission(const FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params)
{
	Params.Emission.bUseEmission = ResolveFeatureToggleWithTextureFallback(UnityMaterial, TEXT("_UseEmission"), false, { TEXT("_EmissionMap") });
	Params.Emission.EmissionTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_EmissionMap"));
	Params.Emission.EmissionTex_ST = ResolveST(UnityMaterial, TEXT("_EmissionMap"));
	Params.Emission.EmissionColor = ResolveMaterialColor(UnityMaterial, TEXT("_EmissionColor"), Params.Emission.EmissionColor);
	Params.Emission.EmissionStrength = ResolveFloat(UnityMaterial, TEXT("_EmissionBlend"), Params.Emission.EmissionStrength);
	Params.Emission.EmissionTex_ScrollRotate = ResolveColor(UnityMaterial, TEXT("_EmissionMap_ScrollRotate"), Params.Emission.EmissionTex_ScrollRotate);
	Params.Emission.EmissionTexUVMode = ConvertUVMode(ResolveFloat(UnityMaterial, TEXT("_EmissionMap_UVMode"), static_cast<float>(Params.Emission.EmissionTexUVMode)), 4);
	Params.Emission.EmissionBlendMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_EmissionBlendMask"));
	Params.Emission.EmissionBlendMask_ST = ResolveST(UnityMaterial, TEXT("_EmissionBlendMask"));
	Params.Emission.EmissionBlendMask_ScrollRotate = ResolveColor(UnityMaterial, TEXT("_EmissionBlendMask_ScrollRotate"), Params.Emission.EmissionBlendMask_ScrollRotate);
	Params.Emission.EmissionGradTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_EmissionGradTex"));
	Params.Emission.EmissionParallaxDepth = ResolveFloat(UnityMaterial, TEXT("_EmissionParallaxDepth"), Params.Emission.EmissionParallaxDepth);
	Params.Emission.bEmissionUseGrad = ResolvelilToonBool(UnityMaterial, TEXT("_EmissionUseGrad"), Params.Emission.bEmissionUseGrad);
	Params.Emission.EmissionGradSpeed = ResolveFloat(UnityMaterial, TEXT("_EmissionGradSpeed"), Params.Emission.EmissionGradSpeed);
	ApplyBlinkPackedParams(UnityMaterial, TEXT("_EmissionBlink"), Params.Emission.EmissionBlinkStrength, Params.Emission.bEmissionBlinkSequence, Params.Emission.EmissionBlinkSpeed, Params.Emission.EmissionBlinkOffset);
	Params.Emission.EmissionFluorescence = ResolveFloat(UnityMaterial, TEXT("_EmissionFluorescence"), Params.Emission.EmissionFluorescence);
	Params.Emission.EmissionMainStrength = ResolveFloat(UnityMaterial, TEXT("_EmissionMainStrength"), Params.Emission.EmissionMainStrength);
	Params.Emission.EmissionBlendMode = ConvertBlendOperation(ResolveFloat(UnityMaterial, TEXT("_EmissionBlendMode"), static_cast<float>(Params.Emission.EmissionBlendMode)));
	Params.Emission.bUseEmission2nd = ResolveFeatureToggleWithTextureFallback(UnityMaterial, TEXT("_UseEmission2nd"), false, { TEXT("_Emission2ndMap") });
	Params.Emission.Emission2ndTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_Emission2ndMap"));
	Params.Emission.Emission2ndTex_ST = ResolveST(UnityMaterial, TEXT("_Emission2ndMap"));
	Params.Emission.Emission2ndTex_ScrollRotate = ResolveColor(UnityMaterial, TEXT("_Emission2ndMap_ScrollRotate"), Params.Emission.Emission2ndTex_ScrollRotate);
	Params.Emission.Emission2ndTexUVMode = ConvertUVMode(ResolveFloat(UnityMaterial, TEXT("_Emission2ndMap_UVMode"), static_cast<float>(Params.Emission.Emission2ndTexUVMode)), 4);
	Params.Emission.Emission2ndColor = ResolveMaterialColor(UnityMaterial, TEXT("_Emission2ndColor"), Params.Emission.Emission2ndColor);
	Params.Emission.Emission2ndStrength = ResolveFloat(UnityMaterial, TEXT("_Emission2ndBlend"), Params.Emission.Emission2ndStrength);
	Params.Emission.Emission2ndBlendMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_Emission2ndBlendMask"));
	Params.Emission.Emission2ndBlendMask_ST = ResolveST(UnityMaterial, TEXT("_Emission2ndBlendMask"));
	Params.Emission.Emission2ndBlendMask_ScrollRotate = ResolveColor(UnityMaterial, TEXT("_Emission2ndBlendMask_ScrollRotate"), Params.Emission.Emission2ndBlendMask_ScrollRotate);
	Params.Emission.Emission2ndGradTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_Emission2ndGradTex"));
	Params.Emission.Emission2ndParallaxDepth = ResolveFloat(UnityMaterial, TEXT("_Emission2ndParallaxDepth"), Params.Emission.Emission2ndParallaxDepth);
	Params.Emission.bEmission2ndUseGrad = ResolvelilToonBool(UnityMaterial, TEXT("_Emission2ndUseGrad"), Params.Emission.bEmission2ndUseGrad);
	Params.Emission.Emission2ndGradSpeed = ResolveFloat(UnityMaterial, TEXT("_Emission2ndGradSpeed"), Params.Emission.Emission2ndGradSpeed);
	ApplyBlinkPackedParams(UnityMaterial, TEXT("_Emission2ndBlink"), Params.Emission.Emission2ndBlinkStrength, Params.Emission.bEmission2ndBlinkSequence, Params.Emission.Emission2ndBlinkSpeed, Params.Emission.Emission2ndBlinkOffset);
	Params.Emission.Emission2ndFluorescence = ResolveFloat(UnityMaterial, TEXT("_Emission2ndFluorescence"), Params.Emission.Emission2ndFluorescence);
	Params.Emission.Emission2ndMainStrength = ResolveFloat(UnityMaterial, TEXT("_Emission2ndMainStrength"), Params.Emission.Emission2ndMainStrength);
	Params.Emission.Emission2ndBlendMode = ConvertBlendOperation(ResolveFloat(UnityMaterial, TEXT("_Emission2ndBlendMode"), static_cast<float>(Params.Emission.Emission2ndBlendMode)));

	Params.Glitter.bUseGlitter = ResolvelilToonBool(UnityMaterial, TEXT("_UseGlitter"), Params.Glitter.bUseGlitter);
	// lilToon samples the glitter position from UV1 for any non-zero _GlitterUVMode.
	Params.Glitter.GlitterUVMode = ResolveFloat(UnityMaterial, TEXT("_GlitterUVMode"), static_cast<float>(Params.Glitter.GlitterUVMode)) != 0.0f
		? ElilToonUVMode::UV1
		: ElilToonUVMode::UV0;
	Params.Glitter.GlitterColor = ResolveMaterialColor(UnityMaterial, TEXT("_GlitterColor"), Params.Glitter.GlitterColor);
	Params.Glitter.GlitterColorTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_GlitterColorTex"));
	Params.Glitter.GlitterColorTex_ST = ResolveST(UnityMaterial, TEXT("_GlitterColorTex"));
	Params.Glitter.GlitterColorTexUVMode = ConvertUVMode(ResolveFloat(UnityMaterial, TEXT("_GlitterColorTex_UVMode"), static_cast<float>(Params.Glitter.GlitterColorTexUVMode)), 3);
	Params.Glitter.GlitterVRParallaxStrength = ResolveFloat(UnityMaterial, TEXT("_GlitterVRParallaxStrength"), Params.Glitter.GlitterVRParallaxStrength);
	Params.Glitter.GlitterMainStrength = ResolveFloat(UnityMaterial, TEXT("_GlitterMainStrength"), Params.Glitter.GlitterMainStrength);
	Params.Glitter.GlitterNormalStrength = ResolveFloat(UnityMaterial, TEXT("_GlitterNormalStrength"), Params.Glitter.GlitterNormalStrength);
	Params.Glitter.GlitterScaleRandomize = ResolveFloat(UnityMaterial, TEXT("_GlitterScaleRandomize"), Params.Glitter.GlitterScaleRandomize);
	Params.Glitter.bGlitterApplyShape = ResolvelilToonBool(UnityMaterial, TEXT("_GlitterApplyShape"), Params.Glitter.bGlitterApplyShape);
	Params.Glitter.GlitterShapeTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_GlitterShapeTex"));
	Params.Glitter.GlitterShapeTex_ST = ResolveST(UnityMaterial, TEXT("_GlitterShapeTex"));
	Params.Glitter.GlitterAtras = ResolveColor(UnityMaterial, TEXT("_GlitterAtras"), Params.Glitter.GlitterAtras);
	Params.Glitter.bGlitterAngleRandomize = ResolvelilToonBool(UnityMaterial, TEXT("_GlitterAngleRandomize"), Params.Glitter.bGlitterAngleRandomize);
	Params.Glitter.GlitterParams1 = ResolveColor(UnityMaterial, TEXT("_GlitterParams1"), Params.Glitter.GlitterParams1);
	Params.Glitter.GlitterParams2 = ResolveColor(UnityMaterial, TEXT("_GlitterParams2"), Params.Glitter.GlitterParams2);
	Params.Glitter.GlitterPostContrast = ResolveFloat(UnityMaterial, TEXT("_GlitterPostContrast"), Params.Glitter.GlitterPostContrast);
	Params.Glitter.GlitterSensitivity = ResolveFloat(UnityMaterial, TEXT("_GlitterSensitivity"), Params.Glitter.GlitterSensitivity);
	Params.Glitter.GlitterEnableLighting = ResolveFloat(UnityMaterial, TEXT("_GlitterEnableLighting"), Params.Glitter.GlitterEnableLighting);
	Params.Glitter.GlitterShadowMask = ResolveFloat(UnityMaterial, TEXT("_GlitterShadowMask"), Params.Glitter.GlitterShadowMask);
	Params.Glitter.bGlitterBackfaceMask = ResolvelilToonBool(UnityMaterial, TEXT("_GlitterBackfaceMask"), Params.Glitter.bGlitterBackfaceMask);
	Params.Glitter.bGlitterApplyTransparency = ResolvelilToonBool(UnityMaterial, TEXT("_GlitterApplyTransparency"), Params.Glitter.bGlitterApplyTransparency);

	Params.AudioLink.bUseAudioLink = ResolvelilToonBool(UnityMaterial, TEXT("_UseAudioLink"), Params.AudioLink.bUseAudioLink);
	Params.AudioLink.AudioLinkDefaultValue = ResolveColor(UnityMaterial, TEXT("_AudioLinkDefaultValue"), Params.AudioLink.AudioLinkDefaultValue);
	Params.AudioLink.AudioLinkUVMode = ConvertAudioLinkUVMode(ResolveFloat(UnityMaterial, TEXT("_AudioLinkUVMode"), static_cast<float>(Params.AudioLink.AudioLinkUVMode)));
	Params.AudioLink.AudioLinkUVParams = ResolveColor(UnityMaterial, TEXT("_AudioLinkUVParams"), Params.AudioLink.AudioLinkUVParams);
	Params.AudioLink.AudioLinkStart = ResolveColor(UnityMaterial, TEXT("_AudioLinkStart"), Params.AudioLink.AudioLinkStart);
	Params.AudioLink.AudioLinkMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_AudioLinkMask"));
	Params.AudioLink.AudioLinkMask_ST = ResolveST(UnityMaterial, TEXT("_AudioLinkMask"));
	Params.AudioLink.AudioLinkMask_ScrollRotate = ResolveColor(UnityMaterial, TEXT("_AudioLinkMask_ScrollRotate"), Params.AudioLink.AudioLinkMask_ScrollRotate);
	Params.AudioLink.AudioLinkMaskUVMode = ConvertUVMode(ResolveFloat(UnityMaterial, TEXT("_AudioLinkMask_UVMode"), static_cast<float>(Params.AudioLink.AudioLinkMaskUVMode)), 3);
	Params.AudioLink.bAudioLinkAsLocal = ResolvelilToonBool(UnityMaterial, TEXT("_AudioLinkAsLocal"), Params.AudioLink.bAudioLinkAsLocal);
	Params.AudioLink.AudioLinkLocalMap = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_AudioLinkLocalMap"));
	Params.AudioLink.AudioLinkLocalMapParams = ResolveColor(UnityMaterial, TEXT("_AudioLinkLocalMapParams"), Params.AudioLink.AudioLinkLocalMapParams);
	Params.AudioLink.bAudioLink2Main2nd = ResolvelilToonBool(UnityMaterial, TEXT("_AudioLink2Main2nd"), Params.AudioLink.bAudioLink2Main2nd);
	Params.AudioLink.bAudioLink2Main3rd = ResolvelilToonBool(UnityMaterial, TEXT("_AudioLink2Main3rd"), Params.AudioLink.bAudioLink2Main3rd);
	Params.AudioLink.bAudioLink2Emission = ResolvelilToonBool(UnityMaterial, TEXT("_AudioLink2Emission"), Params.AudioLink.bAudioLink2Emission);
	Params.AudioLink.bAudioLink2Emission2nd = ResolvelilToonBool(UnityMaterial, TEXT("_AudioLink2Emission2nd"), Params.AudioLink.bAudioLink2Emission2nd);
	Params.AudioLink.AudioLink2EmissionGrad = ResolveFloat(UnityMaterial, TEXT("_AudioLink2EmissionGrad"), Params.AudioLink.AudioLink2EmissionGrad);
	Params.AudioLink.AudioLink2Emission2ndGrad = ResolveFloat(UnityMaterial, TEXT("_AudioLink2Emission2ndGrad"), Params.AudioLink.AudioLink2Emission2ndGrad);
	Params.AudioLink.bAudioLink2Vertex = ResolvelilToonBool(UnityMaterial, TEXT("_AudioLink2Vertex"), Params.AudioLink.bAudioLink2Vertex);
	Params.AudioLink.AudioLinkVertexUVMode = ConvertAudioLinkVertexUVMode(ResolveFloat(UnityMaterial, TEXT("_AudioLinkVertexUVMode"), static_cast<float>(Params.AudioLink.AudioLinkVertexUVMode)));
	Params.AudioLink.AudioLinkVertexUVParams = ResolveColor(UnityMaterial, TEXT("_AudioLinkVertexUVParams"), Params.AudioLink.AudioLinkVertexUVParams);
	Params.AudioLink.AudioLinkVertexStart = ResolveColor(UnityMaterial, TEXT("_AudioLinkVertexStart"), Params.AudioLink.AudioLinkVertexStart);
	Params.AudioLink.AudioLinkVertexStrength = ResolveColor(UnityMaterial, TEXT("_AudioLinkVertexStrength"), Params.AudioLink.AudioLinkVertexStrength);

}

// Returns true when the cleared settings had ID Mask active.
static bool ResetIDMaskParameters(FlilToonDissolveMaterialParameters& Dissolve)
{
	using FParams = FlilToonDissolveMaterialParameters;
	static constexpr bool FParams::* Bools[] = {
		&FParams::bIDMaskCompile, &FParams::bIDMaskIsBitmap, &FParams::bIDMaskControlsDissolve,
		&FParams::bIDMask1, &FParams::bIDMask2, &FParams::bIDMask3, &FParams::bIDMask4,
		&FParams::bIDMask5, &FParams::bIDMask6, &FParams::bIDMask7, &FParams::bIDMask8,
		&FParams::bIDMaskPrior1, &FParams::bIDMaskPrior2, &FParams::bIDMaskPrior3, &FParams::bIDMaskPrior4,
		&FParams::bIDMaskPrior5, &FParams::bIDMaskPrior6, &FParams::bIDMaskPrior7, &FParams::bIDMaskPrior8};
	static constexpr int32 FParams::* Indices[] = {
		&FParams::IDMaskIndex1, &FParams::IDMaskIndex2, &FParams::IDMaskIndex3, &FParams::IDMaskIndex4,
		&FParams::IDMaskIndex5, &FParams::IDMaskIndex6, &FParams::IDMaskIndex7, &FParams::IDMaskIndex8};
	const FParams Defaults;
	bool bWasActive = false;
	for (bool FParams::* Member : Bools)
	{
		// Bitmap and dissolve control only shape an active mask.
		bWasActive |= Dissolve.*Member && Member != &FParams::bIDMaskIsBitmap && Member != &FParams::bIDMaskControlsDissolve;
		Dissolve.*Member = Defaults.*Member;
	}
	for (int32 FParams::* Member : Indices)
	{
		Dissolve.*Member = Defaults.*Member;
	}
	Dissolve.IDMaskFrom = Defaults.IDMaskFrom;
	return bWasActive;
}

void TranslateFurGemAdvanced(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params)
{
	const ElilToonLayerAlphaMode SerializedAlphaMaskMode =
		ConvertLayerAlphaMode(ResolveFloat(UnityMaterial, TEXT("_AlphaMaskMode"), static_cast<float>(Params.Main.AlphaMaskMode)));
	Params.Main.AlphaMaskMode = SerializedAlphaMaskMode;

	Params.Main.bUseDither = ResolvelilToonBool(UnityMaterial, TEXT("_UseDither"), Params.Main.bUseDither);
	Params.Main.DitherTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_DitherTex"));
	Params.Main.DitherMaxValue = ResolveFloat(UnityMaterial, TEXT("_DitherMaxValue"), Params.Main.DitherMaxValue);
	Params.Main.AlphaMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_AlphaMask"));
	Params.Main.AlphaMask_ST = ResolveST(UnityMaterial, TEXT("_AlphaMask"));
	Params.Main.AlphaMaskScale = ResolveFloat(UnityMaterial, TEXT("_AlphaMaskScale"), Params.Main.AlphaMaskScale);
	Params.Main.AlphaMaskValue = ResolveFloat(UnityMaterial, TEXT("_AlphaMaskValue"), Params.Main.AlphaMaskValue);
	Params.Main.AlphaBoostFA = ResolveFloat(UnityMaterial, TEXT("_AlphaBoostFA"), Params.Main.AlphaBoostFA);
	const bool bHasAlphaMaskRef = HasUnityMaterialTextureRefNoMark(UnityMaterial, TEXT("_AlphaMask"));
	const FUnityTexEnvLite* AlphaMaskTexEnv = UnityMaterial.Textures.Find(TEXT("_AlphaMask"));
	if (Params.Main.AlphaMaskMode != ElilToonLayerAlphaMode::None && bHasAlphaMaskRef && !Params.Main.AlphaMask)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("AlphaMaskTextureMissing"),
			FString::Printf(
				TEXT("%s _AlphaMask guid=%s could not be resolved"),
				*UnityMaterial.Name,
				AlphaMaskTexEnv ? *AlphaMaskTexEnv->Texture.Guid : TEXT("<none>")),
			UnityMaterial.Source ? UnityMaterial.Source->UnityGuid : FString(),
			UnityMaterial.Source ? UnityMaterial.Source->UnityPath : FString());
	}
	Params.Main.bUseUDIMDiscard = ResolvelilToonBool(UnityMaterial, TEXT("_UDIMDiscardCompile"), Params.Main.bUseUDIMDiscard);
	Params.Main.UDIMDiscardUVMode = ConvertUVMode(ResolveFloat(UnityMaterial, TEXT("_UDIMDiscardUV"), static_cast<float>(Params.Main.UDIMDiscardUVMode)), 3);
	Params.Main.UDIMDiscardMode = ConvertUDIMDiscardMode(ResolveFloat(UnityMaterial, TEXT("_UDIMDiscardMode"), static_cast<float>(Params.Main.UDIMDiscardMode)));
	auto ApplyUDIMDiscardRowBit = [&UnityMaterial](const TCHAR* Key, FLinearColor& Row, int32 Index)
	{
		const FString KeyString(Key);
		if (!UnityMaterial.Floats.Contains(KeyString))
		{
			return;
		}
		const float Value = ResolveFloat(UnityMaterial, KeyString, 0.0f);
		switch (Index)
		{
		case 0: Row.R = Value; break;
		case 1: Row.G = Value; break;
		case 2: Row.B = Value; break;
		case 3: Row.A = Value; break;
		default: break;
		}
	};
	ApplyUDIMDiscardRowBit(TEXT("_UDIMDiscardRow0_0"), Params.Main.UDIMDiscardRow0, 0);
	ApplyUDIMDiscardRowBit(TEXT("_UDIMDiscardRow0_1"), Params.Main.UDIMDiscardRow0, 1);
	ApplyUDIMDiscardRowBit(TEXT("_UDIMDiscardRow0_2"), Params.Main.UDIMDiscardRow0, 2);
	ApplyUDIMDiscardRowBit(TEXT("_UDIMDiscardRow0_3"), Params.Main.UDIMDiscardRow0, 3);
	ApplyUDIMDiscardRowBit(TEXT("_UDIMDiscardRow1_0"), Params.Main.UDIMDiscardRow1, 0);
	ApplyUDIMDiscardRowBit(TEXT("_UDIMDiscardRow1_1"), Params.Main.UDIMDiscardRow1, 1);
	ApplyUDIMDiscardRowBit(TEXT("_UDIMDiscardRow1_2"), Params.Main.UDIMDiscardRow1, 2);
	ApplyUDIMDiscardRowBit(TEXT("_UDIMDiscardRow1_3"), Params.Main.UDIMDiscardRow1, 3);
	ApplyUDIMDiscardRowBit(TEXT("_UDIMDiscardRow2_0"), Params.Main.UDIMDiscardRow2, 0);
	ApplyUDIMDiscardRowBit(TEXT("_UDIMDiscardRow2_1"), Params.Main.UDIMDiscardRow2, 1);
	ApplyUDIMDiscardRowBit(TEXT("_UDIMDiscardRow2_2"), Params.Main.UDIMDiscardRow2, 2);
	ApplyUDIMDiscardRowBit(TEXT("_UDIMDiscardRow2_3"), Params.Main.UDIMDiscardRow2, 3);
	ApplyUDIMDiscardRowBit(TEXT("_UDIMDiscardRow3_0"), Params.Main.UDIMDiscardRow3, 0);
	ApplyUDIMDiscardRowBit(TEXT("_UDIMDiscardRow3_1"), Params.Main.UDIMDiscardRow3, 1);
	ApplyUDIMDiscardRowBit(TEXT("_UDIMDiscardRow3_2"), Params.Main.UDIMDiscardRow3, 2);
	ApplyUDIMDiscardRowBit(TEXT("_UDIMDiscardRow3_3"), Params.Main.UDIMDiscardRow3, 3);
	Params.Dissolve.bIDMaskCompile = ResolvelilToonBool(UnityMaterial, TEXT("_IDMaskCompile"), Params.Dissolve.bIDMaskCompile);
	Params.Dissolve.IDMaskFrom = ConvertIDMaskSource(ResolveFloat(UnityMaterial, TEXT("_IDMaskFrom"), ToUnityIDMaskSourceValue(Params.Dissolve.IDMaskFrom)));
	Params.Dissolve.bIDMaskIsBitmap = ResolvelilToonBool(UnityMaterial, TEXT("_IDMaskIsBitmap"), Params.Dissolve.bIDMaskIsBitmap);
	Params.Dissolve.bIDMaskControlsDissolve = ResolvelilToonBool(UnityMaterial, TEXT("_IDMaskControlsDissolve"), Params.Dissolve.bIDMaskControlsDissolve);
	Params.Dissolve.bIDMask1 = ResolvelilToonBool(UnityMaterial, TEXT("_IDMask1"), Params.Dissolve.bIDMask1);
	Params.Dissolve.bIDMask2 = ResolvelilToonBool(UnityMaterial, TEXT("_IDMask2"), Params.Dissolve.bIDMask2);
	Params.Dissolve.bIDMask3 = ResolvelilToonBool(UnityMaterial, TEXT("_IDMask3"), Params.Dissolve.bIDMask3);
	Params.Dissolve.bIDMask4 = ResolvelilToonBool(UnityMaterial, TEXT("_IDMask4"), Params.Dissolve.bIDMask4);
	Params.Dissolve.bIDMask5 = ResolvelilToonBool(UnityMaterial, TEXT("_IDMask5"), Params.Dissolve.bIDMask5);
	Params.Dissolve.bIDMask6 = ResolvelilToonBool(UnityMaterial, TEXT("_IDMask6"), Params.Dissolve.bIDMask6);
	Params.Dissolve.bIDMask7 = ResolvelilToonBool(UnityMaterial, TEXT("_IDMask7"), Params.Dissolve.bIDMask7);
	Params.Dissolve.bIDMask8 = ResolvelilToonBool(UnityMaterial, TEXT("_IDMask8"), Params.Dissolve.bIDMask8);
	Params.Dissolve.IDMaskIndex1 = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_IDMaskIndex1"), Params.Dissolve.IDMaskIndex1)), 0, lilToonIDMaskIndexMax);
	Params.Dissolve.IDMaskIndex2 = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_IDMaskIndex2"), Params.Dissolve.IDMaskIndex2)), 0, lilToonIDMaskIndexMax);
	Params.Dissolve.IDMaskIndex3 = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_IDMaskIndex3"), Params.Dissolve.IDMaskIndex3)), 0, lilToonIDMaskIndexMax);
	Params.Dissolve.IDMaskIndex4 = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_IDMaskIndex4"), Params.Dissolve.IDMaskIndex4)), 0, lilToonIDMaskIndexMax);
	Params.Dissolve.IDMaskIndex5 = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_IDMaskIndex5"), Params.Dissolve.IDMaskIndex5)), 0, lilToonIDMaskIndexMax);
	Params.Dissolve.IDMaskIndex6 = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_IDMaskIndex6"), Params.Dissolve.IDMaskIndex6)), 0, lilToonIDMaskIndexMax);
	Params.Dissolve.IDMaskIndex7 = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_IDMaskIndex7"), Params.Dissolve.IDMaskIndex7)), 0, lilToonIDMaskIndexMax);
	Params.Dissolve.IDMaskIndex8 = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_IDMaskIndex8"), Params.Dissolve.IDMaskIndex8)), 0, lilToonIDMaskIndexMax);
	Params.Dissolve.bIDMaskPrior1 = ResolvelilToonBool(UnityMaterial, TEXT("_IDMaskPrior1"), Params.Dissolve.bIDMaskPrior1);
	Params.Dissolve.bIDMaskPrior2 = ResolvelilToonBool(UnityMaterial, TEXT("_IDMaskPrior2"), Params.Dissolve.bIDMaskPrior2);
	Params.Dissolve.bIDMaskPrior3 = ResolvelilToonBool(UnityMaterial, TEXT("_IDMaskPrior3"), Params.Dissolve.bIDMaskPrior3);
	Params.Dissolve.bIDMaskPrior4 = ResolvelilToonBool(UnityMaterial, TEXT("_IDMaskPrior4"), Params.Dissolve.bIDMaskPrior4);
	Params.Dissolve.bIDMaskPrior5 = ResolvelilToonBool(UnityMaterial, TEXT("_IDMaskPrior5"), Params.Dissolve.bIDMaskPrior5);
	Params.Dissolve.bIDMaskPrior6 = ResolvelilToonBool(UnityMaterial, TEXT("_IDMaskPrior6"), Params.Dissolve.bIDMaskPrior6);
	Params.Dissolve.bIDMaskPrior7 = ResolvelilToonBool(UnityMaterial, TEXT("_IDMaskPrior7"), Params.Dissolve.bIDMaskPrior7);
	Params.Dissolve.bIDMaskPrior8 = ResolvelilToonBool(UnityMaterial, TEXT("_IDMaskPrior8"), Params.Dissolve.bIDMaskPrior8);
	// Unity's VertexID follows Unity's vertex order; UE evaluates VertexID with its own render vertex
	// order, which does not match it. Such a material is imported without ID Mask.
	if (Params.Dissolve.IDMaskFrom == ElilToonIDMaskSource::VertexID && ResetIDMaskParameters(Params.Dissolve))
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("IDMaskVertexIDNotImported"),
			FString::Printf(
				TEXT("%s: ID Mask uses VertexID, and Unity's vertex indices do not match UE's render vertices, so the ID Mask settings were not imported."),
				*UnityMaterial.Name),
			UnityMaterial.Source ? UnityMaterial.Source->UnityGuid : FString(),
			UnityMaterial.Source ? UnityMaterial.Source->UnityPath : FString());
	}
	Params.Dissolve.DissolveMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_DissolveMask"));
	Params.Dissolve.DissolveMask_ST = ResolveST(UnityMaterial, TEXT("_DissolveMask"));
	Params.Dissolve.DissolveNoiseMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_DissolveNoiseMask"));
	Params.Dissolve.DissolveNoiseMask_ST = ResolveST(UnityMaterial, TEXT("_DissolveNoiseMask"));
	Params.Dissolve.DissolveNoiseMask_ScrollRotate = ResolveColor(UnityMaterial, TEXT("_DissolveNoiseMask_ScrollRotate"), Params.Dissolve.DissolveNoiseMask_ScrollRotate);
	Params.Dissolve.DissolveColor = ResolveMaterialColor(UnityMaterial, TEXT("_DissolveColor"), Params.Dissolve.DissolveColor);
	Params.Dissolve.DissolveNoiseStrength = ResolveFloat(UnityMaterial, TEXT("_DissolveNoiseStrength"), Params.Dissolve.DissolveNoiseStrength);
	ApplyDissolvePackedParams(UnityMaterial, TEXT("_DissolveParams"), Params.Dissolve.DissolveMode, Params.Dissolve.DissolveShape, Params.Dissolve.DissolveThreshold, Params.Dissolve.DissolveBorder);
	Params.Dissolve.DissolvePosition = ResolveColor(UnityMaterial, TEXT("_DissolvePos"), Params.Dissolve.DissolvePosition);

	Params.Reflection.GemChromaticAberration = ResolveFloat(UnityMaterial, TEXT("_GemChromaticAberration"), Params.Reflection.GemChromaticAberration);
	Params.Reflection.GemEnvContrast = ResolveFloat(UnityMaterial, TEXT("_GemEnvContrast"), Params.Reflection.GemEnvContrast);
	Params.Reflection.GemEnvColor = ResolveMaterialColor(UnityMaterial, TEXT("_GemEnvColor"), Params.Reflection.GemEnvColor);
	Params.Reflection.GemParticleLoop = ResolveFloat(UnityMaterial, TEXT("_GemParticleLoop"), Params.Reflection.GemParticleLoop);
	Params.Reflection.GemParticleColor = ResolveMaterialColor(UnityMaterial, TEXT("_GemParticleColor"), Params.Reflection.GemParticleColor);
	Params.Reflection.GemVRParallaxStrength = ResolveFloat(UnityMaterial, TEXT("_GemVRParallaxStrength"), Params.Reflection.GemVRParallaxStrength);
	// lts_gem and lts_ref / lts_ref_blur declare different refraction defaults.
	const bool bGemRefractionDefaults = Params.RenderState.BlendMode == ElilToonBlendMode::Gem;
	Params.Reflection.RefractionStrength = ResolveFloat(UnityMaterial, TEXT("_RefractionStrength"), bGemRefractionDefaults ? 0.5f : 0.1f);
	Params.Reflection.RefractionFresnelPower = ResolveFloat(UnityMaterial, TEXT("_RefractionFresnelPower"), bGemRefractionDefaults ? 1.0f : 0.5f);
	Params.Reflection.bRefractionColorFromMain = ResolvelilToonBool(UnityMaterial, TEXT("_RefractionColorFromMain"), Params.Reflection.bRefractionColorFromMain);
	Params.Reflection.RefractionColor = ResolveMaterialColor(UnityMaterial, TEXT("_RefractionColor"), Params.Reflection.RefractionColor);

	Params.Fur.FurNoiseMask = ResolveFurNoiseMask(Context, UnityMaterial);
	Params.Fur.FurNoiseMask_ST = ResolveST(UnityMaterial, TEXT("_FurNoiseMask"));
	Params.Fur.FurMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_FurMask"));
	Params.Fur.FurLengthMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_FurLengthMask"));
	Params.Fur.FurVectorTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_FurVectorTex"));
	Params.Fur.FurVector = ResolveColor(UnityMaterial, TEXT("_FurVector"), Params.Fur.FurVector);
	Params.Fur.FurVectorScale = ResolveFloat(UnityMaterial, TEXT("_FurVectorScale"), Params.Fur.FurVectorScale);
	Params.Fur.FurRandomize = ResolveFloat(UnityMaterial, TEXT("_FurRandomize"), Params.Fur.FurRandomize);
	Params.Fur.bVertexColor2FurVector = ResolvelilToonBool(UnityMaterial, TEXT("_VertexColor2FurVector"), Params.Fur.bVertexColor2FurVector);
	Params.Fur.FurGravity = ResolveFloat(UnityMaterial, TEXT("_FurGravity"), Params.Fur.FurGravity);
	Params.Fur.FurAO = ResolveFloat(UnityMaterial, TEXT("_FurAO"), Params.Fur.FurAO);
	Params.Fur.FurLayerNum = ResolveFloat(UnityMaterial, TEXT("_FurLayerNum"), Params.Fur.FurLayerNum);
	Params.Fur.FurRootOffset = ResolveFloat(UnityMaterial, TEXT("_FurRootOffset"), Params.Fur.FurRootOffset);
	Params.Fur.FurCutoutLength = ResolveFloat(UnityMaterial, TEXT("_FurCutoutLength"), Params.Fur.FurCutoutLength);
	Params.Fur.FurTouchStrength = ResolveFloat(UnityMaterial, TEXT("_FurTouchStrength"), Params.Fur.FurTouchStrength);
	Params.Fur.FurRimColor = ResolveMaterialColor(UnityMaterial, TEXT("_FurRimColor"), Params.Fur.FurRimColor);
	Params.Fur.FurRimFresnelPower = ResolveFloat(UnityMaterial, TEXT("_FurRimFresnelPower"), Params.Fur.FurRimFresnelPower);
	Params.Fur.FurRimAntiLight = ResolveFloat(UnityMaterial, TEXT("_FurRimAntiLight"), Params.Fur.FurRimAntiLight);
	Params.Fur.FurCullMode = ConvertUnityCullMode(ResolveFloat(UnityMaterial, TEXT("_FurCull"), static_cast<float>(static_cast<uint8>(Params.Fur.FurCullMode))));
	Params.Fur.FurSrcBlend = ConvertRenderBlendFactor(ResolveFloat(UnityMaterial, TEXT("_FurSrcBlend"), static_cast<float>(Params.Fur.FurSrcBlend)));
	Params.Fur.FurDstBlend = ConvertRenderBlendFactor(ResolveFloat(UnityMaterial, TEXT("_FurDstBlend"), static_cast<float>(Params.Fur.FurDstBlend)));
	Params.Fur.FurSrcBlendAlpha = ConvertRenderBlendFactor(ResolveFloat(UnityMaterial, TEXT("_FurSrcBlendAlpha"), static_cast<float>(Params.Fur.FurSrcBlendAlpha)));
	Params.Fur.FurDstBlendAlpha = ConvertRenderBlendFactor(ResolveFloat(UnityMaterial, TEXT("_FurDstBlendAlpha"), static_cast<float>(Params.Fur.FurDstBlendAlpha)));
	Params.Fur.FurBlendOp = ConvertRenderBlendOperation(ResolveFloat(UnityMaterial, TEXT("_FurBlendOp"), static_cast<float>(Params.Fur.FurBlendOp)));
	Params.Fur.FurBlendOpAlpha = ConvertRenderBlendOperation(ResolveFloat(UnityMaterial, TEXT("_FurBlendOpAlpha"), static_cast<float>(Params.Fur.FurBlendOpAlpha)));
	Params.Fur.bFurZWrite = ResolvelilToonBool(UnityMaterial, TEXT("_FurZWrite"), Params.Fur.bFurZWrite);
	Params.Fur.FurZTest = ResolveUnityZTest(Context, UnityMaterial, TEXT("_FurZTest"), 4.0f);
	Params.Fur.bFurZClip = ResolvelilToonBool(UnityMaterial, TEXT("_FurZClip"), Params.Fur.bFurZClip);
	Params.Fur.FurOffsetFactor = ResolveFloat(UnityMaterial, TEXT("_FurOffsetFactor"), Params.Fur.FurOffsetFactor);
	Params.Fur.FurOffsetUnits = ResolveFloat(UnityMaterial, TEXT("_FurOffsetUnits"), Params.Fur.FurOffsetUnits);
	Params.Fur.bFurAlphaToMask = ResolvelilToonBool(UnityMaterial, TEXT("_FurAlphaToMask"), Params.Fur.bFurAlphaToMask);
	Params.Fur.FurColorMask = ::lilToon::UnityRenderState::ConvertColorMask(ResolveFloat(UnityMaterial, TEXT("_FurColorMask"), ::lilToon::UnityRenderState::ReverseColorMaskBits(Params.Fur.FurColorMask)));
	Params.Fur.FurStencilRef = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_FurStencilRef"), Params.Fur.FurStencilRef)), 0, 255);
	Params.Fur.FurStencilReadMask = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_FurStencilReadMask"), Params.Fur.FurStencilReadMask)), 0, 255);
	Params.Fur.FurStencilWriteMask = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_FurStencilWriteMask"), Params.Fur.FurStencilWriteMask)), 0, 255);
	Params.Fur.FurStencilComp = ConvertStencilCompare(ResolveFloat(UnityMaterial, TEXT("_FurStencilComp"), static_cast<float>(Params.Fur.FurStencilComp)));
	Params.Fur.FurStencilPass = ConvertStencilOperation(ResolveFloat(UnityMaterial, TEXT("_FurStencilPass"), static_cast<float>(Params.Fur.FurStencilPass)));
	Params.Fur.FurStencilFail = ConvertStencilOperation(ResolveFloat(UnityMaterial, TEXT("_FurStencilFail"), static_cast<float>(Params.Fur.FurStencilFail)));
	Params.Fur.FurStencilZFail = ConvertStencilOperation(ResolveFloat(UnityMaterial, TEXT("_FurStencilZFail"), static_cast<float>(Params.Fur.FurStencilZFail)));

}

void TranslateOutline(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params)
{
	// The outline is drawn by the variant's FORWARD_OUTLINE pass. _UseOutline only tells lilToon's
	// inspector which shader to pick; Unity draws no outline from it.
	MarkUnityPropertiesUsed(UnityMaterial, { TEXT("_UseOutline") });
	Params.Outline.bUseOutline = GetUnitylilToonVariant(UnityMaterial).bOutline;
	Params.Outline.bOutlineDisableInVR = ResolvelilToonBool(UnityMaterial, TEXT("_OutlineDisableInVR"), Params.Outline.bOutlineDisableInVR);
	Params.Outline.OutlineColor = ResolveMaterialColor(UnityMaterial, TEXT("_OutlineColor"), Params.Outline.OutlineColor);
	Params.Outline.OutlineLitColor = ResolveMaterialColor(UnityMaterial, TEXT("_OutlineLitColor"), Params.Outline.OutlineLitColor);
	Params.Outline.OutlineColorTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_OutlineTex"));
	Params.Outline.OutlineColorTex_ST = ResolveST(UnityMaterial, TEXT("_OutlineTex"));
	Params.Outline.OutlineColorTex_ScrollRotate = ResolveColor(UnityMaterial, TEXT("_OutlineTex_ScrollRotate"), Params.Outline.OutlineColorTex_ScrollRotate);
	Params.Outline.OutlineTexHSVG = ResolveColor(UnityMaterial, TEXT("_OutlineTexHSVG"), Params.Outline.OutlineTexHSVG);
	Params.Outline.OutlineWidth = ResolveFloat(UnityMaterial, TEXT("_OutlineWidth"), Params.Outline.OutlineWidth);
	Params.Outline.OutlineEnableLighting = ResolveFloat(UnityMaterial, TEXT("_OutlineEnableLighting"), Params.Outline.OutlineEnableLighting);
	Params.Outline.bOutlineLitApplyTex = ResolvelilToonBool(UnityMaterial, TEXT("_OutlineLitApplyTex"), Params.Outline.bOutlineLitApplyTex);
	Params.Outline.OutlineLitScale = ResolveFloat(UnityMaterial, TEXT("_OutlineLitScale"), Params.Outline.OutlineLitScale);
	Params.Outline.OutlineLitOffset = ResolveFloat(UnityMaterial, TEXT("_OutlineLitOffset"), Params.Outline.OutlineLitOffset);
	Params.Outline.bOutlineLitShadowReceive = ResolvelilToonBool(UnityMaterial, TEXT("_OutlineLitShadowReceive"), Params.Outline.bOutlineLitShadowReceive);
	Params.Outline.bOutlineDeleteMesh = ResolvelilToonBool(UnityMaterial, TEXT("_OutlineDeleteMesh"), Params.Outline.bOutlineDeleteMesh);
	Params.Outline.OutlineFixWidth = ResolveFloat(UnityMaterial, TEXT("_OutlineFixWidth"), Params.Outline.OutlineFixWidth);
	Params.Outline.OutlineVertexR2Width = ConvertOutlineVertexColorMode(
		ResolveFloat(UnityMaterial, TEXT("_OutlineVertexR2Width"), static_cast<float>(Params.Outline.OutlineVertexR2Width)));
	Params.Outline.OutlineWidthMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_OutlineWidthMask"));
	Params.Outline.OutlineWidthMask_ST = ResolveST(UnityMaterial, TEXT("_OutlineWidthMask"));
	Params.Outline.OutlineVectorTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_OutlineVectorTex"));
	Params.Outline.OutlineVectorUVMode = ConvertUVMode(ResolveFloat(UnityMaterial, TEXT("_OutlineVectorUVMode"), static_cast<float>(Params.Outline.OutlineVectorUVMode)), 3);
	Params.Outline.OutlineVectorScale = ResolveFloat(UnityMaterial, TEXT("_OutlineVectorScale"), Params.Outline.OutlineVectorScale);
	Params.Outline.OutlineZBias = ResolveFloat(UnityMaterial, TEXT("_OutlineZBias"), Params.Outline.OutlineZBias);
	Params.Outline.OutlineOffsetFactor = ResolveFloat(UnityMaterial, TEXT("_OutlineOffsetFactor"), Params.Outline.OutlineOffsetFactor);
	Params.Outline.OutlineOffsetUnits = ResolveFloat(UnityMaterial, TEXT("_OutlineOffsetUnits"), Params.Outline.OutlineOffsetUnits);
	Params.Outline.OutlineCullMode = ConvertUnityCullMode(ResolveFloat(UnityMaterial, TEXT("_OutlineCull"), static_cast<float>(static_cast<uint8>(Params.Outline.OutlineCullMode))));
	Params.Outline.OutlineSrcBlend = ConvertRenderBlendFactor(ResolveFloat(UnityMaterial, TEXT("_OutlineSrcBlend"), static_cast<float>(Params.Outline.OutlineSrcBlend)));
	Params.Outline.OutlineDstBlend = ConvertRenderBlendFactor(ResolveFloat(UnityMaterial, TEXT("_OutlineDstBlend"), static_cast<float>(Params.Outline.OutlineDstBlend)));
	Params.Outline.OutlineSrcBlendAlpha = ConvertRenderBlendFactor(ResolveFloat(UnityMaterial, TEXT("_OutlineSrcBlendAlpha"), static_cast<float>(Params.Outline.OutlineSrcBlendAlpha)));
	Params.Outline.OutlineDstBlendAlpha = ConvertRenderBlendFactor(ResolveFloat(UnityMaterial, TEXT("_OutlineDstBlendAlpha"), static_cast<float>(Params.Outline.OutlineDstBlendAlpha)));
	Params.Outline.OutlineBlendOp = ConvertRenderBlendOperation(ResolveFloat(UnityMaterial, TEXT("_OutlineBlendOp"), static_cast<float>(Params.Outline.OutlineBlendOp)));
	Params.Outline.OutlineBlendOpAlpha = ConvertRenderBlendOperation(ResolveFloat(UnityMaterial, TEXT("_OutlineBlendOpAlpha"), static_cast<float>(Params.Outline.OutlineBlendOpAlpha)));
	Params.Outline.bOutlineZWrite = ResolvelilToonBool(UnityMaterial, TEXT("_OutlineZWrite"), Params.Outline.bOutlineZWrite);
	Params.Outline.OutlineZTest = ResolveUnityZTest(Context, UnityMaterial, TEXT("_OutlineZTest"), 2.0f);
	Params.Outline.bOutlineAlphaToMask = ResolvelilToonBool(UnityMaterial, TEXT("_OutlineAlphaToMask"), Params.Outline.bOutlineAlphaToMask);
	Params.Outline.OutlineColorMask = ::lilToon::UnityRenderState::ConvertColorMask(ResolveFloat(UnityMaterial, TEXT("_OutlineColorMask"), ::lilToon::UnityRenderState::ReverseColorMaskBits(Params.Outline.OutlineColorMask)));
	Params.Outline.OutlineStencilRef = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_OutlineStencilRef"), Params.Outline.OutlineStencilRef)), 0, 255);
	Params.Outline.OutlineStencilReadMask = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_OutlineStencilReadMask"), Params.Outline.OutlineStencilReadMask)), 0, 255);
	Params.Outline.OutlineStencilWriteMask = FMath::Clamp(FMath::RoundToInt(ResolveFloat(UnityMaterial, TEXT("_OutlineStencilWriteMask"), Params.Outline.OutlineStencilWriteMask)), 0, 255);
	Params.Outline.OutlineStencilComp = ConvertStencilCompare(ResolveFloat(UnityMaterial, TEXT("_OutlineStencilComp"), static_cast<float>(Params.Outline.OutlineStencilComp)));
	Params.Outline.OutlineStencilPass = ConvertStencilOperation(ResolveFloat(UnityMaterial, TEXT("_OutlineStencilPass"), static_cast<float>(Params.Outline.OutlineStencilPass)));
	Params.Outline.OutlineStencilFail = ConvertStencilOperation(ResolveFloat(UnityMaterial, TEXT("_OutlineStencilFail"), static_cast<float>(Params.Outline.OutlineStencilFail)));
	Params.Outline.OutlineStencilZFail = ConvertStencilOperation(ResolveFloat(UnityMaterial, TEXT("_OutlineStencilZFail"), static_cast<float>(Params.Outline.OutlineStencilZFail)));

}

}
