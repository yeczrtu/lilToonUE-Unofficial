#pragma once

#include "CoreMinimal.h"
#include "lilToonRenderState.h"

class UTexture2D;

// What the importer reads from a Unity lilToon material: the values the renderer draws, in lilToon's units and
// defaults, and the switches of the features it does not draw, which the import report lists.

enum class ElilToonSourceUnityColorSpace : uint8 { Gamma = 0, Linear = 1 };
enum class ElilToonLayerAlphaMode : uint8 { None = 0, Replace = 1, Multiply = 2, Add = 3, Subtract = 4 };
enum class ElilToonShadowColorType : uint8 { Texture = 0, LUT = 1 };
enum class ElilToonShadowMaskType : uint8 { Strength = 0, Flat = 1, SDF = 2 };
enum class ElilToonBlendOperation : uint8 { Normal = 0, Add = 1, Screen = 2, Multiply = 3 };
enum class ElilToonUVMode : uint8 { UV0 = 0, UV1 = 1, UV2 = 2, UV3 = 3, MatCap = 4 };
enum class ElilToonDissolveMode : uint8 { None = 0, Alpha = 1, UV = 2, Position = 3 };
enum class ElilToonOutlineVertexColorMode : uint8 { None = 0, RedWidth = 1, AlphaWidthRgbDirection = 2 };
enum class ElilToonBlendMode : uint8 { Opaque = 0, Cutout = 1, Transparent = 2, Refraction = 3, RefractionBlur = 4, Gem = 5, Fur = 6, FurCutout = 7 };
enum class ElilToonMaterialRole : uint8 { Surface = 0, FakeShadowOnly = 1, FurOnly = 2 };
enum class ElilToonTransparentPassMode : uint8 { Normal = 0, OnePass = 1, TwoPass = 2 };

struct FlilToonImportMaterialParameters
{
	ElilToonSourceUnityColorSpace SourceUnityColorSpace = ElilToonSourceUnityColorSpace::Linear;
	int32 UnityRenderQueue = -1;
};

struct FlilToonMainMaterialParameters
{
	UTexture2D* MainTex = nullptr;
	FLinearColor MainTex_ST = FLinearColor(1.0f, 1.0f, 0.0f, 0.0f);
	FLinearColor MainTex_ScrollRotate = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
	FLinearColor MainTexHSVG = FLinearColor(0.0f, 1.0f, 1.0f, 1.0f);
	float MainGradationStrength = 0.0f;
	UTexture2D* MainGradationTex = nullptr;
	UTexture2D* MainColorAdjustMask = nullptr;
	bool bInvisible = false;
	FLinearColor BaseColor = FLinearColor::White;
	bool bFlipBackfaceNormal = false;
	bool bShiftBackfaceUV = false;
	FLinearColor BackfaceColor = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
	bool bUseMain2ndTex = false;
	bool bUseMain3rdTex = false;
	ElilToonLayerAlphaMode AlphaMaskMode = ElilToonLayerAlphaMode::None;
	bool bUseDither = false;
	UTexture2D* AlphaMask = nullptr;
	FLinearColor AlphaMask_ST = FLinearColor(1.0f, 1.0f, 0.0f, 0.0f);
	float AlphaMaskScale = 1.0f;
	float AlphaMaskValue = 0.0f;
	bool bUseUDIMDiscard = false;
	float AlphaCutoff = 0.5f;
};

struct FlilToonLightingMaterialParameters
{
	FLinearColor FakeShadowColor = FLinearColor(0.925f, 0.7f, 0.74f, 1.0f);
	FLinearColor FakeShadowVector = FLinearColor(0.0f, 0.0f, 0.0f, 0.05f);
	FLinearColor ShadowColor1 = FLinearColor(0.82f, 0.76f, 0.85f, 1.0f);
	bool bUseShadow = false;
	ElilToonShadowColorType ShadowColorType = ElilToonShadowColorType::Texture;
	UTexture2D* ShadowColorTex = nullptr;
	float ShadowNormalStrength = 1.0f;
	FLinearColor ShadowColor2 = FLinearColor(0.68f, 0.66f, 0.79f, 1.0f);
	UTexture2D* Shadow2ndColorTex = nullptr;
	FLinearColor ShadowColor3 = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
	UTexture2D* Shadow3rdColorTex = nullptr;
	FLinearColor ShadowBorderColor = FLinearColor(1.0f, 0.1f, 0.0f, 1.0f);
	float ShadowBorderRange = 0.08f;
	float BackfaceForceShadow = 0.0f;
	float ShadowMainStrength = 0.0f;
	float ShadowEnvStrength = 0.0f;
	float ShadowBorder = 0.5f;
	float ShadowBlur = 0.1f;
	float Shadow2ndBorder = 0.15f;
	float Shadow2ndBlur = 0.1f;
	float Shadow2ndNormalStrength = 1.0f;
	float Shadow2ndReceive = 0.0f;
	float Shadow3rdBorder = 0.25f;
	float Shadow3rdBlur = 0.1f;
	float Shadow3rdNormalStrength = 1.0f;
	float Shadow3rdReceive = 0.0f;
	float ShadowStrength = 1.0f;
	ElilToonShadowMaskType ShadowMaskType = ElilToonShadowMaskType::Strength;
	float ShadowReceive = 0.0f;
	float ShadowFlatBorder = 1.0f;
	float ShadowFlatBlur = 1.0f;
	UTexture2D* ShadowStrengthMask = nullptr;
	float ShadowStrengthMaskLOD = 0.0f;
	UTexture2D* ShadowBlurMask = nullptr;
	float ShadowBlurMaskLOD = 0.0f;
	UTexture2D* ShadowBorderMask = nullptr;
	float ShadowBorderMaskLOD = 0.0f;
	FLinearColor ShadowAOShift = FLinearColor(1.0f, 0.0f, 1.0f, 0.0f);
	FLinearColor ShadowAOShift2 = FLinearColor(1.0f, 0.0f, 1.0f, 0.0f);
	bool bShadowPostAO = false;
	bool bUseRimShade = false;
	FLinearColor DistanceFade = FLinearColor(10.0f, 1.0f, 0.0f, 0.0f);
	bool bUseBacklight = false;
	FLinearColor LightDirectionOverride = FLinearColor(0.001f, 0.002f, 0.001f, 0.0f);
	float AsUnlit = 0.0f;
	float MonochromeLighting = 0.0f;
	float LightMinLimit = 0.05f;
	float LightMaxLimit = 1.0f;
	float AAStrength = 1.0f;
};

struct FlilToonNormalMaterialParameters
{
	bool bUseBumpMap = false;
	UTexture2D* NormalMap = nullptr;
	FLinearColor NormalMap_ST = FLinearColor(1.0f, 1.0f, 0.0f, 0.0f);
	float NormalMapScale = 1.0f;
	bool bUseBump2ndMap = false;
	bool bUseParallax = false;
};

struct FlilToonReflectionMaterialParameters
{
	bool bUseAnisotropy = false;
	bool bUseReflection = false;
};

struct FlilToonMatCapMaterialParameters
{
	bool bUseMatCap = false;
	UTexture2D* MatCapTex = nullptr;
	FLinearColor MatCapTex_ST = FLinearColor(1.0f, 1.0f, 0.0f, 0.0f);
	bool bMatCapZRotCancel = true;
	bool bMatCapPerspective = true;
	float MatCapLod = 0.0f;
	FLinearColor MatCapColor = FLinearColor::White;
	float MatCapBlend = 1.0f;
	UTexture2D* MatCapBlendMask = nullptr;
	FLinearColor MatCapBlendMask_ST = FLinearColor(1.0f, 1.0f, 0.0f, 0.0f);
	ElilToonBlendOperation MatCapBlendMode = ElilToonBlendOperation::Add;
	float MatCapEnableLighting = 1.0f;
	float MatCapShadowMask = 0.0f;
	bool bMatCapApplyTransparency = true;
	float MatCapMainStrength = 0.0f;
	bool bMatCapBackfaceMask = false;
	float MatCapNormalStrength = 1.0f;
	bool bMatCapCustomNormal = false;
	bool bUseMatCap2nd = false;
};

struct FlilToonRimMaterialParameters
{
	bool bUseRim = false;
	UTexture2D* RimColorTex = nullptr;
	FLinearColor RimColorTex_ST = FLinearColor(1.0f, 1.0f, 0.0f, 0.0f);
	FLinearColor RimColor = FLinearColor(0.66f, 0.5f, 0.48f, 1.0f);
	FLinearColor RimIndirColor = FLinearColor::White;
	float RimNormalStrength = 1.0f;
	float RimMainStrength = 0.0f;
	bool bRimBackfaceMask = true;
	float RimPower = 3.5f;
	float RimBorder = 0.5f;
	float RimBlur = 0.65f;
	float RimEnableLighting = 1.0f;
	float RimShadowMask = 0.5f;
	bool bRimApplyTransparency = true;
	float RimDirStrength = 0.0f;
	float RimDirRange = 0.0f;
	float RimIndirRange = 0.0f;
	float RimIndirBorder = 0.5f;
	float RimIndirBlur = 0.1f;
	ElilToonBlendOperation RimBlendMode = ElilToonBlendOperation::Add;
};

struct FlilToonGlitterMaterialParameters
{
	bool bUseGlitter = false;
};

struct FlilToonEmissionMaterialParameters
{
	bool bUseEmission = false;
	UTexture2D* EmissionTex = nullptr;
	FLinearColor EmissionTex_ST = FLinearColor(1.0f, 1.0f, 0.0f, 0.0f);
	FLinearColor EmissionTex_ScrollRotate = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
	ElilToonUVMode EmissionTexUVMode = ElilToonUVMode::UV0;
	FLinearColor EmissionColor = FLinearColor::White;
	float EmissionStrength = 1.0f;
	UTexture2D* EmissionBlendMask = nullptr;
	FLinearColor EmissionBlendMask_ST = FLinearColor(1.0f, 1.0f, 0.0f, 0.0f);
	FLinearColor EmissionBlendMask_ScrollRotate = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
	bool bEmissionUseGrad = false;
	float EmissionBlinkStrength = 0.0f;
	bool bEmissionBlinkSequence = false;
	float EmissionBlinkSpeed = 3.141593f;
	float EmissionBlinkOffset = 0.0f;
	float EmissionFluorescence = 0.0f;
	float EmissionMainStrength = 0.0f;
	ElilToonBlendOperation EmissionBlendMode = ElilToonBlendOperation::Add;
	bool bUseEmission2nd = false;
};

struct FlilToonAudioLinkMaterialParameters
{
	bool bUseAudioLink = false;
};

struct FlilToonDissolveMaterialParameters
{
	ElilToonDissolveMode DissolveMode = ElilToonDissolveMode::None;
	bool bIDMaskCompile = false;
};

struct FlilToonOutlineMaterialParameters
{
	bool bUseOutline = false;
	UTexture2D* OutlineWidthMask = nullptr;
	UTexture2D* OutlineVectorTex = nullptr;
	float OutlineVectorScale = 1.0f;
	UTexture2D* OutlineColorTex = nullptr;
	FLinearColor OutlineColorTex_ST = FLinearColor(1.0f, 1.0f, 0.0f, 0.0f);
	FLinearColor OutlineColorTex_ScrollRotate = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
	FLinearColor OutlineTexHSVG = FLinearColor(0.0f, 1.0f, 1.0f, 1.0f);
	FLinearColor OutlineColor = FLinearColor(0.6f, 0.56f, 0.73f, 1.0f);
	FLinearColor OutlineLitColor = FLinearColor(1.0f, 0.2f, 0.0f, 0.0f);
	float OutlineWidth = 0.08f;
	float OutlineEnableLighting = 1.0f;
	bool bOutlineLitApplyTex = false;
	float OutlineLitScale = 10.0f;
	float OutlineLitOffset = -8.0f;
	bool bOutlineDeleteMesh = false;
	float OutlineFixWidth = 0.5f;
	ElilToonOutlineVertexColorMode OutlineVertexR2Width = ElilToonOutlineVertexColorMode::None;
	float OutlineZBias = 0.0f;
	ElilToonCullMode OutlineCullMode = ElilToonCullMode::Front;
	ElilToonRenderBlendFactor OutlineSrcBlend = ElilToonRenderBlendFactor::One;
	ElilToonRenderBlendFactor OutlineDstBlend = ElilToonRenderBlendFactor::Zero;
	ElilToonRenderBlendOperation OutlineBlendOp = ElilToonRenderBlendOperation::Add;
	bool bOutlineZWrite = true;
	ElilToonZTest OutlineZTest = ElilToonZTest::Less;
	int32 OutlineColorMask = 15;
	int32 OutlineStencilRef = 0;
	int32 OutlineStencilReadMask = 255;
	int32 OutlineStencilWriteMask = 255;
	ElilToonStencilCompare OutlineStencilComp = ElilToonStencilCompare::Always;
	ElilToonStencilOperation OutlineStencilPass = ElilToonStencilOperation::Keep;
	ElilToonStencilOperation OutlineStencilFail = ElilToonStencilOperation::Keep;
	ElilToonStencilOperation OutlineStencilZFail = ElilToonStencilOperation::Keep;
};

struct FlilToonTessellationMaterialParameters
{
	bool bEnabled = false;
};

struct FlilToonRenderStateMaterialParameters
{
	ElilToonBlendMode BlendMode = ElilToonBlendMode::Opaque;
	ElilToonMaterialRole MaterialRole = ElilToonMaterialRole::Surface;
	bool bAsOverlay = false;
	ElilToonTransparentPassMode TransparentPassMode = ElilToonTransparentPassMode::Normal;
	ElilToonCullMode CullMode = ElilToonCullMode::Back;
	ElilToonRenderBlendFactor SrcBlend = ElilToonRenderBlendFactor::One;
	ElilToonRenderBlendFactor DstBlend = ElilToonRenderBlendFactor::Zero;
	ElilToonRenderBlendOperation BlendOp = ElilToonRenderBlendOperation::Add;
	bool bZWrite = true;
	ElilToonZTest ZTest = ElilToonZTest::LessEqual;
	int32 ColorMask = 15;
	int32 StencilRef = 0;
	int32 StencilReadMask = 255;
	int32 StencilWriteMask = 255;
	ElilToonStencilCompare StencilComp = ElilToonStencilCompare::Always;
	ElilToonStencilOperation StencilPass = ElilToonStencilOperation::Keep;
	ElilToonStencilOperation StencilFail = ElilToonStencilOperation::Keep;
	ElilToonStencilOperation StencilZFail = ElilToonStencilOperation::Keep;
};

struct FlilToonMaterialDefinition
{
	FlilToonImportMaterialParameters Import;
	FlilToonMainMaterialParameters Main;
	FlilToonLightingMaterialParameters Lighting;
	FlilToonNormalMaterialParameters Normal;
	FlilToonReflectionMaterialParameters Reflection;
	FlilToonMatCapMaterialParameters MatCap;
	FlilToonRimMaterialParameters Rim;
	FlilToonGlitterMaterialParameters Glitter;
	FlilToonEmissionMaterialParameters Emission;
	FlilToonAudioLinkMaterialParameters AudioLink;
	FlilToonDissolveMaterialParameters Dissolve;
	FlilToonOutlineMaterialParameters Outline;
	FlilToonTessellationMaterialParameters Tessellation;
	FlilToonRenderStateMaterialParameters RenderState;
};
