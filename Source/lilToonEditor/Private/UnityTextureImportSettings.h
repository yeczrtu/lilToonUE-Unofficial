#pragma once

#include "CoreMinimal.h"
#include "Engine/TextureDefines.h"

/**
 * Unity TextureImporter / IHVImageFormatImporter rules. Every setting comes from the texture's own
 * .meta; a field the .meta does not carry takes Unity's TextureImporter default. Nothing here reads
 * texture names or the material properties that sample a texture.
 */
namespace lilToon::UnityTextureImport
{
/** Serialized textureType values: the public TextureImporterType enum plus the legacy values -1, 3, 5
 *  and 9, which Unity 2022.3 upgrades in a .meta below TextureImporter serializedVersion 4 (measured
 *  with hand-written .meta files). */
enum class EUnityTextureImporterType : int32
{
	/** Upgraded like an Advanced texture: Normal map or Lightmap by its flags, otherwise Default. */
	SerializedAdvanced = -1,
	Default = 0,
	NormalMap = 1,
	GUI = 2,
	/** Obsolete Cubemap/Reflection: upgraded to Default with a Cube shape. */
	LegacyCubemap = 3,
	Cookie = 4,
	/** Obsolete Advanced. */
	LegacyAdvanced = 5,
	Lightmap = 6,
	Cursor = 7,
	Sprite = 8,
	/** Obsolete HDRI: upgraded to Default with a Cube shape. */
	LegacyHDRI = 9,
	SingleChannel = 10,
	Shadowmask = 11,
	DirectionalLightmap = 12
};

/** TextureImporterAlphaSource, serialized as alphaUsage. */
enum class EUnityTextureAlphaUsage : int32
{
	None = 0,
	FromInput = 1,
	FromGrayScale = 2
};

enum class EUnityTextureImporterCompression : int32
{
	Uncompressed = 0,
	Compressed = 1,
	CompressedHQ = 2,
	CompressedLQ = 3
};

enum class EUnityTextureImporterShape : int32
{
	Texture2D = 1,
	TextureCube = 2,
	Texture2DArray = 4,
	Texture3D = 8
};

/** Unity TextureImporterGenerateCubemap: how a Cube texture reads its 2D source image. */
enum class EUnityTextureImporterGenerateCubemap : int32
{
	Spheremap = 1,
	Cylindrical = 2,
	SimpleSpheremap = 3,
	NiceSpheremap = 4,
	FullCubemap = 5,
	AutoCubemap = 6
};

/** TextureImporterNPOTScale. */
enum class EUnityTextureNPOTScale : int32
{
	None = 0,
	ToNearest = 1,
	ToLarger = 2,
	ToSmaller = 3
};

/** Which Unity importer the .meta names. */
enum class EUnityTextureImporterKind : uint8
{
	/** No TextureImporter or IHVImageFormatImporter block: Unity would create a default TextureImporter. */
	Missing,
	TextureImporter,
	/** DDS/KTX/PVR/ASTC: the file's own pixel format and mips are kept; only sRGB and sampling are set. */
	IHVImageFormatImporter
};

enum class ESourceChannelTransform : uint8
{
	None,
	RedToAlpha,
	AlphaToRed
};

/** Identity swizzle: R, G, B, A each read their own channel. */
constexpr uint32 UnityIdentitySwizzle = 0x03020100u;

struct FPlatformSettings
{
	bool bPresent = false;
	FString BuildTarget;
	bool bHasOverridden = false;
	bool bOverridden = false;
	bool bHasTextureFormat = false;
	int32 TextureFormat = -1;
	bool bHasTextureCompression = false;
	int32 TextureCompression = static_cast<int32>(EUnityTextureImporterCompression::Compressed);
	bool bHasCompressionQuality = false;
	int32 CompressionQuality = 50;
	bool bHasCrunchedCompression = false;
	bool bCrunchedCompression = false;
	bool bHasMaxTextureSize = false;
	int32 MaxTextureSize = 2048;
};

/** The .meta fields as serialized. bHas* is false when the field is absent. */
struct FImporterSettings
{
	EUnityTextureImporterKind Kind = EUnityTextureImporterKind::Missing;
	bool bHasImporterSerializedVersion = false;
	int32 ImporterSerializedVersion = 0;

	/** platformSettings (Unity 5.5+, also written as an empty list). */
	bool bHasPlatformSettings = false;
	FPlatformSettings DefaultPlatform;
	FPlatformSettings StandalonePlatform;

	bool bHasLegacyTextureFormat = false;
	int32 LegacyTextureFormat = -1;
	bool bHasLegacyTextureCompression = false;
	int32 LegacyTextureCompression = static_cast<int32>(EUnityTextureImporterCompression::Compressed);
	bool bHasLegacyCompressionQuality = false;
	int32 LegacyCompressionQuality = 50;
	bool bHasLegacyMaxTextureSize = false;
	int32 LegacyMaxTextureSize = 2048;

	bool bHasTextureType = false;
	int32 TextureType = static_cast<int32>(EUnityTextureImporterType::Default);
	bool bHasSRGBTexture = false;
	bool bSRGBTexture = true;
	bool bHasLinearTexture = false;
	bool bLinearTexture = false;
	/** normalMap / bumpmap.externalNormalMap: the legacy Advanced "Normal Map" import type. */
	bool bNormalMapFlag = false;
	/** lightmap: the legacy Advanced "Lightmap" import type. */
	bool bLightmapFlag = false;
	bool bHasAlphaUsage = false;
	int32 AlphaUsage = static_cast<int32>(EUnityTextureAlphaUsage::FromInput);
	bool bHasGrayScaleToAlpha = false;
	bool bGrayScaleToAlpha = false;
	bool bHasSingleChannelComponent = false;
	int32 SingleChannelComponent = 0;
	bool bHasSwizzle = false;
	uint32 Swizzle = UnityIdentitySwizzle;

	bool bConvertToNormalMap = false;
	bool bHasHeightScale = false;
	float HeightScale = 0.25f;
	bool bHasNormalMapFilter = false;
	int32 NormalMapFilter = 0;
	bool bHasFlipGreenChannel = false;
	bool bFlipGreenChannel = false;

	bool bHasEnableMipMap = false;
	bool bEnableMipMap = true;
	bool bHasMipMapMode = false;
	int32 MipMapMode = 0;
	bool bHasBorderMipMap = false;
	bool bBorderMipMap = false;
	bool bHasMipMapsPreserveCoverage = false;
	bool bMipMapsPreserveCoverage = false;
	bool bHasAlphaTestReferenceValue = false;
	float AlphaTestReferenceValue = 0.5f;
	bool bHasFadeOut = false;
	bool bFadeOut = false;
	bool bHasNPOTScale = false;
	int32 NPOTScale = static_cast<int32>(EUnityTextureNPOTScale::ToNearest);

	/** textureSettings.serializedVersion; absent in the Unity 5.4 and earlier schema. */
	bool bHasTextureSettingsVersion = false;
	bool bHasFilterMode = false;
	int32 FilterMode = -1;
	bool bHasMipBias = false;
	float MipBias = 0.0f;
	bool bHasWrapMode = false;
	int32 WrapMode = -1;
	bool bHasWrapU = false;
	int32 WrapU = -1;
	bool bHasWrapV = false;
	int32 WrapV = -1;

	bool bHasTextureShape = false;
	int32 TextureShape = static_cast<int32>(EUnityTextureImporterShape::Texture2D);
	bool bHasGenerateCubemap = false;
	int32 GenerateCubemap = static_cast<int32>(EUnityTextureImporterGenerateCubemap::AutoCubemap);
	bool bHasCubemapConvolution = false;
	int32 CubemapConvolution = 0;

	/** Unity 5.4 and earlier: platform data lives in the top-level fields and buildTargetSettings. */
	bool IsLegacySchema() const;

	/**
	 * The platform settings Unity uses on Win64: DefaultTexturePlatform (or the legacy top-level
	 * fields) with an overridden Standalone entry over it, starting from Unity's defaults
	 * (Automatic, Compressed, quality 50, 2048). Returns false when the .meta carries none of them.
	 */
	bool GetEffectivePlatformSettings(FPlatformSettings& OutSettings, FString& OutSource) const;
};

/** Unity's color texture shape after legacy upgrades (the obsolete Cubemap type is a Cube). */
int32 GetEffectiveTextureShape(const FImporterSettings& Settings);

struct FSourceCharacteristics
{
	bool bHasAlpha = false;
	bool bHDR = false;
};

enum class EDecisionSeverity : uint8
{
	Info,
	Warning
};

struct FDecisionDiagnostic
{
	FString Code;
	FString Message;
	EDecisionSeverity Severity = EDecisionSeverity::Warning;
};

/** How Unity imports and samples the texture, resolved from FImporterSettings. */
struct FTextureRules
{
	EUnityTextureImporterKind Kind = EUnityTextureImporterKind::Missing;
	/** Effective TextureImporterType after the legacy upgrades (Advanced -> Default or NormalMap). */
	int32 TextureType = static_cast<int32>(EUnityTextureImporterType::Default);
	bool bNormalMap = false;
	/** The importer's sRGB (Color Texture) setting; normal maps are always linear. */
	bool bSRGB = true;
	EUnityTextureAlphaUsage AlphaUsage = EUnityTextureAlphaUsage::FromInput;
	uint32 Swizzle = UnityIdentitySwizzle;
	/** NormalMap with Create from Grayscale. */
	bool bNormalFromGrayscale = false;
	float Bumpiness = 0.25f;
	/** TextureImporterNormalFilter: 0 Smooth (forward differences), 1 Sharp (Sobel). */
	int32 NormalMapFilter = 0;
	/** Unity's Flip Green Channel (normal maps). */
	bool bUnityFlipGreenChannel = false;

	TextureFilter Filter = TF_Bilinear;
	TextureAddress AddressX = TA_Wrap;
	TextureAddress AddressY = TA_Wrap;
	/** False for IHVImageFormatImporter: the file's own mips are kept. */
	bool bControlsMipmaps = true;
	bool bMipmaps = true;
	bool bPreserveBorder = false;
	bool bPreserveCoverage = false;
	float AlphaTestReferenceValue = 0.5f;
	float MipBias = 0.0f;
	EUnityTextureNPOTScale NPOTScale = EUnityTextureNPOTScale::ToNearest;
	/** 0 when Unity sets no limit (IHVImageFormatImporter). */
	int32 MaxTextureSize = 2048;
	int32 CompressionQuality = 50;
	int32 TextureShape = static_cast<int32>(EUnityTextureImporterShape::Texture2D);

	/** Fields absent from the .meta that took Unity's default, for the report. */
	TArray<FString> DefaultedFields;
	TArray<FDecisionDiagnostic> Diagnostics;
};

struct FBuildDecision
{
	TextureCompressionSettings CompressionSettings = TC_Default;
	bool bCompressionNoAlpha = false;
	bool bCompressionForceAlpha = false;
	bool bCompressionNone = false;
	bool bNormalizeNormals = false;
	bool bForceLinear = false;
	bool bAutomatic = true;
	bool bUsesEightBitChannels = true;
	/** IHVImageFormatImporter: keep the compression the Unreal DDS import chose for the file's format. */
	bool bKeepFactoryCompression = false;
	ESourceChannelTransform SourceChannelTransform = ESourceChannelTransform::None;
	FString Description;
	TArray<FDecisionDiagnostic> Diagnostics;
};

FImporterSettings ParseImporterSettings(const FString& MetaText);
FTextureRules ResolveTextureRules(const FImporterSettings& Settings);
FBuildDecision ResolveBuildDecision(
	const FImporterSettings& ImporterSettings,
	const FTextureRules& Rules,
	const FSourceCharacteristics& Source);

/** Whether Unity's swizzle, alpha source or normal-from-grayscale rewrite the source pixels. */
bool RequiresSourcePixelRules(const FTextureRules& Rules);

/**
 * Applies Unity's source pixel rules to stored (still encoded) channel values: the swizzle, then
 * Create from Grayscale for a normal map or the Alpha Source otherwise. Pixels are row-major with
 * row 0 at the top of the image; Unity's +V is up the image.
 */
void ApplySourcePixelRules(
	TArrayView64<FLinearColor> Pixels,
	int32 Width,
	int32 Height,
	const FTextureRules& Rules);

void ApplySourceChannelTransform(
	TArrayView64<FColor> Pixels,
	ESourceChannelTransform Transform);

/** Unity's Non-Power of 2 size for one axis (ties of To Nearest go to the larger size). */
int32 ResolveNPOTScaledSize(int32 Size, EUnityTextureNPOTScale Scale);

FString GetUnityTextureFormatName(int32 Format);

/** Strength of Create from Grayscale: slope per pixel of 0..1 heights times this factor. */
constexpr float UnityBumpinessToSlopeScale = 32.0f;
}
