#include "UnityShaderConversion.h"
#include "UnityPackageImportContext.h"
#include "UnityAnimationCurves.h"
#include "lilToonUnityStatePreset.h"
#include "lilToonUnityStateValue.h"

bool ConvertUnityShaderAnimation(const FlilToonUnityPackageImportContext& Context, const FUnityAnimationClipData& Clip,
	FUnityAnimationMorphCurveData& Curve, FlilToonUnityStateWrite& Write, bool& bOutExternal)
{
	bOutExternal = false;
	if ((Curve.ClassId != 23 && Curve.ClassId != 137) || !Curve.Attribute.StartsWith(TEXT("material."))) { return false; }
	TSet<const FUnityMaterialData*> Candidates;
	bool Unresolved = false, FoundRenderer = false;
	auto AddReference = [&](const FUnityObjectRefLite& Ref)
	{
		if (Ref.FileId == 0) { return; }
		const auto* M = Context.UnityMaterials.FindByPredicate([&](const auto& V)
		{
			return V.Source && V.Source->UnityGuid.Equals(Ref.Guid, ESearchCase::IgnoreCase) && V.UnityFileId == Ref.FileId;
		});
		if (M) { Candidates.Add(M); } else { Unresolved = true; }
	};
	for (const auto& Renderer : Context.PrefabRenderers)
	{
		if (Renderer.bRemoved || Renderer.bSkinned != (Curve.ClassId == 137)) { continue; }
		if (Renderer.RendererPath != Curve.Path && !( !Curve.Path.IsEmpty() && Renderer.RendererPath.EndsWith(TEXT("/") + Curve.Path))) { continue; }
		FoundRenderer = true;
		for (const auto& Ref : Renderer.Materials) { AddReference(Ref); }
		for (const auto& Ref : Renderer.BaselineMaterials) { AddReference(Ref); }
		for (const auto& Pair : Renderer.EffectiveMaterialOverrides) { AddReference(Pair.Value); }
	}
	// Include replacement materials in every imported clip at this binding. This
	// intentionally over-approximates reachability until controller-local material
	// domains can be proven; ambiguous mappings are reported instead of misplayed.
	auto AddSwaps = [&](const FUnityAnimationClipData& SourceClip)
	{
		for (const auto& Swap : SourceClip.ObjectCurves)
		{
			if (Swap.Path == Curve.Path && Swap.ClassId == Curve.ClassId && Swap.Attribute.StartsWith(TEXT("m_Materials.Array.data[")))
			{
				for (const auto& Key : Swap.Keys) { AddReference(Key.Value); }
			}
		}
	};
	AddSwaps(Clip); for (const auto& Other : Context.UnityAnimationClips) { AddSwaps(Other); }
	if (!FoundRenderer || Candidates.IsEmpty() || Unresolved)
	{
		// External conversion requires a fully resolved binding. Preserve the
		// pre-conversion importer behavior when its material domain is uncertain.
		return false;
	}
	for (const auto* M : Candidates)
	{
		const EUnityToonShader Family = IdentifyUnityToonShader(*M).Family;
		// One clip can be shared by native and external materials or controllers.
		// Never transform or reject its native writes because of another candidate.
		if (Family == EUnityToonShader::LilToon || Family == EUnityToonShader::Unknown) { return false; }
	}
	bOutExternal = true;
	const FString Key = Curve.Attribute.Mid(9);
	FUnityMaterialPropertyMapping Mapping; bool HaveMapping = false;
	for (const auto* M : Candidates)
	{
		if (!M->ConversionPlan || M->ConversionPlan->Identity.Family == EUnityToonShader::LilToon) { return false; }
		const auto* Found = M->ConversionPlan->Mappings.FindByPredicate([&](const auto& V) { return V.Source == Key; });
		if (!Found) { return false; }
		if (HaveMapping && (Mapping.Destination != Found->Destination || !FMath::IsNearlyEqual(Mapping.Scale,Found->Scale) || !FMath::IsNearlyEqual(Mapping.Bias,Found->Bias))) { return false; }
		Mapping = *Found; HaveMapping = true;
	}
	if (!HaveMapping || !Curve.bValid || Curve.Keys.IsEmpty()) { return false; }
	for (auto& K : Curve.Keys)
	{
		K.Value = K.Value * Mapping.Scale + Mapping.Bias;
		if (!FMath::IsFinite(K.Value)) { return false; }
		// Infinite tangents are Unity's step sentinel, including negative scales.
		if (FMath::IsFinite(K.InSlope)) { K.InSlope *= Mapping.Scale; }
		if (FMath::IsFinite(K.OutSlope)) { K.OutSlope *= Mapping.Scale; }
	}
	Write.Kind = ElilToonUnityStateWriteKind::MaterialParameters;
	Write.MaterialFields = {Mapping.Destination};
	return SetLilToonUnityStateScalar(Write,EvaluateUnityAnimationCurve(Curve,Clip.StartTime));
}
