#include "lilToonHostMaterialWriter.h"

#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "StaticParameterSet.h"
#include "lilToonColor.h"
#include "lilToonHostMaterial.h"
#include "lilToonMaterialDefinition.h"

namespace
{
/** Collects the values of one instance and applies them in one update. */
class FInstanceWriter
{
public:
	explicit FInstanceWriter(UMaterialInstanceConstant& InInstance) : Instance(InInstance) {}

	void Scalar(const TCHAR* Name, const float Value) const
	{
		Instance.SetScalarParameterValueEditorOnly(FMaterialParameterInfo(Name), Value);
	}
	void Scalar(const TCHAR* Name, const bool bValue) const { Scalar(Name, bValue ? 1.0f : 0.0f); }
	void Vector(const FName Name, const FLinearColor& Value) const
	{
		Instance.SetVectorParameterValueEditorOnly(FMaterialParameterInfo(Name), Value);
	}
	/** A color property as a Linear Unity project uploads it. */
	void Color(const TCHAR* Name, const FLinearColor& Value) const { Vector(Name, lilToon::Color::UnitySerializedToLinear(Value)); }
	void Texture(const TCHAR* Name, UTexture* Value) const
	{
		// An unset texture keeps the host's default, which is lilToon's.
		if (Value) Instance.SetTextureParameterValueEditorOnly(FMaterialParameterInfo(Name), Value);
	}
	void Switch(const TCHAR* Name, const bool bValue)
	{
		// The host's switches are off: only the ones that are on make a permutation.
		if (bValue)
		{
			Switches.StaticSwitchParameters.Emplace(FMaterialParameterInfo(Name), true, true, FGuid());
		}
	}
	void Apply(FMaterialInstanceBasePropertyOverrides& Overrides) const
	{
		Instance.UpdateStaticPermutation(Switches, Overrides, true);
		Instance.PostEditChange();
		Instance.MarkPackageDirty();
	}

private:
	UMaterialInstanceConstant& Instance;
	FStaticParameterSet Switches;
};

template <typename EnumType>
float ToFloat(const EnumType Value) { return static_cast<float>(static_cast<uint8>(Value)); }

void WriteStencil(const FInstanceWriter& Writer, const FName State, const FName Ops, const int32 Ref, const int32 Read, const int32 Write,
	const ElilToonStencilCompare Compare, const ElilToonStencilOperation Pass, const ElilToonStencilOperation Fail, const ElilToonStencilOperation ZFail)
{
	Writer.Vector(State, FLinearColor(Ref & 255, Read & 255, Write & 255, ToFloat(Compare)));
	Writer.Vector(Ops, FLinearColor(ToFloat(Pass), ToFloat(Fail), ToFloat(ZFail), 0.0f));
}

bool IsCutout(const ElilToonBlendMode Mode) { return Mode == ElilToonBlendMode::Cutout || Mode == ElilToonBlendMode::FurCutout; }

void CollectDropped(const FlilToonMaterialDefinition& D, TArray<FString>& Out)
{
	const auto Add = [&Out](const bool bUsed, const TCHAR* Name) { if (bUsed) Out.Add(Name); };
	Add(D.Main.bUseMain2ndTex, TEXT("Main Color 2nd"));
	Add(D.Main.bUseMain3rdTex, TEXT("Main Color 3rd"));
	Add(D.Normal.bUseBump2ndMap, TEXT("Normal Map 2nd"));
	Add(D.Normal.bUseParallax, TEXT("Parallax"));
	Add(D.Reflection.bUseReflection, TEXT("Reflection"));
	Add(D.Reflection.bUseAnisotropy, TEXT("Anisotropy"));
	Add(D.Lighting.bUseBacklight, TEXT("Backlight"));
	Add(D.Lighting.bUseRimShade, TEXT("Rim Shade"));
	Add(D.Lighting.DistanceFade.B > 0.0f, TEXT("Distance Fade"));
	Add(D.Glitter.bUseGlitter, TEXT("Glitter"));
	Add(D.AudioLink.bUseAudioLink, TEXT("AudioLink"));
	Add(D.Dissolve.DissolveMode != ElilToonDissolveMode::None, TEXT("Dissolve"));
	Add(D.Dissolve.bIDMaskCompile, TEXT("ID Mask"));
	Add(D.Main.bUseUDIMDiscard, TEXT("UDIM Discard"));
	Add(D.Main.bUseDither, TEXT("Dither"));
	Add(D.Tessellation.bEnabled, TEXT("Tessellation"));
	Add(D.RenderState.BlendMode == ElilToonBlendMode::Gem, TEXT("Gem"));
	Add(D.RenderState.BlendMode == ElilToonBlendMode::Fur || D.RenderState.BlendMode == ElilToonBlendMode::FurCutout, TEXT("Fur"));
	Add(D.RenderState.BlendMode == ElilToonBlendMode::Refraction || D.RenderState.BlendMode == ElilToonBlendMode::RefractionBlur, TEXT("Refraction"));
	Add(D.MatCap.bUseMatCap2nd, TEXT("MatCap 2nd"));
	Add(D.Emission.bUseEmission2nd, TEXT("Emission 2nd"));
	Add(D.Emission.bUseEmission && D.Emission.bEmissionUseGrad, TEXT("Emission Gradation"));
	Add(D.RenderState.TransparentPassMode == ElilToonTransparentPassMode::TwoPass, TEXT("Two-pass transparency"));
	Add(D.MatCap.bUseMatCap && D.MatCap.bMatCapCustomNormal, TEXT("MatCap Custom Normal"));
	Add(D.Lighting.bUseShadow && D.Lighting.ShadowColorType != ElilToonShadowColorType::Texture, TEXT("Shadow Color LUT"));
	Add(D.Import.SourceUnityColorSpace == ElilToonSourceUnityColorSpace::Gamma, TEXT("Gamma color space (shown as Linear)"));
}
}

void lilToon::Host::WriteMaterialInstance(const FlilToonMaterialDefinition& D, UMaterialInstanceConstant& Instance, TArray<FString>* OutDropped)
{
	const auto& Main = D.Main;
	const auto& Light = D.Lighting;
	const auto& Render = D.RenderState;
	const bool bFakeShadow = Render.MaterialRole == ElilToonMaterialRole::FakeShadowOnly;
	const bool bOpaque = Render.BlendMode == ElilToonBlendMode::Opaque;
	const bool bCutout = IsCutout(Render.BlendMode);
	const bool bBlended = bFakeShadow || !(bOpaque || bCutout);
	if (OutDropped)
	{
		CollectDropped(D, *OutDropped);
	}

	UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, bFakeShadow ? FakeShadowMaterialPath : SurfaceMaterialPath);
	check(Parent);
	Instance.SetParentEditorOnly(Parent, false);
	Instance.ClearParameterValuesEditorOnly();
	FInstanceWriter Writer(Instance);

	Writer.Texture(TEXT("MainTex"), Main.MainTex);
	Writer.Vector(TEXT("MainTexST"), Main.MainTex_ST);
	Writer.Vector(TEXT("MainTexScrollRotate"), Main.MainTex_ScrollRotate);
	Writer.Color(TEXT("BaseColor"), bFakeShadow ? Light.FakeShadowColor : Main.BaseColor);

	// Render state. An invisible material has a blend mode of its own, which the mesh pass skips.
	const float BlendId = Main.bInvisible ? 3.0f : bBlended ? 2.0f : bCutout ? 1.0f : 0.0f;
	const int32 DefaultQueue = bFakeShadow ? 2505 : bOpaque ? 2000 : bCutout ? 2450 : 2460;
	Writer.Vector(State::Render, FLinearColor(BlendId, D.Import.UnityRenderQueue >= 0 ? D.Import.UnityRenderQueue : DefaultQueue,
		Render.bZWrite && !bFakeShadow ? 1.0f : 0.0f, ToFloat(Render.ZTest)));
	Writer.Vector(State::Blend, FLinearColor(ToFloat(Render.SrcBlend), ToFloat(Render.DstBlend), ToFloat(Render.BlendOp), Render.ColorMask & 15));
	WriteStencil(Writer, State::Stencil, State::StencilOps, Render.StencilRef, Render.StencilReadMask, Render.StencilWriteMask,
		Render.StencilComp, Render.StencilPass, Render.StencilFail, Render.StencilZFail);
	const bool bReceive = !bFakeShadow && Light.bUseShadow && (Light.ShadowReceive > 0.0f || Light.Shadow2ndReceive > 0.0f || Light.Shadow3rdReceive > 0.0f);
	Writer.Vector(State::Surface, FLinearColor(ToFloat(Render.CullMode), bReceive ? 1.0f : 0.0f, 0.0f, 0.0f));

	FMaterialInstanceBasePropertyOverrides Overrides;
	Overrides.bOverride_TwoSided = true;
	Overrides.TwoSided = Render.CullMode != ElilToonCullMode::Back;
	if (bFakeShadow)
	{
		Writer.Vector(FakeShadowVector, Light.FakeShadowVector);
		Writer.Apply(Overrides);
		return;
	}

	// A surface that is tested against stencil, or whose depth test is not the usual one, cannot be in the engine's
	// depth: what must show through it would be hidden. A translucent instance keeps it out.
	const bool bStencilTested = Render.StencilComp != ElilToonStencilCompare::Always && Render.StencilComp != ElilToonStencilCompare::Disabled;
	const bool bEngineDepth = !bBlended && !Main.bInvisible && !bStencilTested && Render.bZWrite && Render.ZTest == ElilToonZTest::LessEqual &&
		(Render.ColorMask & 7) == 7 && !Render.bAsOverlay;
	Overrides.bOverride_BlendMode = true;
	Overrides.BlendMode = !bEngineDepth ? BLEND_Translucent : bCutout || Render.CullMode == ElilToonCullMode::Front ? BLEND_Masked : BLEND_Opaque;
	Overrides.bOverride_CastDynamicShadowAsMasked = true;
	Overrides.bCastDynamicShadowAsMasked = !bEngineDepth && !Main.bInvisible;
	// Opaque surfaces have no cutoff; an invisible one cuts everything.
	Writer.Scalar(TEXT("AlphaCutoff"), Main.bInvisible ? 2.0f : bOpaque ? -1.0f : Main.AlphaCutoff);

	Writer.Scalar(TEXT("FlipBackfaceNormal"), Main.bFlipBackfaceNormal);
	Writer.Scalar(TEXT("ShiftBackfaceUV"), Main.bShiftBackfaceUV);
	Writer.Color(TEXT("BackfaceColor"), Main.BackfaceColor);
	const bool bGradation = Main.MainGradationStrength > 0.0f && Main.MainGradationTex;
	const bool bAdjust = bGradation || !Main.MainTexHSVG.Equals(FLinearColor(0, 1, 1, 1), 1.0e-4f);
	Writer.Switch(TEXT("UseMainColorAdjust"), bAdjust);
	Writer.Switch(TEXT("UseMainGradation"), bGradation);
	if (bAdjust)
	{
		Writer.Vector(TEXT("MainTexHSVG"), Main.MainTexHSVG);
		Writer.Texture(TEXT("MainColorAdjustMask"), Main.MainColorAdjustMask);
		Writer.Texture(TEXT("MainGradationTex"), Main.MainGradationTex);
		Writer.Scalar(TEXT("MainGradationStrength"), Main.MainGradationStrength);
	}

	const bool bAlphaMask = !bOpaque && Main.AlphaMaskMode != ElilToonLayerAlphaMode::None;
	Writer.Switch(TEXT("UseAlphaMask"), bAlphaMask);
	if (bAlphaMask)
	{
		Writer.Texture(TEXT("AlphaMask"), Main.AlphaMask);
		Writer.Vector(TEXT("AlphaMaskST"), Main.AlphaMask_ST);
		Writer.Scalar(TEXT("AlphaMaskMode"), ToFloat(Main.AlphaMaskMode));
		Writer.Scalar(TEXT("AlphaMaskScale"), Main.AlphaMaskScale);
		Writer.Scalar(TEXT("AlphaMaskValue"), Main.AlphaMaskValue);
	}

	Writer.Scalar(TEXT("LightMinLimit"), Light.LightMinLimit);
	Writer.Scalar(TEXT("LightMaxLimit"), Light.LightMaxLimit);
	Writer.Scalar(TEXT("MonochromeLighting"), Light.MonochromeLighting);
	Writer.Scalar(TEXT("AsUnlit"), Light.AsUnlit);
	Writer.Scalar(TEXT("AAStrength"), Light.AAStrength);
	{
		// Unity world (x, y, z) is Unreal (z, x, y).
		const FLinearColor& V = Light.LightDirectionOverride;
		Writer.Vector(TEXT("LightDirectionOverride"), FLinearColor(V.B, V.R, V.G, V.A));
	}

	Writer.Switch(TEXT("UseShadow"), Light.bUseShadow);
	if (Light.bUseShadow)
	{
		const bool bMasks = Light.ShadowStrengthMask || Light.ShadowBlurMask || Light.ShadowBorderMask || Light.ShadowMaskType == ElilToonShadowMaskType::Flat;
		const bool bColorTex = Light.ShadowColorTex || Light.Shadow2ndColorTex || Light.Shadow3rdColorTex;
		Writer.Switch(TEXT("UseReceiveShadow"), bReceive);
		Writer.Switch(TEXT("UseShadowMasks"), bMasks);
		Writer.Switch(TEXT("UseShadowColorTex"), bColorTex);
		Writer.Scalar(TEXT("ShadowStrength"), Light.ShadowStrength);
		Writer.Color(TEXT("ShadowColor1"), Light.ShadowColor1);
		Writer.Scalar(TEXT("ShadowBorder"), Light.ShadowBorder);
		Writer.Scalar(TEXT("ShadowBlur"), Light.ShadowBlur);
		Writer.Scalar(TEXT("ShadowNormalStrength"), Light.ShadowNormalStrength);
		Writer.Color(TEXT("ShadowColor2"), Light.ShadowColor2);
		Writer.Scalar(TEXT("Shadow2ndBorder"), Light.Shadow2ndBorder);
		Writer.Scalar(TEXT("Shadow2ndBlur"), Light.Shadow2ndBlur);
		Writer.Scalar(TEXT("Shadow2ndNormalStrength"), Light.Shadow2ndNormalStrength);
		Writer.Color(TEXT("ShadowColor3"), Light.ShadowColor3);
		Writer.Scalar(TEXT("Shadow3rdBorder"), Light.Shadow3rdBorder);
		Writer.Scalar(TEXT("Shadow3rdBlur"), Light.Shadow3rdBlur);
		Writer.Scalar(TEXT("Shadow3rdNormalStrength"), Light.Shadow3rdNormalStrength);
		Writer.Color(TEXT("ShadowBorderColor"), Light.ShadowBorderColor);
		Writer.Scalar(TEXT("ShadowBorderRange"), Light.ShadowBorderRange);
		Writer.Scalar(TEXT("ShadowMainStrength"), Light.ShadowMainStrength);
		Writer.Scalar(TEXT("ShadowEnvStrength"), Light.ShadowEnvStrength);
		Writer.Scalar(TEXT("BackfaceForceShadow"), Light.BackfaceForceShadow);
		if (bReceive)
		{
			Writer.Scalar(TEXT("ShadowReceive"), Light.ShadowReceive);
			Writer.Scalar(TEXT("Shadow2ndReceive"), Light.Shadow2ndReceive);
			Writer.Scalar(TEXT("Shadow3rdReceive"), Light.Shadow3rdReceive);
		}
		if (bMasks)
		{
			Writer.Scalar(TEXT("ShadowMaskType"), ToFloat(Light.ShadowMaskType));
			Writer.Scalar(TEXT("ShadowFlatBorder"), Light.ShadowFlatBorder);
			Writer.Scalar(TEXT("ShadowFlatBlur"), Light.ShadowFlatBlur);
			Writer.Texture(TEXT("ShadowStrengthMask"), Light.ShadowStrengthMask);
			Writer.Texture(TEXT("ShadowBlurMask"), Light.ShadowBlurMask);
			Writer.Texture(TEXT("ShadowBorderMask"), Light.ShadowBorderMask);
			Writer.Vector(TEXT("ShadowMaskLOD"), FLinearColor(Light.ShadowStrengthMaskLOD, Light.ShadowBlurMaskLOD, Light.ShadowBorderMaskLOD, 0));
			Writer.Vector(TEXT("ShadowAOShift"), Light.ShadowAOShift);
			Writer.Vector(TEXT("ShadowAOShift2"), Light.ShadowAOShift2);
			Writer.Scalar(TEXT("ShadowPostAO"), Light.bShadowPostAO);
		}
		if (bColorTex)
		{
			Writer.Texture(TEXT("ShadowColorTex"), Light.ShadowColorTex);
			Writer.Texture(TEXT("Shadow2ndColorTex"), Light.Shadow2ndColorTex);
			Writer.Texture(TEXT("Shadow3rdColorTex"), Light.Shadow3rdColorTex);
		}
	}

	const bool bNormal = D.Normal.bUseBumpMap && D.Normal.NormalMap;
	Writer.Switch(TEXT("UseNormalMap"), bNormal);
	if (bNormal)
	{
		Writer.Texture(TEXT("NormalMap"), D.Normal.NormalMap);
		Writer.Vector(TEXT("NormalMapST"), D.Normal.NormalMap_ST);
		Writer.Scalar(TEXT("NormalMapScale"), D.Normal.NormalMapScale);
	}

	const auto& MatCap = D.MatCap;
	const bool bMatCap = MatCap.bUseMatCap && MatCap.MatCapBlend > 0.0f;
	Writer.Switch(TEXT("UseMatCap"), bMatCap);
	if (bMatCap)
	{
		Writer.Texture(TEXT("MatCapTex"), MatCap.MatCapTex);
		Writer.Vector(TEXT("MatCapTexST"), MatCap.MatCapTex_ST);
		Writer.Color(TEXT("MatCapColor"), MatCap.MatCapColor);
		Writer.Scalar(TEXT("MatCapBlend"), MatCap.MatCapBlend);
		Writer.Texture(TEXT("MatCapBlendMask"), MatCap.MatCapBlendMask);
		Writer.Vector(TEXT("MatCapBlendMaskST"), MatCap.MatCapBlendMask_ST);
		Writer.Scalar(TEXT("MatCapBlendMode"), ToFloat(MatCap.MatCapBlendMode));
		Writer.Scalar(TEXT("MatCapEnableLighting"), MatCap.MatCapEnableLighting);
		Writer.Scalar(TEXT("MatCapShadowMask"), MatCap.MatCapShadowMask);
		Writer.Scalar(TEXT("MatCapMainStrength"), MatCap.MatCapMainStrength);
		Writer.Scalar(TEXT("MatCapNormalStrength"), MatCap.MatCapNormalStrength);
		Writer.Scalar(TEXT("MatCapApplyTransparency"), MatCap.bMatCapApplyTransparency);
		Writer.Scalar(TEXT("MatCapBackfaceMask"), MatCap.bMatCapBackfaceMask);
		Writer.Scalar(TEXT("MatCapLod"), MatCap.MatCapLod);
		Writer.Scalar(TEXT("MatCapZRotCancel"), MatCap.bMatCapZRotCancel);
		Writer.Scalar(TEXT("MatCapPerspective"), MatCap.bMatCapPerspective);
	}

	const auto& Rim = D.Rim;
	Writer.Switch(TEXT("UseRim"), Rim.bUseRim);
	if (Rim.bUseRim)
	{
		Writer.Color(TEXT("RimColor"), Rim.RimColor);
		Writer.Texture(TEXT("RimColorTex"), Rim.RimColorTex);
		Writer.Vector(TEXT("RimColorTexST"), Rim.RimColorTex_ST);
		Writer.Color(TEXT("RimIndirColor"), Rim.RimIndirColor);
		Writer.Scalar(TEXT("RimMainStrength"), Rim.RimMainStrength);
		Writer.Scalar(TEXT("RimNormalStrength"), Rim.RimNormalStrength);
		Writer.Scalar(TEXT("RimBorder"), Rim.RimBorder);
		Writer.Scalar(TEXT("RimBlur"), Rim.RimBlur);
		Writer.Scalar(TEXT("RimPower"), Rim.RimPower);
		Writer.Scalar(TEXT("RimEnableLighting"), Rim.RimEnableLighting);
		Writer.Scalar(TEXT("RimShadowMask"), Rim.RimShadowMask);
		Writer.Scalar(TEXT("RimBackfaceMask"), Rim.bRimBackfaceMask);
		Writer.Scalar(TEXT("RimApplyTransparency"), Rim.bRimApplyTransparency);
		Writer.Scalar(TEXT("RimDirStrength"), Rim.RimDirStrength);
		Writer.Scalar(TEXT("RimDirRange"), Rim.RimDirRange);
		Writer.Scalar(TEXT("RimIndirRange"), Rim.RimIndirRange);
		Writer.Scalar(TEXT("RimIndirBorder"), Rim.RimIndirBorder);
		Writer.Scalar(TEXT("RimIndirBlur"), Rim.RimIndirBlur);
		Writer.Scalar(TEXT("RimBlendMode"), ToFloat(Rim.RimBlendMode));
	}

	const auto& Emission = D.Emission;
	const bool bEmission = Emission.bUseEmission && Emission.EmissionStrength > 0.0f && Emission.EmissionColor.A > 0.0f;
	Writer.Switch(TEXT("UseEmission"), bEmission);
	if (bEmission)
	{
		Writer.Texture(TEXT("EmissionTex"), Emission.EmissionTex);
		Writer.Vector(TEXT("EmissionTexST"), Emission.EmissionTex_ST);
		Writer.Vector(TEXT("EmissionTexScrollRotate"), Emission.EmissionTex_ScrollRotate);
		Writer.Scalar(TEXT("EmissionTexUVMode"), ToFloat(Emission.EmissionTexUVMode));
		// [HDR]: uploaded as it is.
		Writer.Vector(TEXT("EmissionColor"), Emission.EmissionColor);
		Writer.Scalar(TEXT("EmissionStrength"), Emission.EmissionStrength);
		Writer.Texture(TEXT("EmissionBlendMask"), Emission.EmissionBlendMask);
		Writer.Vector(TEXT("EmissionBlendMaskST"), Emission.EmissionBlendMask_ST);
		Writer.Vector(TEXT("EmissionBlendMaskScrollRotate"), Emission.EmissionBlendMask_ScrollRotate);
		Writer.Scalar(TEXT("EmissionBlendMode"), ToFloat(Emission.EmissionBlendMode));
		Writer.Scalar(TEXT("EmissionMainStrength"), Emission.EmissionMainStrength);
		Writer.Scalar(TEXT("EmissionFluorescence"), Emission.EmissionFluorescence);
		Writer.Vector(TEXT("EmissionBlink"), FLinearColor(Emission.EmissionBlinkStrength, Emission.bEmissionBlinkSequence ? 1.0f : 0.0f,
			Emission.EmissionBlinkSpeed, Emission.EmissionBlinkOffset));
	}

	const auto& Outline = D.Outline;
	const bool bOutline = Outline.bUseOutline && !Main.bInvisible && Outline.OutlineWidth > UE_SMALL_NUMBER && Outline.OutlineColor.A > UE_SMALL_NUMBER;
	Writer.Vector(State::Outline, FLinearColor(bOutline ? 1.0f : 0.0f, Outline.bOutlineZWrite ? 1.0f : 0.0f, ToFloat(Outline.OutlineZTest), ToFloat(Outline.OutlineCullMode)));
	if (bOutline)
	{
		Writer.Vector(State::OutlineBlend, FLinearColor(ToFloat(Outline.OutlineSrcBlend), ToFloat(Outline.OutlineDstBlend), ToFloat(Outline.OutlineBlendOp), Outline.OutlineColorMask & 15));
		WriteStencil(Writer, State::OutlineStencil, State::OutlineStencilOps, Outline.OutlineStencilRef, Outline.OutlineStencilReadMask, Outline.OutlineStencilWriteMask,
			Outline.OutlineStencilComp, Outline.OutlineStencilPass, Outline.OutlineStencilFail, Outline.OutlineStencilZFail);
		Writer.Scalar(TEXT("OutlineWidth"), Outline.OutlineWidth);
		Writer.Texture(TEXT("OutlineWidthMask"), Outline.OutlineWidthMask);
		Writer.Scalar(TEXT("OutlineFixWidth"), Outline.OutlineFixWidth);
		Writer.Scalar(TEXT("OutlineVertexR2Width"), ToFloat(Outline.OutlineVertexR2Width));
		Writer.Scalar(TEXT("OutlineZBias"), Outline.OutlineZBias);
		Writer.Scalar(TEXT("OutlineDeleteMesh"), Outline.bOutlineDeleteMesh ? 1.0f : 0.0f);
		Writer.Switch(TEXT("UseOutlineVector"), Outline.OutlineVectorTex != nullptr);
		Writer.Texture(TEXT("OutlineVectorTex"), Outline.OutlineVectorTex);
		Writer.Scalar(TEXT("OutlineVectorScale"), Outline.OutlineVectorScale);
		Writer.Color(TEXT("OutlineColor"), Outline.OutlineColor);
		Writer.Texture(TEXT("OutlineColorTex"), Outline.OutlineColorTex);
		Writer.Vector(TEXT("OutlineColorTexST"), Outline.OutlineColorTex_ST);
		Writer.Vector(TEXT("OutlineColorTexScrollRotate"), Outline.OutlineColorTex_ScrollRotate);
		Writer.Switch(TEXT("UseOutlineTexHSVG"), !Outline.OutlineTexHSVG.Equals(FLinearColor(0, 1, 1, 1), 1.0e-4f));
		Writer.Vector(TEXT("OutlineTexHSVG"), Outline.OutlineTexHSVG);
		Writer.Color(TEXT("OutlineLitColor"), Outline.OutlineLitColor);
		Writer.Scalar(TEXT("OutlineLitApplyTex"), Outline.bOutlineLitApplyTex);
		Writer.Scalar(TEXT("OutlineLitScale"), Outline.OutlineLitScale);
		Writer.Scalar(TEXT("OutlineLitOffset"), Outline.OutlineLitOffset);
		Writer.Scalar(TEXT("OutlineEnableLighting"), Outline.OutlineEnableLighting);
	}
	Writer.Apply(Overrides);
}
