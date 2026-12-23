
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
	Params.Emission.bEmissionUseGrad = ResolvelilToonBool(UnityMaterial, TEXT("_EmissionUseGrad"), Params.Emission.bEmissionUseGrad);
	ApplyBlinkPackedParams(UnityMaterial, TEXT("_EmissionBlink"), Params.Emission.EmissionBlinkStrength, Params.Emission.bEmissionBlinkSequence, Params.Emission.EmissionBlinkSpeed, Params.Emission.EmissionBlinkOffset);
	Params.Emission.EmissionFluorescence = ResolveFloat(UnityMaterial, TEXT("_EmissionFluorescence"), Params.Emission.EmissionFluorescence);
	Params.Emission.EmissionMainStrength = ResolveFloat(UnityMaterial, TEXT("_EmissionMainStrength"), Params.Emission.EmissionMainStrength);
	Params.Emission.EmissionBlendMode = ConvertBlendOperation(ResolveFloat(UnityMaterial, TEXT("_EmissionBlendMode"), static_cast<float>(Params.Emission.EmissionBlendMode)));
	Params.Emission.bUseEmission2nd = ResolveFeatureToggleWithTextureFallback(UnityMaterial, TEXT("_UseEmission2nd"), false, { TEXT("_Emission2ndMap") });

	Params.Glitter.bUseGlitter = ResolvelilToonBool(UnityMaterial, TEXT("_UseGlitter"), Params.Glitter.bUseGlitter);

	Params.AudioLink.bUseAudioLink = ResolvelilToonBool(UnityMaterial, TEXT("_UseAudioLink"), Params.AudioLink.bUseAudioLink);
}

void TranslateAlphaMask(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params)
{
	const ElilToonLayerAlphaMode SerializedAlphaMaskMode =
		ConvertLayerAlphaMode(ResolveFloat(UnityMaterial, TEXT("_AlphaMaskMode"), static_cast<float>(Params.Main.AlphaMaskMode)));
	Params.Main.AlphaMaskMode = SerializedAlphaMaskMode;

	Params.Main.bUseDither = ResolvelilToonBool(UnityMaterial, TEXT("_UseDither"), Params.Main.bUseDither);
	Params.Main.AlphaMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_AlphaMask"));
	Params.Main.AlphaMask_ST = ResolveST(UnityMaterial, TEXT("_AlphaMask"));
	Params.Main.AlphaMaskScale = ResolveFloat(UnityMaterial, TEXT("_AlphaMaskScale"), Params.Main.AlphaMaskScale);
	Params.Main.AlphaMaskValue = ResolveFloat(UnityMaterial, TEXT("_AlphaMaskValue"), Params.Main.AlphaMaskValue);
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
	Params.Dissolve.DissolveMode = static_cast<ElilToonDissolveMode>(FMath::Clamp(FMath::RoundToInt(
		ResolveColor(UnityMaterial, TEXT("_DissolveParams"), FLinearColor(0.0f, 0.0f, 0.5f, 0.1f)).R), 0, 3));
	Params.Dissolve.bIDMaskCompile = ResolvelilToonBool(UnityMaterial, TEXT("_IDMaskCompile"), Params.Dissolve.bIDMaskCompile);
}

void TranslateOutline(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params)
{
	Params.Outline.bUseOutline = GetUnitylilToonVariant(UnityMaterial).bOutline;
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
	Params.Outline.bOutlineDeleteMesh = ResolvelilToonBool(UnityMaterial, TEXT("_OutlineDeleteMesh"), Params.Outline.bOutlineDeleteMesh);
	Params.Outline.OutlineFixWidth = ResolveFloat(UnityMaterial, TEXT("_OutlineFixWidth"), Params.Outline.OutlineFixWidth);
	Params.Outline.OutlineVertexR2Width = ConvertOutlineVertexColorMode(
		ResolveFloat(UnityMaterial, TEXT("_OutlineVertexR2Width"), static_cast<float>(Params.Outline.OutlineVertexR2Width)));
	Params.Outline.OutlineWidthMask = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_OutlineWidthMask"));
	Params.Outline.OutlineVectorTex = ResolveTextureAndMark(Context, UnityMaterial, TEXT("_OutlineVectorTex"));
	Params.Outline.OutlineVectorScale = ResolveFloat(UnityMaterial, TEXT("_OutlineVectorScale"), Params.Outline.OutlineVectorScale);
	Params.Outline.OutlineZBias = ResolveFloat(UnityMaterial, TEXT("_OutlineZBias"), Params.Outline.OutlineZBias);
	Params.Outline.OutlineCullMode = ConvertUnityCullMode(ResolveFloat(UnityMaterial, TEXT("_OutlineCull"), static_cast<float>(static_cast<uint8>(Params.Outline.OutlineCullMode))));
	Params.Outline.OutlineSrcBlend = ConvertRenderBlendFactor(ResolveFloat(UnityMaterial, TEXT("_OutlineSrcBlend"), static_cast<float>(Params.Outline.OutlineSrcBlend)));
	Params.Outline.OutlineDstBlend = ConvertRenderBlendFactor(ResolveFloat(UnityMaterial, TEXT("_OutlineDstBlend"), static_cast<float>(Params.Outline.OutlineDstBlend)));
	Params.Outline.OutlineBlendOp = ConvertRenderBlendOperation(ResolveFloat(UnityMaterial, TEXT("_OutlineBlendOp"), static_cast<float>(Params.Outline.OutlineBlendOp)));
	Params.Outline.bOutlineZWrite = ResolvelilToonBool(UnityMaterial, TEXT("_OutlineZWrite"), Params.Outline.bOutlineZWrite);
	Params.Outline.OutlineZTest = ResolveUnityZTest(Context, UnityMaterial, TEXT("_OutlineZTest"), 2.0f);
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
