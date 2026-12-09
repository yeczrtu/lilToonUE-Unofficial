// UTS conversion formulas adapted from lilxyzw/lilMaterialConverter (MIT).
// Copyright (c) 2021 lilxyzw. C++ adaptation with guarded arithmetic and CPU bake requests.
// See ThirdParty/MaterialConversion/lilMaterialConverter.LICENSE and SOURCES.md.
#include "UnityShaderConversionInternal.h"

namespace UE::lilToon::ShaderConversion
{
void ConvertUTS(FWriter& W)
{
	auto& D = W.Plan.Definition;
	D.Lighting.bUseShadow = true;
	W.Normal(TEXT("_NormalMap"));
	W.Scalar(TEXT("_Is_LightColor_Base"), TEXT("Lighting.AsUnlit"), 1, -1, 1);
	W.Scalar(TEXT("_Set_SystemShadowsToBase"), TEXT("Lighting.ShadowReceive"), 1);
	D.Lighting.Shadow2ndReceive = D.Lighting.ShadowReceive;
	W.Scalar(TEXT("_Is_NormalMapToBase"), TEXT("Lighting.ShadowNormalStrength"), 0);
	D.Lighting.Shadow2ndNormalStrength = D.Lighting.ShadowNormalStrength;
	const FLinearColor Base = D.Main.BaseColor;
	auto Shade = [&](const TCHAR* Color, const TCHAR* Map, const TCHAR* Reuse, const TCHAR* Step, const TCHAR* Feather, bool Second)
	{
		FLinearColor C = W.ReadColor(Color); C.A = 1;
		for (int32 I = 0; I < 3; ++I)
		{
			if (FMath::Abs(Base.Component(I)) < 1.e-5f) { C.Component(I) = 0; W.Warn(TEXT("UTS shade/base ratio contains a zero base channel; clamped to finite black.")); }
			else { C.Component(I) /= Base.Component(I); }
		}
		const float Max = W.Read(Step, Second ? 0.25f : 0.5f), Min = Max - W.Read(Feather, Second ? 0.125f : 0.25f);
		if (Min < 0 && Max > Min) { C = FMath::Lerp(C, Second ? D.Lighting.ShadowColor1 : FLinearColor::White, FMath::Clamp(-Min / (Max-Min), 0.0f, 1.0f)); }
		W.ColorValue(Second ? TEXT("Lighting.ShadowColor2") : TEXT("Lighting.ShadowColor1"), C);
		W.Border(FMath::Max(Min, 0.0f), Max, Second ? TEXT("Lighting.Shadow2ndBorder") : TEXT("Lighting.ShadowBorder"), Second ? TEXT("Lighting.Shadow2ndBlur") : TEXT("Lighting.ShadowBlur"));
		if (!W.Toggle(Reuse)) { W.Texture(Map, Second ? TEXT("Lighting.Shadow2ndColorTex") : TEXT("Lighting.ShadowColorTex"), EUnityShaderTextureRole::Color); }
	};
	Shade(TEXT("_1st_ShadeColor"), TEXT("_1st_ShadeMap"), TEXT("_Use_BaseAs1st"), TEXT("_BaseColor_Step"), TEXT("_BaseShade_Feather"), false);
	Shade(TEXT("_2nd_ShadeColor"), TEXT("_2nd_ShadeMap"), TEXT("_Use_1stAs2nd"), TEXT("_ShadeColor_Step"), TEXT("_1st2nd_Shades_Feather"), true);
	if (W.Toggle(TEXT("_Use_1stAs2nd")))
	{
		for (const auto& B : TArray<FUnityShaderTextureBinding>(W.Plan.Textures)) { if (B.Destination == TEXT("Lighting.ShadowColorTex")) { W.Texture(B.Source, TEXT("Lighting.Shadow2ndColorTex"), B.Role); } }
	}
	const bool Grade = W.Source.ShaderDeclaredName.Contains(TEXT("ShadingGradeMap")) || W.Read(TEXT("_utsTechnique")) == 1;
	FString AO1 = Grade ? TEXT("_ShadingGradeMap") : TEXT("_Set_1st_ShadePosition"), AO2 = Grade ? AO1 : TEXT("_Set_2nd_ShadePosition");
	if (W.HasTexture(AO1) || W.HasTexture(AO2))
	{
		FUnityTextureBakeRequest B; B.Destination = TEXT("Lighting.ShadowBorderMask"); B.UVSource = W.HasTexture(AO1) ? AO1 : AO2;
		B.Channels[0] = {W.HasTexture(AO1) ? AO1 : FString(), 0, 1, W.HasTexture(AO1) ? 0.0f : 1.0f, FString(), 0};
		B.Channels[1] = {W.HasTexture(AO2) ? AO2 : FString(), 0, 1, W.HasTexture(AO2) ? 0.0f : 1.0f, FString(), 0};
		B.Channels[2].Bias = B.Channels[3].Bias = 1; W.Plan.Bakes.Add(B);
		W.Plan.UsedProperties.Add(AO1); W.Plan.UsedProperties.Add(AO2);
		D.Lighting.bShadowPostAO = !Grade;
		const float Shift = Grade ? W.Read(TEXT("_Tweak_ShadingGradeMapLevel")) : 0;
		D.Lighting.ShadowAOShift = FLinearColor(1,Shift,1,Shift);
	}
	if (D.RenderState.BlendMode != ElilToonBlendMode::Opaque)
	{
		const bool Inverse = W.Toggle(TEXT("_Inverse_Clipping"));
		if (!W.Toggle(TEXT("_IsBaseMapAlphaAsClippingMask")))
		{
			W.Texture(TEXT("_ClippingMask"), TEXT("Main.AlphaMask"), EUnityShaderTextureRole::Mask, TEXT("Main.AlphaMask_ST"));
			D.Main.AlphaMaskMode = ElilToonLayerAlphaMode::Replace;
			D.Main.AlphaMaskScale = Inverse ? -1 : 1; D.Main.AlphaMaskValue = (Inverse ? 1 : 0) + W.Read(TEXT("_Tweak_transparency"));
		}
		else if (Inverse) { W.Warn(TEXT("UTS inverse base alpha requires manual adjustment.")); }
		W.Scalar(TEXT("_Clipping_Level"), TEXT("Main.AlphaCutoff"), 0, -1, 0.5f);
	}
	W.MatCap(TEXT("_MatCap"), TEXT("_MatCap_Sampler"), TEXT("_MatCapColor"), TEXT("_Set_MatcapMask"));
	W.Scalar(TEXT("_Is_LightColor_MatCap"), TEXT("MatCap.MatCapEnableLighting"), 1);
	W.Scalar(TEXT("_BlurLevelMatcap"), TEXT("MatCap.MatCapLod"));
	W.Value(TEXT("MatCap.MatCapBlendMode"), W.Toggle(TEXT("_Is_BlendAddToMatCap"), true) ? 1 : 3);
	W.Value(TEXT("MatCap.bMatCapPerspective"), !W.Toggle(TEXT("_Is_Ortho")));
	W.Value(TEXT("MatCap.bMatCapZRotCancel"), W.Toggle(TEXT("_CameraRolling_Stabilizer")));
	if (W.Toggle(TEXT("_AngelRing")))
	{
		const bool Second = D.MatCap.bUseMatCap;
		W.MatCap(TEXT("_AngelRing"), TEXT("_AngelRing_Sampler"), TEXT("_AngelRing_Color"), FString(), Second);
		const FString Prefix = Second ? TEXT("MatCap.MatCap2nd") : TEXT("MatCap.MatCap");
		W.ColorValue(Prefix + TEXT("BlendUV1"), FLinearColor(0,1-W.Read(TEXT("_AR_OffsetV"),1),0,0));
		W.Warn(TEXT("UTS AngelRing is approximated with a MatCap layer."));
	}
	W.Rim(TEXT("_RimLight"), TEXT("_RimLightColor"), TEXT("_Set_RimLightMask"), TEXT("_RimLight_Power"));
	D.Rim.RimPower = FMath::Pow(2.0f, 3.0f-3.0f*W.Read(TEXT("_RimLight_Power"), 1));
	const float RimMin = W.Read(TEXT("_RimLight_InsideMask"));
	W.Border(RimMin, W.Toggle(TEXT("_RimLight_FeatherOff")) ? RimMin : 1, TEXT("Rim.RimBorder"), TEXT("Rim.RimBlur"));
	W.Scalar(TEXT("_Is_LightColor_RimLight"), TEXT("Rim.RimEnableLighting"), 1);
	W.Scalar(TEXT("_LightDirection_MaskOn"), TEXT("Rim.RimDirStrength"));
	W.Emission(FString(), TEXT("_Emissive_Color"), TEXT("_Emissive_Tex"), FString(), false, true);
	D.Emission.bUseEmission = W.Plan.AnimatedProperties.Contains(TEXT("_Emissive_Color")) || !D.Emission.EmissionColor.Equals(FLinearColor::Black);
	const bool Outline = !W.Source.ShaderDeclaredName.Contains(TEXT("NoOutline"));
	W.Outline(FString(), TEXT("_Outline_Width"), TEXT("_Outline_Color"), TEXT("_Outline_Sampler"), 0.1f, Outline);
	W.Scalar(TEXT("_Is_LightColor_Outline"), TEXT("Outline.OutlineEnableLighting"), 1);
	W.Texture(TEXT("_OutlineTex"), TEXT("Outline.OutlineColorTex"), EUnityShaderTextureRole::Color, TEXT("Outline.OutlineColorTex_ST"));
	const FLinearColor High = W.ReadColor(TEXT("_HighColor"), FLinearColor::Black);
	if (!High.Equals(FLinearColor::Black))
	{
		D.Reflection.bUseReflection = true; D.Reflection.ReflectionColor = High;
		W.Value(TEXT("Reflection.bApplyReflection"), false); W.Value(TEXT("Reflection.bApplySpecular"), true); W.Value(TEXT("Reflection.bSpecularToon"), true);
		const float Power = W.Read(TEXT("_HighColor_Power"));
		W.Value(TEXT("Reflection.Smoothness"), FMath::Clamp(0.969f-0.136f*Power+0.0387f*Power*Power-0.725f*Power*Power*Power,0.0f,1.0f));
		W.Texture(W.HasTexture(TEXT("_HighColor_Tex")) ? TEXT("_HighColor_Tex") : TEXT("_Set_HighColorMask"), TEXT("Reflection.ReflectionColorTex"), EUnityShaderTextureRole::Color, TEXT("Reflection.ReflectionColorTex_ST"));
		W.Warn(TEXT("UTS HighColor is approximated by lilToon toon specular."));
	}
	const FString N = W.Source.ShaderDeclaredName;
	if (N.Contains(TEXT("Stencil")))
	{
		W.Scalar(TEXT("_StencilNo"), TEXT("RenderState.StencilRef"));
		const bool Mask = N.Contains(TEXT("StencilMask"));
		W.Value(TEXT("RenderState.StencilComp"), Mask ? 8 : 6); W.Value(TEXT("RenderState.StencilPass"), Mask ? 2 : 0);
		W.Warn(TEXT("UTS stencil requires the matching writer/reader materials and original render order."));
	}
}
}
