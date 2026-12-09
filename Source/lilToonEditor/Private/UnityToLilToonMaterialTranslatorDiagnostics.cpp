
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
bool IsGemMaterialForVisualParity(const FUnityMaterialData& UnityMaterial, const FlilToonMaterialDefinition& Params)
{
	return Params.RenderState.BlendMode == ElilToonBlendMode::Gem;
}

bool IsNearlyWhiteGemColor(const FLinearColor& Color)
{
	return Color.R >= 0.9f && Color.G >= 0.9f && Color.B >= 0.9f;
}

void AddGemVisualParityDiagnostics(
	FlilToonUnityPackageImportContext& Context,
	const FUnityMaterialData& UnityMaterial,
	const FlilToonMaterialDefinition& Params)
{
	if (!IsGemMaterialForVisualParity(UnityMaterial, Params))
	{
		return;
	}

	const bool bHasMainTexRef = Params.Main.MainTex ||
		HasUnityMaterialTextureRefNoMark(UnityMaterial, TEXT("_MainTex"));
	const bool bHasReflectionCubeRef = Params.Reflection.ReflectionCubeTex ||
		HasUnityMaterialTextureRefNoMark(UnityMaterial, TEXT("_ReflectionCubeTex"));

	if (IsNearlyWhiteGemColor(Params.Main.BaseColor) && !bHasMainTexRef && !bHasReflectionCubeRef)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("GemLikelyWhiteOrGray"),
			FString::Printf(
				TEXT("%s: Gem has near-white BaseColor, no MainTex, and no ReflectionCubeTex. It can look white/gray until the Unity scene background, reflection probe/SkyLight, or custom cubemap is matched."),
				*UnityMaterial.Name),
			UnityMaterial.Source ? UnityMaterial.Source->UnityGuid : FString(),
			UnityMaterial.Source ? UnityMaterial.Source->UnityPath : FString());
	}

	if (Params.Reflection.bReflectionCubeOverride && !bHasReflectionCubeRef)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("GemReflectionCubeOverrideMissing"),
			FString::Printf(
				TEXT("%s: ReflectionCubeOverride is enabled but _ReflectionCubeTex is missing; Gem environment will be black on the custom-cube path."),
				*UnityMaterial.Name),
			UnityMaterial.Source ? UnityMaterial.Source->UnityGuid : FString(),
			UnityMaterial.Source ? UnityMaterial.Source->UnityPath : FString());
	}
}

void FinalizeUsedProperties(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params)
{
	Params.Lighting.DirectionalLightStrength = ResolveFloat(UnityMaterial, TEXT("_lilDirectionalLightStrength"), Params.Lighting.DirectionalLightStrength);
	Params.Lighting.LightDirectionOverride = ResolveColor(UnityMaterial, TEXT("_LightDirectionOverride"), Params.Lighting.LightDirectionOverride);
	Params.Lighting.VertexLightStrength = ResolveFloat(UnityMaterial, TEXT("_VertexLightStrength"), Params.Lighting.VertexLightStrength);
	Params.Lighting.AsUnlit = ResolveFloat(UnityMaterial, TEXT("_AsUnlit"), Params.Lighting.AsUnlit);
	Params.Lighting.MonochromeLighting = ResolveFloat(UnityMaterial, TEXT("_MonochromeLighting"), Params.Lighting.MonochromeLighting);
	Params.Lighting.BeforeExposureLimit = ResolveFloat(UnityMaterial, TEXT("_BeforeExposureLimit"), Params.Lighting.BeforeExposureLimit);
	Params.Lighting.LightMinLimit = ResolveFloat(UnityMaterial, TEXT("_LightMinLimit"), Params.Lighting.LightMinLimit);
	Params.Lighting.LightMaxLimit = ResolveFloat(UnityMaterial, TEXT("_LightMaxLimit"), Params.Lighting.LightMaxLimit);
	Params.Lighting.AAStrength = ResolveFloat(UnityMaterial, TEXT("_AAStrength"), Params.Lighting.AAStrength);

	MarkUnityPropertiesUsed(
		UnityMaterial,
		{
			TEXT("_lilToonVersion"),
			TEXT("_DummyProperty"),
			TEXT("_IgnoreEncryption"),
			TEXT("_Keys"),
			TEXT("_Mode"),
			TEXT("_UVSec"),
			TEXT("_DetailAlbedoMap"),
			TEXT("_DetailMask"),
			TEXT("_DetailNormalMap"),
			TEXT("_DetailNormalMapScale"),
			TEXT("_Glossiness"),
			TEXT("_GlossMapScale"),
			TEXT("_GlossyReflections"),
			TEXT("_OcclusionMap"),
			TEXT("_OcclusionStrength"),
			TEXT("_SmoothnessTextureChannel"),
			TEXT("_SpecularHighlights")
		});
	for (int32 BitKeyIndex = 0; BitKeyIndex < 32; ++BitKeyIndex)
	{
		UnityMaterial.UsedProperties.Add(FString::Printf(TEXT("_BitKey%d"), BitKeyIndex));
	}
	MarkUnityGradientPropertiesUsed(UnityMaterial, TEXT("_egc"), TEXT("_ega"), TEXT("_egci"), TEXT("_egai"));
	MarkUnityGradientPropertiesUsed(UnityMaterial, TEXT("_e2gc"), TEXT("_e2ga"), TEXT("_e2gci"), TEXT("_e2gai"));
	MarkDeferredlilToonProperties(
		Context,
		UnityMaterial,
		{
			TEXT("_MainTex3D"),
			TEXT("_PackingTexture1"),
			TEXT("_PackingTexture2"),
			TEXT("_PackingTexture3"),
			TEXT("_PackingTexture4"),
			TEXT("_PackingChannel1"),
			TEXT("_PackingChannel2"),
			TEXT("_PackingChannel3"),
			TEXT("_PackingChannel4"),
			TEXT("_ResX"),
			TEXT("_ResY")
		},
		TEXT("standard lilToon auxiliary/editor property; runtime visual conversion is queued"));
}

}
