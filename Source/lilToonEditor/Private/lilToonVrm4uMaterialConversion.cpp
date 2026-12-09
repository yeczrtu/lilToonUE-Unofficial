#include "lilToonVrm4uMaterialConversion.h"

#include "Algo/AllOf.h"
#include "Engine/Texture2D.h"
#include "ImageCore.h"
#include "lilToonColor.h"
#include "lilToonCompiledMaterial.h"
#include "lilToonMToonShading.h"
#include "lilToonVrm4uMaterialAccess.h"
#include "MaterialShared.h"
#include "Materials/MaterialInstanceConstant.h"
#include "UObject/UnrealType.h"

namespace lilToon::Vrm4u
{
namespace
{
constexpr float Tolerance = 1.0e-4f;

bool IsBlack(const FLinearColor& Color)
{
	return FMath::Abs(Color.R) < 1.0e-6f && FMath::Abs(Color.G) < 1.0e-6f && FMath::Abs(Color.B) < 1.0e-6f;
}

bool IsTransparentLike(ElilToonBlendMode Mode)
{
	return Mode == ElilToonBlendMode::Transparent || Mode == ElilToonBlendMode::Refraction ||
		Mode == ElilToonBlendMode::RefractionBlur || Mode == ElilToonBlendMode::Gem || Mode == ElilToonBlendMode::Fur;
}

bool IsCutoutLike(ElilToonBlendMode Mode)
{
	return Mode == ElilToonBlendMode::Cutout || Mode == ElilToonBlendMode::FurCutout;
}

FString BlendModeName(ElilToonBlendMode Mode)
{
	return StaticEnum<ElilToonBlendMode>()->GetNameStringByValue(static_cast<int64>(Mode));
}

bool IsBrighterInAnyChannel(const FLinearColor& Color, const FLinearColor& Than)
{
	return Color.R > Than.R + Tolerance || Color.G > Than.G + Tolerance || Color.B > Than.B + Tolerance;
}

/** True for a small texture whose every pixel is opaque white (such as a generated white texture). */
bool IsOpaqueWhite(UTexture2D* Texture)
{
	if (!Texture || !Texture->Source.IsValid() || Texture->Source.GetSizeX() * Texture->Source.GetSizeY() > 64 * 64) { return false; }
	FImage Image;
	if (!Texture->Source.GetMipImage(Image, 0)) { return false; }
	FImage Bgra;
	Image.CopyTo(Bgra, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	return Algo::AllOf(Bgra.AsBGRA8(), [](const FColor& Pixel) { return Pixel == FColor::White; });
}

/** The linear color lilToon renders for a Definition color (lilToonMaterialInstanceParameters.cpp's policy). */
FLinearColor DefinitionToLinear(const FlilToonMaterialDefinition& Definition, const FLinearColor& Color)
{
	return Definition.Import.SourceUnityColorSpace == ElilToonSourceUnityColorSpace::Linear
		? ::lilToon::Color::UnitySerializedToLinear(Color) : Color;
}

/** Reports every enabled lilToon feature the VRM4U writer did not use. */
void AuditUnconvertedFeatures(const FlilToonMaterialDefinition& D, FlilToonEditorOperationResult& Result)
{
	// Features this writer carries over.
	static const TSet<FString> Written = {
		TEXT("Lighting.bUseShadow"), TEXT("Normal.bUseBumpMap"), TEXT("Rim.bUseRim"), TEXT("MatCap.bUseMatCap"),
		TEXT("Emission.bUseEmission"), TEXT("Outline.bUseOutline")};
	TArray<FString> Dropped;
	const UScriptStruct* Struct = FlilToonMaterialDefinition::StaticStruct();
	for (TFieldIterator<FStructProperty> Group(Struct); Group; ++Group)
	{
		const void* GroupData = Group->ContainerPtrToValuePtr<void>(&D);
		for (TFieldIterator<FBoolProperty> Field(Group->Struct); Field; ++Field)
		{
			const FString Path = Group->GetName() + TEXT(".") + Field->GetName();
			if (Field->GetName().StartsWith(TEXT("bUse")) && Field->GetPropertyValue_InContainer(GroupData) && !Written.Contains(Path))
			{
				Dropped.Add(Path);
			}
		}
	}
	if (D.Tessellation.bEnabled) { Dropped.Add(TEXT("Tessellation")); }
	if (D.Dissolve.DissolveMode != ElilToonDissolveMode::None) { Dropped.Add(TEXT("Dissolve")); }
	if (D.Main.AlphaMaskMode != ElilToonLayerAlphaMode::None) { Dropped.Add(TEXT("Main.AlphaMask")); }
	if (D.Lighting.bUseShadow && D.Lighting.ShadowColor2.A > Tolerance) { Dropped.Add(TEXT("Lighting.Shadow2nd")); }
	if (D.Lighting.bUseShadow && D.Lighting.ShadowColor3.A > Tolerance) { Dropped.Add(TEXT("Lighting.Shadow3rd")); }
	if (D.Lighting.bUseShadow && D.Lighting.ShadowBorderRange > Tolerance && D.Lighting.ShadowBorderColor.A > Tolerance) { Dropped.Add(TEXT("Lighting.ShadowBorderColor")); }
	if (D.Lighting.bUseShadow && (D.Lighting.ShadowStrengthMask || D.Lighting.ShadowBorderMask || D.Lighting.ShadowBlurMask)) { Dropped.Add(TEXT("Lighting.Shadow masks")); }
	if (D.Lighting.AsUnlit > Tolerance) { Dropped.Add(TEXT("Lighting.AsUnlit")); }
	if (D.Outline.bUseOutline && D.Outline.OutlineColorTex) { Dropped.Add(TEXT("Outline.OutlineColorTex")); }
	if (D.Outline.bUseOutline && D.Outline.OutlineVectorTex) { Dropped.Add(TEXT("Outline.OutlineVectorTex")); }
	if (D.RenderState.MaterialRole != ElilToonMaterialRole::Surface) { Dropped.Add(TEXT("RenderState.MaterialRole")); }
	if (D.RenderState.TransparentPassMode != ElilToonTransparentPassMode::Normal) { Dropped.Add(TEXT("RenderState.TransparentPassMode")); }
	if (D.RenderState.StencilComp != ElilToonStencilCompare::Always || D.RenderState.StencilPass != ElilToonStencilOperation::Keep) { Dropped.Add(TEXT("RenderState.Stencil")); }
	if (!Dropped.IsEmpty())
	{
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uFeatureNotConverted"),
			TEXT("VRM4U's MToon has no counterpart for these lilToon settings, which were left out: ") + FString::Join(Dropped, TEXT(", ")));
	}
}
}

bool BuildlilToonDefinition(const UMaterialInstance& Source, FWhiteTextureProvider GetWhiteTexture, FChannelMaskProvider GetChannelMask,
	FlilToonMaterialDefinition& OutDefinition, FlilToonEditorOperationResult& Result)
{
	const EMaterialKind Kind = Classify(Source);
	if (Kind != EMaterialKind::MToon)
	{
		Result.Add(EMessageSeverity::Error, TEXT("Vrm4uNotMToon"), Kind == EMaterialKind::None
			? TEXT("This is not a VRM4U material (its parent is not loaded from VRM4U).")
			: Kind == EMaterialKind::Outline
			? TEXT("This is VRM4U's separate outline material; convert the main material, whose outline settings it copies.")
			: TEXT("This VRM4U material is not an MToon material; only MToon materials are converted."));
		return false;
	}
	FMaterialReader R(Source);
	const bool bVrm10 = R.Bool(EParam::Vrm10Mode, false);
	// Definition colors are Unity-serialized; emission colors are linear (lilToon's [HDR] colors).
	auto Color = [&R, bVrm10](EParam Param, const FLinearColor& Default)
	{
		return ::lilToon::Color::LinearToUnitySerialized(DecodeColor(R.Vector(Param, Default), bVrm10));
	};

	FlilToonMaterialDefinition D;
	// The neutral base every other toon shader's conversion starts from (PlanUnityShaderConversion).
	D.Lighting.ShadowBorderColor = FLinearColor::Black;
	D.Lighting.ShadowBorderRange = 0.0f;
	D.Lighting.ShadowColor2 = D.Lighting.ShadowColor3 = FLinearColor(0, 0, 0, 0);
	D.Rim.bUseRim = D.Outline.bUseOutline = D.Reflection.bUseReflection = false;

	// Render state: the instance's effective state. VRM4U's own blend and cull scalars stay zero for
	// VRM 1.0 and are not updated when the parent changes.
	const EBlendMode Blend = Source.GetBlendMode();
	const bool bTransparent = IsTranslucentBlendMode(Blend);
	const bool bOpaqueFlag = R.Bool(EParam::Opaque, false);
	const bool bCutout = !bTransparent && Blend == BLEND_Masked && !bOpaqueFlag;
	D.RenderState.BlendMode = bTransparent ? ElilToonBlendMode::Transparent : bCutout ? ElilToonBlendMode::Cutout : ElilToonBlendMode::Opaque;
	D.RenderState.bZWrite = !bTransparent;
	D.RenderState.SrcBlend = bTransparent ? ElilToonRenderBlendFactor::SrcAlpha : ElilToonRenderBlendFactor::One;
	D.RenderState.DstBlend = bTransparent ? ElilToonRenderBlendFactor::OneMinusSrcAlpha : ElilToonRenderBlendFactor::Zero;
	D.Outline.OutlineSrcBlend = D.RenderState.SrcBlend;
	D.Outline.OutlineDstBlend = D.RenderState.DstBlend;
	D.RenderState.CullMode = Source.IsTwoSided() ? ElilToonCullMode::Off : ElilToonCullMode::Back;
	D.RenderState.PreCullMode = D.RenderState.CullMode;
	D.Main.AlphaCutoff = bCutout ? Source.GetOpacityMaskClipValue() : 0.5f;
	D.Import.UnityRenderQueue = bTransparent ? 3000 : bCutout ? 2450 : 2000;
	if (Blend != BLEND_Opaque && Blend != BLEND_Masked && Blend != BLEND_Translucent)
	{
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uBlendApproximated"), TEXT("The material's blend mode is drawn as ordinary alpha blending."));
	}

	const FLinearColor BaseLinear = DecodeColor(R.Vector(EParam::BaseColor, FLinearColor::White), bVrm10);
	const FLinearColor ShadeLinear = DecodeColor(R.Vector(EParam::ShadeColor, FLinearColor::White), bVrm10);
	UTexture* const MainTexture = R.Texture(EParam::MainTex);
	UTexture* const ShadeTexture = R.Texture(EParam::ShadeTex);
	D.Main.BaseColor = ::lilToon::Color::LinearToUnitySerialized(BaseLinear);
	D.Main.MainTex = Cast<UTexture2D>(MainTexture);

	D.Lighting.bUseShadow = true;
	D.Lighting.ShadowColor1 = ::lilToon::Color::LinearToUnitySerialized(ShadeLinear);
	if (ShadeTexture == MainTexture && IsBrighterInAnyChannel(ShadeLinear, BaseLinear))
	{
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uShadeCappedByLit"),
			TEXT("The shade color is brighter than the lit color in some channel; lilToon keeps the shade no brighter than the lit color, so those channels are darker in shade than in VRM4U."));
	}
	// MToon's shade is ShadeTex * ShadeColor, while lilToon multiplies its shadow color by the lit color
	// unless a shadow texture is set: an unset shade texture becomes an opaque white one.
	D.Lighting.ShadowColorTex = Cast<UTexture2D>(ShadeTexture);
	if (!D.Lighting.ShadowColorTex)
	{
		D.Lighting.ShadowColorTex = GetWhiteTexture();
		if (!D.Lighting.ShadowColorTex)
		{
			Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uShadeApproximated"), TEXT("No white texture could be made, so the shade color is multiplied by the lit color."));
		}
	}
	const float Shift = R.Scalar(EParam::ShadeShift, 0.0f);
	const float Toony = R.Scalar(EParam::ShadeToony, 0.9f);
	const MToonShading::FWindow Window = bVrm10 ? MToonShading::MToon1Window(Shift, Toony) : MToonShading::MToon0Window(Shift, Toony);
	D.Lighting.ShadowBorder = MToonShading::ToShadowBorder(Window);
	D.Lighting.ShadowBlur = MToonShading::ToShadowBlur(Window);
	D.Lighting.ShadowReceive = R.Scalar(EParam::ReceiveShadowRate, 1.0f);
	D.Lighting.MonochromeLighting = R.Scalar(EParam::LightColorAttenuation, 0.0f);

	D.Normal.NormalMap = R.Bool(EParam::UseNormalMap, true) ? Cast<UTexture2D>(R.Texture(EParam::NormalTex)) : nullptr;
	D.Normal.bUseBumpMap = D.Normal.NormalMap != nullptr;
	D.Normal.NormalMapScale = R.Scalar(EParam::NormalScale, 1.0f);

	// Parametric rim: pow(1 - NdotV + lift, power), added. lilToon keeps the whole 0..1 range of its
	// fresnel term (border 0.5, blur 1) and has no lift.
	D.Rim.RimColor = Color(EParam::RimColor, FLinearColor::Black);
	D.Rim.RimColorTex = Cast<UTexture2D>(R.Texture(EParam::RimTex));
	D.Rim.RimPower = R.Scalar(EParam::RimFresnelPower, 5.0f);
	D.Rim.RimBorder = 0.5f;
	D.Rim.RimBlur = 1.0f;
	D.Rim.RimEnableLighting = R.Scalar(EParam::RimLightingMix, bVrm10 ? 1.0f : 0.0f);
	// A black placeholder in a multiplying slot turns the feature off.
	D.Rim.bUseRim = R.Bool(EParam::UseRim, true) && !IsBlack(D.Rim.RimColor) && R.GetPlaceholder(EParam::RimTex) != EPlaceholder::Black;
	const float RimLift = R.Scalar(EParam::RimLift, 0.0f);
	if (D.Rim.bUseRim && FMath::Abs(RimLift) > Tolerance)
	{
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uRimLiftApproximated"),
			FString::Printf(TEXT("The rim lift (%g) has no lilToon counterpart; the rim is narrower than in VRM4U."), RimLift));
	}

	D.MatCap.MatCapTex = R.Bool(EParam::UseMatCap, true) ? Cast<UTexture2D>(R.Texture(EParam::MatCapTex)) : nullptr;
	D.MatCap.bUseMatCap = D.MatCap.MatCapTex != nullptr;
	D.MatCap.MatCapBlendMode = ElilToonBlendOperation::Add;

	D.Emission.EmissionColor = DecodeColor(R.Vector(EParam::EmissionColor, FLinearColor::Black), bVrm10);
	// lilToon weights the emission by the color's alpha; MToon ignores it.
	D.Emission.EmissionColor.A = 1.0f;
	D.Emission.EmissionTex = R.Bool(EParam::UseEmissionMap, true) ? Cast<UTexture2D>(R.Texture(EParam::EmissionTex)) : nullptr;
	D.Emission.EmissionStrength = 1.0f;
	D.Emission.bUseEmission = !IsBlack(D.Emission.EmissionColor) && R.GetPlaceholder(EParam::EmissionTex) != EPlaceholder::Black;

	// The outline width is centimetres in both modes (VRM4U scales VRM 1.0's metres by 100).
	const int32 OutlineMode = FMath::RoundToInt(R.Scalar(EParam::OutlineWidthMode, 0.0f));
	D.Outline.bUseOutline = OutlineMode != 0;
	D.Outline.OutlineWidth = R.Scalar(EParam::OutlineWidth, 0.0f);
	D.Outline.OutlineColor = Color(EParam::OutlineColor, FLinearColor::Black);
	D.Outline.OutlineEnableLighting = R.Scalar(EParam::OutlineLightingMix, 1.0f);
	D.Outline.OutlineWidthMask = Cast<UTexture2D>(R.Texture(EParam::OutlineWidthTex));
	if (D.Outline.OutlineWidthMask && bVrm10)
	{
		// MToon 1.0 reads the width multiplier from G, lilToon from R (as MToon 0.x does).
		D.Outline.OutlineWidthMask = GetChannelMask(*D.Outline.OutlineWidthMask, 1);
	}
	D.Outline.OutlineFixWidth = OutlineMode == 2 ? 1.0f : 0.0f;
	if (OutlineMode == 2)
	{
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uScreenOutlineApproximated"), TEXT("lilToon has no screen-space outline; its fixed width (OutlineFixWidth 1) keeps the width on screen only closer than 1 m to the camera and is world-space beyond."));
	}

	// UV animation: lilToon scrolls the main texture only, by UV per second and radians per second.
	const float ScrollX = R.Scalar(EParam::UvAnimScrollX, 0.0f);
	const float ScrollY = R.Scalar(EParam::UvAnimScrollY, 0.0f);
	const float Rotation = R.Scalar(EParam::UvAnimRotation, 0.0f);
	const bool bUvAnimation = R.Bool(EParam::UseUvAnim, true) &&
		(FMath::Abs(ScrollX) > Tolerance || FMath::Abs(ScrollY) > Tolerance || FMath::Abs(Rotation) > Tolerance);
	UTexture* UvMask = R.Texture(EParam::UvAnimMaskTex);
	if (bUvAnimation)
	{
		D.Main.MainTex_ScrollRotate = FLinearColor(ScrollX, ScrollY, 0.0f, Rotation * UE_TWO_PI);
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uUvAnimationApproximated"), UvMask
			? TEXT("The UV animation moves only the main texture, and its mask is not converted.")
			: TEXT("The UV animation moves only the main texture."));
	}

	if (Source.GetShadingModels().IsLit())
	{
		Result.Add(EMessageSeverity::Info, TEXT("Vrm4uLitShadingReplaced"), TEXT("VRM4U's lit (UE lighting) shading is replaced by lilToon's toon lighting."));
	}

	// Additional lights add up, as for every other toon shader conversion.
	D.Lighting.AdditionalLightBlendMode = ElilToonAdditionalLightBlendMode::Add;
	D.Outline.OutlineAdditionalLightBlendMode = ElilToonAdditionalLightBlendMode::Add;
	D.Fur.FurAdditionalLightBlendMode = ElilToonAdditionalLightBlendMode::Add;
	::lilToon::CompiledMaterial::NormalizeDefinition(D);

	for (const EParam Param : {EParam::MainTex, EParam::ShadeTex, EParam::OutlineWidthTex, EParam::UvAnimMaskTex})
	{
		const EPlaceholder Placeholder = R.GetPlaceholder(Param);
		const FString Name = GetParamSpec(Param).Candidates[0].ToString();
		if (Placeholder == EPlaceholder::Black || Placeholder == EPlaceholder::Gray)
		{
			Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uPlaceholderApproximated"),
				FString::Printf(TEXT("%s holds VRM4U's %s placeholder texture, which was converted as no texture (white)."), *Name, Placeholder == EPlaceholder::Black ? TEXT("black") : TEXT("gray")));
		}
		else if (Placeholder == EPlaceholder::MissingTexture)
		{
			Result.Add(EMessageSeverity::Info, TEXT("Vrm4uMissingTexture"),
				FString::Printf(TEXT("%s holds VRM4U's missing-texture grid, which was converted as no texture (white)."), *Name));
		}
	}
	for (const FString& Texture : R.GetSkippedVrm4uTextures())
	{
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uTextureNotCopied"), TEXT("A texture inside VRM4U's content is not referenced from lilToon assets: ") + Texture);
	}
	const TArray<FString> Unread = R.GetUnreadOverrides();
	if (!Unread.IsEmpty())
	{
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uSettingNotConverted"),
			TEXT("These VRM4U settings have no MToon counterpart and were not converted: ") + FString::Join(Unread, TEXT(", ")));
	}
	OutDefinition = MoveTemp(D);
	return true;
}

bool WriteVrm4uMaterial(const FlilToonMaterialDefinition& D, ETarget Target, UMaterialInstanceConstant& Output,
	FNormalMapResolver ResolveNormalMap, FChannelMaskProvider GetChannelMask, FlilToonEditorOperationResult& Result)
{
	const ElilToonBlendMode Mode = D.RenderState.BlendMode;
	// An invisible lilToon material draws nothing: a cutout whose every pixel is clipped.
	const bool bInvisible = D.Main.bInvisible;
	const bool bTranslucent = !bInvisible && IsTransparentLike(Mode);
	const bool bCutout = bInvisible || IsCutoutLike(Mode);
	if (bInvisible)
	{
		Result.Add(EMessageSeverity::Info, TEXT("Vrm4uInvisible"), TEXT("The lilToon material is invisible, so the VRM4U material clips every pixel."));
	}
	else if (Mode != ElilToonBlendMode::Opaque && Mode != ElilToonBlendMode::Cutout && Mode != ElilToonBlendMode::Transparent)
	{
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uBlendApproximated"),
			FString::Printf(TEXT("The %s render mode is drawn as plain %s."), *BlendModeName(Mode), bTranslucent ? TEXT("translucency") : TEXT("cutout")));
	}
	const bool bTwoSided = D.RenderState.CullMode != ElilToonCullMode::Back;
	if (D.RenderState.CullMode == ElilToonCullMode::Front)
	{
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uFrontCullApproximated"), TEXT("VRM4U cannot cull front faces; the material is two-sided."));
	}

	FString Error;
	UMaterialInterface* Parent = ResolveTargetParent(Target, bTranslucent, bTwoSided, Error);
	if (Parent && bTranslucent && !IsTranslucentBlendMode(*Parent))
	{
		// VRM4U's subsurface sets use their opaque materials for translucent ones too.
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uTranslucencyNotDrawn"),
			FString::Printf(TEXT("%s is not translucent, so the material's transparency is drawn as a cutout."), *Parent->GetName()));
	}
	if (!Parent)
	{
		Result.Add(EMessageSeverity::Error, TEXT("Vrm4uParentUnavailable"), Error);
		return false;
	}
	if (Output.Parent != Parent) { Output.SetParentEditorOnly(Parent); }
	// A rerun starts from the parent's values, so nothing from an earlier conversion lingers.
	Output.ClearParameterValuesEditorOnly();

	FMaterialWriter W(Output);
	FLinearColor BaseColor = DefinitionToLinear(D, D.Main.BaseColor);
	if (bInvisible) { BaseColor.A = 0.0f; }
	auto Color = [&D](const FLinearColor& Value) { return EncodeColor(DefinitionToLinear(D, Value), true); };
	if (D.Import.SourceUnityColorSpace != ElilToonSourceUnityColorSpace::Linear)
	{
		Result.Add(EMessageSeverity::Info, TEXT("Vrm4uGammaSource"), TEXT("The material comes from a Gamma Unity project; its colors are written as they are."));
	}

	W.Bool(EParam::Vrm10Mode, true);
	W.Bool(EParam::Opaque, !bTranslucent && !bCutout);
	// An untextured slot gets VRM4U's white placeholder, as its importer does; the parents' own default is a grid.
	UTexture2D* const White = LoadWhiteTexture();
	if (!White)
	{
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uWhiteTextureMissing"), TEXT("VRM4U's white placeholder texture could not be loaded, so untextured slots show the parent's default texture."));
	}
	auto OrWhite = [White](UTexture2D* Texture) -> UTexture* { return Texture ? Texture : White; };
	UTexture2D* const MainTex = D.Main.MainTex;
	W.Vector(EParam::BaseColor, EncodeColor(BaseColor, true));
	W.Texture(EParam::MainTex, OrWhite(MainTex));

	// lilToon's shade is lerp(Lit, min(Shadow, Lit), ShadowStrength) per channel, with Lit = BaseColor * MainTex
	// and Shadow = ShadowColorTex * ShadowColor1 (Lit * ShadowColor1 without a shadow texture);
	// MToon's shade is ShadeTex * ShadeColor. Both match exactly unless the shadow texture is another picture.
	float Shift = 0.0f;
	float Toony = 0.9f;
	FLinearColor Shade = BaseColor;
	UTexture* ShadeTexture = OrWhite(MainTex);
	if (D.Lighting.bUseShadow)
	{
		const float Strength = FMath::Clamp(D.Lighting.ShadowStrength, 0.0f, 1.0f);
		const FLinearColor Shadow = DefinitionToLinear(D, D.Lighting.ShadowColor1);
		auto Mix = [Strength](float Lit, float Dark) { return FMath::Lerp(Lit, FMath::Min(Dark, Lit), Strength); };
		UTexture2D* const ShadowTex = D.Lighting.ShadowColorTex;
		if (!ShadowTex)
		{
			Shade = FLinearColor(BaseColor.R * Mix(1.0f, Shadow.R), BaseColor.G * Mix(1.0f, Shadow.G), BaseColor.B * Mix(1.0f, Shadow.B));
		}
		else if (ShadowTex == MainTex || (IsOpaqueWhite(ShadowTex) && (!MainTex || IsOpaqueWhite(MainTex))))
		{
			Shade = FLinearColor(Mix(BaseColor.R, Shadow.R), Mix(BaseColor.G, Shadow.G), Mix(BaseColor.B, Shadow.B));
		}
		else
		{
			Shade = FMath::Lerp(FLinearColor::White, Shadow, Strength);
			ShadeTexture = ShadowTex;
			Result.Add(EMessageSeverity::Info, TEXT("Vrm4uShadowTextureApproximated"),
				TEXT("The shadow color texture is not the main texture: VRM4U multiplies it by the shade color, while lilToon also blends it with the lit color by its alpha and the shadow strength and keeps the shade no brighter than the lit color."));
		}
		MToonShading::MToon1FromWindow(MToonShading::FromShadowBorderBlur(D.Lighting.ShadowBorder, D.Lighting.ShadowBlur), Shift, Toony);
	}
	Shade.A = BaseColor.A;
	W.Vector(EParam::ShadeColor, EncodeColor(Shade, true));
	W.Texture(EParam::ShadeTex, ShadeTexture);
	W.Scalar(EParam::ShadeShift, Shift);
	W.Scalar(EParam::ShadeToony, Toony);
	W.Scalar(EParam::ReceiveShadowRate, D.Lighting.ShadowReceive);
	W.Scalar(EParam::LightColorAttenuation, D.Lighting.MonochromeLighting);

	UTexture2D* Normal = D.Normal.bUseBumpMap ? D.Normal.NormalMap.Get() : nullptr;
	if (Normal && Normal->CompressionSettings != TC_Normalmap && W.GetSamplerType(EParam::NormalTex) == SAMPLERTYPE_Normal)
	{
		// A Normal sampler only accepts normal-map compression; the source texture stays as it is.
		Normal = ResolveNormalMap(*Normal);
	}
	W.Texture(EParam::NormalTex, Normal);
	W.Scalar(EParam::NormalScale, Normal ? D.Normal.NormalMapScale : 1.0f);

	if (D.Rim.bUseRim)
	{
		// lilToon scales the rim amount by the color's alpha.
		const FLinearColor Rim = DefinitionToLinear(D, D.Rim.RimColor);
		W.Vector(EParam::RimColor, EncodeColor(FLinearColor(Rim.R * Rim.A, Rim.G * Rim.A, Rim.B * Rim.A, 1.0f), true));
		W.Texture(EParam::RimTex, D.Rim.RimColorTex);
		W.Scalar(EParam::RimFresnelPower, D.Rim.RimPower);
		W.Scalar(EParam::RimLift, 0.0f);
		W.Scalar(EParam::RimLightingMix, D.Rim.RimEnableLighting);
		if (!FMath::IsNearlyEqual(D.Rim.RimBorder, 0.5f, Tolerance) || !FMath::IsNearlyEqual(D.Rim.RimBlur, 1.0f, Tolerance))
		{
			Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uRimApproximated"), TEXT("The rim's border and blur have no MToon counterpart; the full fresnel range is used."));
		}
		if (D.Rim.RimBlendMode != ElilToonBlendOperation::Add || D.Rim.RimMainStrength > Tolerance)
		{
			Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uRimApproximated"), TEXT("MToon's rim only adds its color; the rim's blend mode and main color strength are not converted."));
		}
	}
	else
	{
		W.Vector(EParam::RimColor, FLinearColor::Black);
		W.Texture(EParam::RimTex, nullptr);
	}

	// MToon's MatCap adds the texture over the whole surface; a lilToon MatCap limited by a mask would spread.
	const bool bMatCap = D.MatCap.bUseMatCap && D.MatCap.MatCapTex && D.MatCap.MatCapBlendMode == ElilToonBlendOperation::Add && !D.MatCap.MatCapBlendMask;
	W.Texture(EParam::MatCapTex, bMatCap ? D.MatCap.MatCapTex.Get() : nullptr);
	if (D.MatCap.bUseMatCap && !bMatCap)
	{
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uMatCapNotConverted"), D.MatCap.MatCapBlendMask
			? TEXT("MToon's MatCap has no mask, and this MatCap is limited by a blend mask, so it was left out instead of covering the whole surface.")
			: TEXT("MToon's MatCap only adds; this MatCap does not, so it was left out."));
	}
	else if (bMatCap && (!FMath::IsNearlyEqual(D.MatCap.MatCapBlend, 1.0f, Tolerance) || !DefinitionToLinear(D, D.MatCap.MatCapColor).Equals(FLinearColor::White, Tolerance)))
	{
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uMatCapApproximated"), TEXT("VRM4U adds the MatCap texture as it is; its color and strength are not converted."));
	}

	if (D.Emission.bUseEmission)
	{
		// lilToon adds Tex * Color * BlendMask weighted by their alpha and the strength; MToon adds Color * Tex.
		const FlilToonEmissionMaterialParameters& E = D.Emission;
		const float Weight = E.EmissionColor.A * FMath::Max(E.EmissionStrength, 0.0f);
		W.Vector(EParam::EmissionColor, FLinearColor(E.EmissionColor.R * Weight, E.EmissionColor.G * Weight, E.EmissionColor.B * Weight, 1.0f));
		// A blend mask alone is the emission texture's equivalent; MToon multiplies only one texture.
		W.Texture(EParam::EmissionTex, E.EmissionTex ? E.EmissionTex.Get() : E.EmissionBlendMask.Get());
		TArray<FString> Dropped;
		if (E.EmissionTex && E.EmissionBlendMask) { Dropped.Add(TEXT("blend mask")); }
		if (E.EmissionBlendMode != ElilToonBlendOperation::Add) { Dropped.Add(TEXT("blend mode")); }
		if (E.EmissionMainStrength > Tolerance) { Dropped.Add(TEXT("main color strength")); }
		if (E.EmissionFluorescence > Tolerance) { Dropped.Add(TEXT("fluorescence")); }
		if (E.bEmissionUseGrad && E.EmissionGradTex) { Dropped.Add(TEXT("gradation")); }
		if (E.EmissionBlinkStrength > Tolerance) { Dropped.Add(TEXT("blink")); }
		if (FMath::Abs(E.EmissionParallaxDepth) > Tolerance) { Dropped.Add(TEXT("parallax")); }
		if (E.EmissionTexUVMode != ElilToonUVMode::UV0 || !E.EmissionTex_ST.Equals(FLinearColor(1, 1, 0, 0), Tolerance) ||
			!E.EmissionTex_ScrollRotate.Equals(FLinearColor(0, 0, 0, 0), Tolerance))
		{
			Dropped.Add(TEXT("UV settings"));
		}
		if (!Dropped.IsEmpty())
		{
			Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uEmissionApproximated"),
				TEXT("MToon's emission is its color times one texture; these lilToon emission settings were not converted: ") + FString::Join(Dropped, TEXT(", ")));
		}
	}
	else
	{
		W.Vector(EParam::EmissionColor, FLinearColor::Black);
		W.Texture(EParam::EmissionTex, nullptr);
	}

	if (D.Outline.bUseOutline && !bInvisible)
	{
		// lilToon's width is world-space; OutlineFixWidth only narrows it closer than 1 m to the camera.
		W.Scalar(EParam::OutlineWidthMode, 1.0f);
		if (D.Outline.OutlineFixWidth > Tolerance)
		{
			Result.Add(EMessageSeverity::Info, TEXT("Vrm4uOutlineFixWidthApproximated"),
				FString::Printf(TEXT("lilToon narrows the outline closer than 1 m to the camera (OutlineFixWidth %g); VRM4U keeps its world-space width there."), D.Outline.OutlineFixWidth));
		}
		W.Scalar(EParam::OutlineWidth, D.Outline.OutlineWidth);
		W.Vector(EParam::OutlineColor, Color(D.Outline.OutlineColor));
		W.Scalar(EParam::OutlineLightingMix, D.Outline.OutlineEnableLighting);
		// lilToon reads the width mask from R; the MToon 1.0 output reads G.
		W.Texture(EParam::OutlineWidthTex, D.Outline.OutlineWidthMask ? GetChannelMask(*D.Outline.OutlineWidthMask, 0) : nullptr);
	}
	else
	{
		W.Scalar(EParam::OutlineWidthMode, 0.0f);
		W.Scalar(EParam::OutlineWidth, 0.0f);
	}

	const FLinearColor& ScrollRotate = D.Main.MainTex_ScrollRotate;
	W.Scalar(EParam::UvAnimScrollX, ScrollRotate.R);
	W.Scalar(EParam::UvAnimScrollY, ScrollRotate.G);
	W.Scalar(EParam::UvAnimRotation, ScrollRotate.A / UE_TWO_PI);
	if (FMath::Abs(ScrollRotate.B) > Tolerance || !D.Main.MainTex_ST.Equals(FLinearColor(1, 1, 0, 0), Tolerance))
	{
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uMainTexTransformNotConverted"), TEXT("The main texture's tiling, offset and fixed angle have no MToon counterpart."));
	}

	FMaterialInstanceBasePropertyOverrides Overrides;
	if (bCutout)
	{
		Overrides.bOverride_OpacityMaskClipValue = true;
		Overrides.OpacityMaskClipValue = bInvisible ? 0.5f : D.Main.AlphaCutoff;
	}
	W.Commit(Overrides);
	if (!W.GetMissing().IsEmpty())
	{
		Result.Add(EMessageSeverity::Warning, TEXT("Vrm4uParameterMissing"),
			FString::Printf(TEXT("%s does not have these parameters, so they were not written: %s"), *Parent->GetName(), *FString::Join(W.GetMissing(), TEXT(", "))));
	}
	AuditUnconvertedFeatures(D, Result);
	return true;
}
}
