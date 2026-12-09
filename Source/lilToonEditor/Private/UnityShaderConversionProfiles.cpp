#include "UnityShaderConversionInternal.h"
#include "lilToonMToonShading.h"

namespace UE::lilToon::ShaderConversion
{
namespace
{
// Supported decal subset: affine UV0 positioning and ordinary layer blending.
// Projection, audio, video and custom alpha operations stay diagnostic-only.
void Decal(FWriter& W, const FString& Texture, const FString& Color, int32 Layer,
	FVector2D Position, FVector2D Size, float AngleDegrees, int32 Blend)
{
	if (!W.HasTexture(Texture)) { return; }
	if (FMath::Abs(Size.X)<1.e-5 || FMath::Abs(Size.Y)<1.e-5 || !FMath::IsFinite(Size.X) || !FMath::IsFinite(Size.Y)) { W.Warn(TEXT("Degenerate decal size; layer skipped: ")+Texture); return; }
	const FString P=Layer==2?TEXT("Main.Main2nd"):TEXT("Main.Main3rd");
	W.Value(Layer==2?TEXT("Main.bUseMain2ndTex"):TEXT("Main.bUseMain3rdTex"),1);
	W.Value(Layer==2?TEXT("Main.bMain2ndTexIsDecal"):TEXT("Main.bMain3rdTexIsDecal"),1);
	W.Color(Color,P+TEXT("Color")); W.Texture(Texture,P+TEXT("Tex"));
	W.ColorValue(P+TEXT("Tex_ST"),FLinearColor(1/Size.X,1/Size.Y,0.5f-Position.X/Size.X,0.5f-Position.Y/Size.Y));
	W.Value(P+TEXT("TexBlendMode"),Blend);
	if (!FMath::IsNearlyZero(AngleDegrees)) { W.Warn(TEXT("Rotated decal uses unrotated UV bounds; adjust layer angle/offset: ")+Texture); }
}
}

void ConvertMToon(FWriter& W, bool V10)
{
	auto& D = W.Plan.Definition; D.Lighting.bUseShadow = true;
	W.Color(TEXT("_ShadeColor"), TEXT("Lighting.ShadowColor1"));
	W.Texture(V10 ? TEXT("_ShadeTex") : TEXT("_ShadeTexture"), TEXT("Lighting.ShadowColorTex"), EUnityShaderTextureRole::Color);
	const float Shift = W.Read(V10 ? TEXT("_ShadingShiftFactor") : TEXT("_ShadeShift"), V10 ? -0.05f : 0);
	const float Toony = W.Read(V10 ? TEXT("_ShadingToonyFactor") : TEXT("_ShadeToony"), V10 ? 0.95f : 0.9f);
	const ::lilToon::MToonShading::FWindow Window = V10 ? ::lilToon::MToonShading::MToon1Window(Shift, Toony) : ::lilToon::MToonShading::MToon0Window(Shift, Toony);
	W.Border(Window.Min, Window.Max, TEXT("Lighting.ShadowBorder"), TEXT("Lighting.ShadowBlur"));
	W.Scalar(TEXT("_ReceiveShadowRate"), TEXT("Lighting.ShadowReceive"), 1);
	W.Normal(TEXT("_BumpMap"));
	W.Rim(FString(), TEXT("_RimColor"), V10 ? TEXT("_RimTex") : TEXT("_RimTexture"), TEXT("_RimFresnelPower"), true);
	W.Scalar(TEXT("_RimLightingMix"), TEXT("Rim.RimEnableLighting"), V10 ? 1 : 0);
	W.MatCap(FString(), V10 ? TEXT("_MatcapTex") : TEXT("_SphereAdd"), V10 ? TEXT("_MatcapColor") : TEXT("_UnusedMatcapColor"), FString(), false, true);
	W.Emission(FString(), TEXT("_EmissionColor"), TEXT("_EmissionMap"), FString(), false, true);
	const int32 Mode = FMath::RoundToInt(W.Read(TEXT("_OutlineWidthMode")));
	W.Outline(FString(), TEXT("_OutlineWidth"), TEXT("_OutlineColor"), V10 ? FString() : TEXT("_OutlineWidthTexture"), V10 ? 100.0f : 1.0f, Mode != 0);
	W.Scalar(TEXT("_OutlineLightingMix"), TEXT("Outline.OutlineEnableLighting"), 1);
	if (V10 && Mode != 0) { W.Extract(TEXT("_OutlineWidthTex"), TEXT("Outline.OutlineWidthMask"), 1); }
	if (Mode == 2) { W.Value(TEXT("Outline.OutlineFixWidth"), 1); W.Warn(TEXT("MToon screen-space outline is approximated by fixed-width lilToon outline.")); }
	if (W.HasTexture(V10 ? TEXT("_ShadingShiftTex") : TEXT("_ShadingGradeTexture"))) { W.Warn(TEXT("MToon spatial shading grade/shift differs from lilToon AO; texture left unconverted.")); }
	W.Warn(TEXT("MToon lighting transition and rim lift are approximations; verify under source lighting."));
}

void ConvertPoiyomi(FWriter& W)
{
	auto& D = W.Plan.Definition;
	W.Normal(TEXT("_BumpMap"));
	D.Lighting.bUseShadow = W.Toggle(TEXT("_ShadingEnabled"), true);
	const int32 Mode = FMath::RoundToInt(W.Read(TEXT("_LightingMode"), 5));
	if (D.Lighting.bUseShadow && Mode == 1)
	{
		for (int32 I=0; I<3; ++I)
		{
			const FString S = I == 0 ? TEXT("_Shadow") : I == 1 ? TEXT("_Shadow2nd") : TEXT("_Shadow3rd");
			const FString T = I == 0 ? TEXT("Lighting.Shadow") : I == 1 ? TEXT("Lighting.Shadow2nd") : TEXT("Lighting.Shadow3rd");
			W.Color(S+TEXT("Color"), FString::Printf(TEXT("Lighting.ShadowColor%d"), I+1), I == 2 ? FLinearColor(0,0,0,0) : FLinearColor(0.8f,0.8f,0.8f,1));
			W.Texture(S+TEXT("ColorTex"), T+TEXT("ColorTex"), EUnityShaderTextureRole::Color);
			W.Scalar(S+TEXT("Border"), T+TEXT("Border"), I == 0 ? 0.5f : 0.15f);
			W.Scalar(S+TEXT("Blur"), T+TEXT("Blur"), 0.1f);
			W.Scalar(S+TEXT("Receive"), T+TEXT("Receive"));
		}
		W.Texture(TEXT("_ShadowStrengthMask"), TEXT("Lighting.ShadowStrengthMask"), EUnityShaderTextureRole::Mask);
	}
	else if (D.Lighting.bUseShadow && Mode == 0)
	{
		W.Plan.RampProperty = TEXT("_ToonRamp"); W.Plan.UsedProperties.Add(TEXT("_ToonRamp"));
		W.Warn(TEXT("Poiyomi ramp fitted to up to three lilToon shade bands; view/UV-selected ramps are unsupported."));
	}
	else if (D.Lighting.bUseShadow && Mode == 4)
	{
		W.Color(TEXT("_1st_ShadeColor"), TEXT("Lighting.ShadowColor1"));
		W.Color(TEXT("_2nd_ShadeColor"), TEXT("Lighting.ShadowColor2"));
		W.Texture(TEXT("_1st_ShadeMap"), TEXT("Lighting.ShadowColorTex"), EUnityShaderTextureRole::Color);
		W.Texture(TEXT("_2nd_ShadeMap"), TEXT("Lighting.Shadow2ndColorTex"), EUnityShaderTextureRole::Color);
		W.Warn(TEXT("Poiyomi ShadeMap transition approximated by lilToon two-layer shadows."));
	}
	else { D.Lighting.bUseShadow = false; if (Mode != 5) { W.Warn(TEXT("Poiyomi non-toon lighting mode reduced to base lighting.")); } }
	W.MatCap(TEXT("_MatcapEnable"), TEXT("_Matcap"), TEXT("_MatcapColor"), TEXT("_MatcapMask"));
	W.MatCap(TEXT("_Matcap2Enable"), TEXT("_Matcap2"), TEXT("_Matcap2Color"), TEXT("_Matcap2Mask"), true);
	W.Rim(TEXT("_EnableRimLighting"), TEXT("_RimLightColor"), TEXT("_RimTexture"), TEXT("_RimPower"));
	W.Emission(TEXT("_EnableEmission"), TEXT("_EmissionColor"), TEXT("_EmissionMap"), TEXT("_EmissionStrength"));
	W.Emission(TEXT("_EnableEmission1"), TEXT("_EmissionColor1"), TEXT("_EmissionMap1"), TEXT("_EmissionStrength1"), true);
	for(int32 I=0;I<2;++I)
	{
		const FString S=I==0?TEXT(""):TEXT("1"), T=I==0?TEXT("Emission.Emission"):TEXT("Emission.Emission2nd");
		if(!(I==0?D.Emission.bUseEmission:D.Emission.bUseEmission2nd)) { continue; }
		const FString Mask=TEXT("_EmissionMask")+S;
		W.Texture(Mask,T+TEXT("BlendMask"),EUnityShaderTextureRole::Mask,T+TEXT("BlendMask_ST"));
		const bool Invert=W.Toggle(TEXT("_EmissionMaskInvert")+S);
		W.Extract(Mask,T+TEXT("BlendMask"),FMath::Clamp(FMath::RoundToInt(W.Read(I==0?TEXT("_EmissionMaskChannel"):TEXT("_EmissionMask1Channel"))),0,3),Invert?-1:1,Invert?1:0,{TEXT("_EmissionMaskInvert")+S,I==0?TEXT("_EmissionMaskChannel"):TEXT("_EmissionMask1Channel")});
	}
	W.Outline(W.Has(TEXT("_EnableOutlines")) ? TEXT("_EnableOutlines") : TEXT("_EnableOutline"), W.Has(TEXT("_LineWidth")) ? TEXT("_LineWidth") : TEXT("_OutlineWidth"), W.Has(TEXT("_LineColor")) ? TEXT("_LineColor") : TEXT("_OutlineColor"), TEXT("_OutlineMask"), 1.0f);
	if (D.Outline.bUseOutline) { W.Extract(TEXT("_OutlineMask"),TEXT("Outline.OutlineWidthMask"),FMath::Clamp(FMath::RoundToInt(W.Read(TEXT("_OutlineMaskChannel"))),0,3),1,0,{TEXT("_OutlineMaskChannel")}); W.Texture(TEXT("_OutlineTexture"),TEXT("Outline.OutlineColorTex"),EUnityShaderTextureRole::Color,TEXT("Outline.OutlineColorTex_ST")); }
	const int32 AlphaMode=FMath::RoundToInt(W.Read(TEXT("_MainAlphaMaskMode"),2));
	if (W.HasTexture(TEXT("_AlphaMask")) && AlphaMode != 0)
	{
		W.Texture(TEXT("_AlphaMask"),TEXT("Main.AlphaMask"),EUnityShaderTextureRole::Mask,TEXT("Main.AlphaMask_ST"));
		D.Main.AlphaMaskMode = AlphaMode == 1 ? ElilToonLayerAlphaMode::Replace : ElilToonLayerAlphaMode::Multiply;
		int32 Channel=0, Count=0;
		for(int32 I=0;I<4;++I) { if(W.Read(FString(TEXT("_AlphaMask"))+FString::Chr(TEXT("RGBA")[I]),I==0?1:0)>0) { Channel=I; ++Count; } }
		if(Count==1) { W.Extract(TEXT("_AlphaMask"),TEXT("Main.AlphaMask"),Channel,1,0,{TEXT("_AlphaMaskR"),TEXT("_AlphaMaskG"),TEXT("_AlphaMaskB"),TEXT("_AlphaMaskA")}); }
		else { W.Warn(TEXT("Poiyomi combined alpha-mask channels reduced to red.")); }
		D.Main.AlphaMaskScale=W.Toggle(TEXT("_AlphaMaskInvert"))?-1:1; D.Main.AlphaMaskValue=(D.Main.AlphaMaskScale<0?1:0)+W.Read(TEXT("_AlphaMaskValue"));
		if(AlphaMode>2 || W.Read(TEXT("_AlphaMaskGamma"),1)!=1 || W.Read(TEXT("_AlphaMaskBlendStrength"),1)!=1) { W.Warn(TEXT("Poiyomi alpha-mask custom blend/gamma requires manual adjustment.")); }
	}
	if (W.Toggle(TEXT("_Matcap3Enable")) || W.Toggle(TEXT("_Matcap4Enable"))) { W.Warn(TEXT("Poiyomi MatCap layers beyond two are not converted.")); }
	for(int32 I=0;I<2;++I)
	{
		const FString S=I==0?TEXT(""):TEXT("1");
		if (!W.Toggle(TEXT("_DecalEnabled")+S)) { continue; }
		const FString Tex=TEXT("_DecalTexture")+S;
		if(W.Read(Tex+TEXT("UV"))!=0) { W.Warn(TEXT("Non-UV0 Poiyomi decal skipped: ")+Tex); continue; }
		const auto Pos=W.ReadColor(TEXT("_DecalPosition")+S,FLinearColor(0.5f,0.5f,0,0)), Size=W.ReadColor(TEXT("_DecalScale")+S,FLinearColor(1,1,1,0));
		const int32 DecalMode=FMath::RoundToInt(W.Read(TEXT("_DecalBlendType")+S));
		if (DecalMode!=0 && DecalMode!=2 && DecalMode!=8) { W.Warn(TEXT("Unsupported Poiyomi decal blend reduced to normal: ")+Tex); }
		Decal(W,Tex,TEXT("_DecalColor")+S,I+2,FVector2D(Pos.R,Pos.G),FVector2D(Size.R,Size.G),W.Read(TEXT("_DecalRotation")+S),DecalMode==2?3:DecalMode==8?1:0);
		const FString Target=I==0?TEXT("Main.Main2nd"):TEXT("Main.Main3rd");
		W.Extract(TEXT("_DecalMask"),Target+TEXT("BlendMask"),FMath::Clamp(FMath::RoundToInt(W.Read(FString::Printf(TEXT("_Decal%dMaskChannel"),I),I)),0,3));
		W.Warn(TEXT("Poiyomi decal converts static position, size and basic blend; custom alpha, mirroring and procedural effects require review."));
	}
	if(W.Toggle(TEXT("_DecalEnabled2")) || W.Toggle(TEXT("_DecalEnabled3"))) { W.Warn(TEXT("Poiyomi decals beyond two are not converted.")); }
	if (W.Plan.Identity.Profile == TEXT("Poiyomi/shared") || W.Plan.Identity.Profile.Contains(TEXT("7.3")) || W.Plan.Identity.Profile.Contains(TEXT("8."))) { W.Warn(TEXT("Poiyomi version-specific features outside the shared profile require manual adjustment.")); }
}

void ConvertSunao(FWriter& W)
{
	auto& D = W.Plan.Definition; D.Lighting.bUseShadow = W.Read(TEXT("_Shade"),0.3f) > 0;
	W.Scalar(TEXT("_Shade"), TEXT("Lighting.ShadowStrength"),0.3f);
	const float Shade = W.Read(TEXT("_ShadeColor"),0.5f); D.Lighting.ShadowColor1 = FLinearColor(Shade,Shade,Shade,1);
	W.Scalar(TEXT("_ShadeWidth"), TEXT("Lighting.ShadowBorder"),0.75f,0.5f);
	W.Scalar(TEXT("_ShadeGradient"), TEXT("Lighting.ShadowBlur"),0.75f,0.5f);
	W.Texture(TEXT("_ShadeMask"),TEXT("Lighting.ShadowStrengthMask"),EUnityShaderTextureRole::Mask);
	if (W.Toggle(TEXT("_ToonEnable"))) { D.Lighting.ShadowBlur *= 1-W.Read(TEXT("_ToonSharpness"),1); W.Warn(TEXT("Sunao multi-step Toon is approximated with lilToon shadow bands.")); }
	const float Alpha = W.Read(TEXT("_Alpha"),1); D.Main.BaseColor.A *= Alpha;
	for (auto& M : W.Plan.Mappings) { if (M.Source == TEXT("_Color.a")) { M.Scale = Alpha; } }
	W.Plan.Mappings.Add({TEXT("_Alpha"),TEXT("Main.BaseColor.A"),W.ReadColor(TEXT("_Color")).A,0});
	if (W.Plan.AnimatedProperties.Contains(TEXT("_Alpha")) && W.Plan.AnimatedProperties.Contains(TEXT("_Color"))) { W.NoAnimation(TEXT("Main.BaseColor.A")); W.Warn(TEXT("Sunao alpha and color alpha animate together; dynamic multiplication is unsupported.")); }
	W.Normal(TEXT("_BumpMap"));
	W.MatCap(FString(),TEXT("_MatCap"),TEXT("_MatCapColor"),TEXT("_MatCapMask"),false,W.Read(TEXT("_MatCapStrength"),1)>0);
	W.Scalar(TEXT("_MatCapStrength"),TEXT("MatCap.MatCapBlend"),1);
	W.Rim(TEXT("_RimLitEnable"),TEXT("_RimLitColor"),TEXT("_RimLitMask"),FString());
	// lilToon scales the rim by its color alpha and has no separate strength.
	D.Rim.RimColor.A *= W.Read(TEXT("_RimLit"),1);
	if (W.Plan.AnimatedProperties.Contains(TEXT("_RimLit"))) { W.Warn(TEXT("Animated Sunao rim strength is not converted.")); }
	W.Scalar(TEXT("_RimLitGradient"),TEXT("Rim.RimBlur"),1);
	W.Emission(TEXT("_EmissionEnable"),TEXT("_EmissionColor"),TEXT("_EmissionMap"),TEXT("_Emission"));
	W.Outline(TEXT("_OutLineEnable"),TEXT("_OutLineSize"),TEXT("_OutLineColor"),TEXT("_OutLineMask"),W.Toggle(TEXT("_OutLineFixScale"))?10:1);
	if(W.Toggle(TEXT("_DecalEnable")))
	{
		Decal(W,TEXT("_DecalTex"),TEXT("_DecalColor"),2,FVector2D(W.Read(TEXT("_DecalPosX"),0.5f),W.Read(TEXT("_DecalPosY"),0.5f)),FVector2D(W.Read(TEXT("_DecalSizeX"),0.5f),W.Read(TEXT("_DecalSizeY"),0.5f)),W.Read(TEXT("_DecalRotation")),0);
		W.Warn(TEXT("Sunao decal converts static bounds/color; mode, mirroring, emission and animation require review."));
	}
	if (D.RenderState.BlendMode != ElilToonBlendMode::Opaque && W.HasTexture(TEXT("_AlphaMask"))) { W.Texture(TEXT("_AlphaMask"),TEXT("Main.AlphaMask"),EUnityShaderTextureRole::Mask,TEXT("Main.AlphaMask_ST")); D.Main.AlphaMaskMode=ElilToonLayerAlphaMode::Multiply; }
	W.Warn(TEXT("Sunao lighting, rim and outline are approximated; animated emission waveforms are not baked."));
}

void ConvertArktoon(FWriter& W)
{
	auto& D = W.Plan.Definition; D.Lighting.bUseShadow = true;
	W.Normal(TEXT("_BumpMap")); W.Scalar(TEXT("_ShadowStrength"),TEXT("Lighting.ShadowStrength"),0.5f);
	W.Scalar(TEXT("_Shadowborder"),TEXT("Lighting.ShadowBorder"),0.6f); W.Scalar(TEXT("_ShadowborderBlur"),TEXT("Lighting.ShadowBlur"),0.05f);
	D.Lighting.ShadowColor1 = FLinearColor::Black;
	W.Texture(TEXT("_ShadowStrengthMask"),TEXT("Lighting.ShadowStrengthMask"),EUnityShaderTextureRole::Mask);
	if (W.Toggle(TEXT("_ShadowPlanBUsePlanB")))
	{
		W.Color(TEXT("_ShadowPlanBCustomShadowTextureRGB"),TEXT("Lighting.ShadowColor1"));
		if (W.Toggle(TEXT("_ShadowPlanBUseCustomShadowTexture"))) { W.Texture(TEXT("_ShadowPlanBCustomShadowTexture"),TEXT("Lighting.ShadowColorTex"),EUnityShaderTextureRole::Color); }
		W.Warn(TEXT("arktoon Plan B hue/saturation and lighting blend require manual adjustment."));
	}
	// arktoon 1.0 dropped the _UseMatcap/_UseShadowCap toggles and turns a cap off with blend mode Unused (3).
	// Its materials can keep a stale toggle from the earlier generation, so the toggles count only there.
	const bool bArktoon10 = W.Source.bShaderDeclaredPropertiesKnown
		? !W.Source.ShaderDeclaredProperties.Contains(TEXT("_UseMatcap"))
		: W.Has(TEXT("_ShadowCasterCulling")) || FMath::RoundToInt(W.Read(TEXT("_MatcapBlendMode"))) == 3 || FMath::RoundToInt(W.Read(TEXT("_ShadowCapBlendMode"))) == 3;
	const float UnusedByDefault = bArktoon10 ? 3 : 0;
	const int32 MatcapMode = FMath::RoundToInt(W.Read(TEXT("_MatcapBlendMode"), UnusedByDefault));
	const int32 ShadowCapMode = FMath::RoundToInt(W.Read(TEXT("_ShadowCapBlendMode"), UnusedByDefault));
	const bool bMatcap = MatcapMode != 3 && (bArktoon10 || W.Toggle(TEXT("_UseMatcap")));
	W.MatCap(FString(),TEXT("_MatcapTexture"),TEXT("_MatcapColor"),TEXT("_MatcapBlendMask"),false,bMatcap);
	W.Scalar(TEXT("_MatcapBlend"),TEXT("MatCap.MatCapBlend"),1);
	W.MatCap(FString(),TEXT("_ShadowCapTexture"),FString(),TEXT("_ShadowCapBlendMask"),true,ShadowCapMode != 3 && (bArktoon10 || W.Toggle(TEXT("_UseShadowCap"))));
	W.Value(TEXT("MatCap.MatCap2ndBlendMode"),3); W.Scalar(TEXT("_ShadowCapBlend"),TEXT("MatCap.MatCap2ndBlend"),1);
	W.Rim(TEXT("_UseRim"),TEXT("_RimColor"),TEXT("_RimTexture"),TEXT("_RimFresnelPower"));
	// lilToon scales the rim by its color alpha and has no separate strength.
	D.Rim.RimColor.A *= W.Read(TEXT("_RimBlend"),1);
	if (W.Plan.AnimatedProperties.Contains(TEXT("_RimBlend"))) { W.Warn(TEXT("Animated arktoon rim strength is not converted.")); }
	W.Emission(FString(),TEXT("_EmissionColor"),TEXT("_EmissionMap"),FString(),false,true);
	W.Outline(TEXT("_UseOutline"),TEXT("_OutlineWidth"),TEXT("_OutlineColor"),W.Toggle(TEXT("_UseOutlineWidthMask"))?TEXT("_OutlineWidthMask"):FString());
	if (W.Toggle(TEXT("_UseGloss"))) { D.Reflection.bUseReflection=true; W.Value(TEXT("Reflection.bApplySpecular"),1); W.Value(TEXT("Reflection.bApplyReflection"),0); W.Color(TEXT("_GlossColor"),TEXT("Reflection.ReflectionColor")); W.Scalar(TEXT("_GlossPower"),TEXT("Reflection.Smoothness"),0.5f); W.Warn(TEXT("arktoon Gloss is approximated by lilToon specular.")); }
	if (bMatcap && (MatcapMode == 1 || MatcapMode == 2)) { W.Warn(TEXT("arktoon MatCap Lighten/Screen is approximated by additive blending.")); }
	// arktoon keeps Cull Back in its passes and emits the back faces from its geometry shader.
	if (W.Toggle(TEXT("_UseDoubleSided"))) { D.RenderState.CullMode = ElilToonCullMode::Off; W.Warn(TEXT("arktoon back-face lighting and color shift are not converted.")); }
}

void ConvertUnlitWF(FWriter& W)
{
	auto& D = W.Plan.Definition; D.Lighting.bUseShadow = W.Toggle(TEXT("_TS_Enable"));
	if (D.Lighting.bUseShadow)
	{
		const int32 Steps=FMath::Clamp(FMath::RoundToInt(W.Read(TEXT("_TS_Steps"),2)),1,3);
		for(int32 I=0;I<Steps;++I)
		{
			const FString S=I==0?TEXT("_TS_1st"):I==1?TEXT("_TS_2nd"):TEXT("_TS_3rd");
			const FString T=I==0?TEXT("Lighting.Shadow"):I==1?TEXT("Lighting.Shadow2nd"):TEXT("Lighting.Shadow3rd");
			W.Color(S+TEXT("Color"),FString::Printf(TEXT("Lighting.ShadowColor%d"),I+1),FLinearColor(0.8f,0.8f,0.8f,1));
			W.Texture(S+TEXT("Tex"),T+TEXT("ColorTex"),EUnityShaderTextureRole::Color);
			W.Scalar(S+TEXT("Border"),T+TEXT("Border"),I==0?0.4f:0.2f); W.Scalar(S+TEXT("Feather"),T+TEXT("Blur"),0.05f);
		}
		W.Scalar(TEXT("_TS_Power"),TEXT("Lighting.ShadowStrength"),1);
		W.Extract(TEXT("_TS_MaskTex"),TEXT("Lighting.ShadowStrengthMask"),0,W.Toggle(TEXT("_TS_InvMaskVal"))?1:-1,W.Toggle(TEXT("_TS_InvMaskVal"))?0:1,{TEXT("_TS_InvMaskVal")});
	}
	W.Normal(TEXT("_BumpMap"),TEXT("_BumpScale"),W.Toggle(TEXT("_NM_Enable")));
	W.MatCap(TEXT("_HL_Enable"),TEXT("_HL_MatcapTex"),TEXT("_HL_MatcapColor"),TEXT("_HL_MaskTex"));
	W.MatCap(TEXT("_HL_Enable_1"),TEXT("_HL_MatcapTex_1"),TEXT("_HL_MatcapColor_1"),TEXT("_HL_MaskTex_1"),true);
	if (W.Has(TEXT("_TR_Enable")))
	{
		W.Rim(TEXT("_TR_Enable"),TEXT("_TR_Color"),FString(),TEXT("_TR_Exponent"));
		W.Scalar(TEXT("_TR_Width"),TEXT("Rim.RimBorder"),0.1f,-1,1); W.Scalar(TEXT("_TR_Feather"),TEXT("Rim.RimBlur"),0.05f);
		W.Extract(TEXT("_TR_MaskTex"),TEXT("Rim.RimColorTex"),0,W.Toggle(TEXT("_TR_InvMaskVal"))?-1:1,W.Toggle(TEXT("_TR_InvMaskVal"))?1:0,{TEXT("_TR_InvMaskVal")});
	}
	else { W.Rim(TEXT("_RM_Enable"),TEXT("_RM_Color"),TEXT("_RM_MaskTex"),TEXT("_RM_Power")); }
	W.Emission(TEXT("_ES_Enable"),TEXT("_EmissionColor"),TEXT("_EmissionMap"));
	W.Outline(TEXT("_TL_Enable"),TEXT("_TL_LineWidth"),TEXT("_TL_LineColor"),TEXT("_TL_MaskTex"));
	if (W.Toggle(TEXT("_NM_InvConvex"))) { W.Warn(TEXT("UnlitWF DirectX normal convention requires source normal import verification; no second Y flip applied.")); }
	W.Warn(TEXT("UnlitWF light-source response and MatCap composition are approximations."));
}
}
