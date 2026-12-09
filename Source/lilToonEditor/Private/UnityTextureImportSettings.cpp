#include "UnityTextureImportSettings.h"

#include "UnityYamlPrimitives.h"

namespace lilToon::UnityTextureImport
{
namespace
{
enum class EFormatPolicy : uint8
{
	DXT1,
	DXT5,
	RGB565,
	Alpha8,
	R8,
	R16,
	Uncompressed8,
	RHalf,
	RGBAHalf,
	RFloat,
	RGBAFloat,
	BC4,
	BC5,
	BC6H,
	BC7,
	Unsupported8,
	UnsupportedHDR
};

struct FFormatMapping
{
	int32 UnityFormat;
	const TCHAR* Name;
	EFormatPolicy Policy;
	bool bExact;
};

constexpr FFormatMapping GFormatMappings[] = {
	{ 1, TEXT("Alpha8"), EFormatPolicy::Alpha8, true },
	{ 2, TEXT("ARGB16"), EFormatPolicy::Unsupported8, false },
	{ 3, TEXT("RGB24"), EFormatPolicy::Uncompressed8, true },
	{ 4, TEXT("RGBA32"), EFormatPolicy::Uncompressed8, true },
	{ 5, TEXT("ARGB32"), EFormatPolicy::Uncompressed8, true },
	{ 7, TEXT("RGB16"), EFormatPolicy::RGB565, true },
	{ 9, TEXT("R16"), EFormatPolicy::R16, true },
	{ 10, TEXT("DXT1"), EFormatPolicy::DXT1, true },
	{ 12, TEXT("DXT5"), EFormatPolicy::DXT5, true },
	{ 13, TEXT("RGBA16"), EFormatPolicy::Unsupported8, false },
	{ 15, TEXT("RHalf"), EFormatPolicy::RHalf, true },
	{ 16, TEXT("RGHalf"), EFormatPolicy::RGBAHalf, false },
	{ 17, TEXT("RGBAHalf"), EFormatPolicy::RGBAHalf, true },
	{ 18, TEXT("RFloat"), EFormatPolicy::RFloat, true },
	{ 19, TEXT("RGFloat"), EFormatPolicy::RGBAFloat, false },
	{ 20, TEXT("RGBAFloat"), EFormatPolicy::RGBAFloat, true },
	{ 22, TEXT("RGB9E5"), EFormatPolicy::RGBAHalf, false },
	{ 24, TEXT("BC6H"), EFormatPolicy::BC6H, true },
	{ 25, TEXT("BC7"), EFormatPolicy::BC7, true },
	{ 26, TEXT("BC4"), EFormatPolicy::BC4, true },
	{ 27, TEXT("BC5"), EFormatPolicy::BC5, true },
	{ 28, TEXT("DXT1Crunched"), EFormatPolicy::DXT1, true },
	{ 29, TEXT("DXT5Crunched"), EFormatPolicy::DXT5, true },
	{ 62, TEXT("RG16"), EFormatPolicy::Uncompressed8, false },
	{ 63, TEXT("R8"), EFormatPolicy::R8, true },
	{ 72, TEXT("RG32"), EFormatPolicy::RGBAFloat, false },
	{ 73, TEXT("RGB48"), EFormatPolicy::RGBAFloat, false },
	{ 74, TEXT("RGBA64"), EFormatPolicy::RGBAFloat, false }
};

const TCHAR* const GPlatformSettingsKey = TEXT("platformSettings");
const TCHAR* const GBuildTargetSettingsKey = TEXT("buildTargetSettings");
const TCHAR* const GTextureSettingsKey = TEXT("textureSettings");
const TCHAR* const GMipmapsKey = TEXT("mipmaps");
const TCHAR* const GBumpmapKey = TEXT("bumpmap");

int32 CountLeadingWhitespace(const FString& Line)
{
	int32 Count = 0;
	while (Count < Line.Len() && FChar::IsWhitespace(Line[Count]))
	{
		++Count;
	}
	return Count;
}

bool SplitKeyValue(const FString& Trimmed, FString& OutKey, FString& OutValue)
{
	int32 Colon = INDEX_NONE;
	if (!Trimmed.FindChar(TEXT(':'), Colon) || Colon == 0)
	{
		return false;
	}
	OutKey = Trimmed.Left(Colon).TrimEnd();
	OutValue = Trimmed.Mid(Colon + 1).TrimStartAndEnd();
	return true;
}

int32 ToInt(const FString& Value)
{
	return static_cast<int32>(ParseInt64Value(Value, 0));
}

bool ToBool(const FString& Value)
{
	return ParseInt64Value(Value, 0) != 0;
}

bool TryReadInt(const FString& Line, const TCHAR* Key, int32& OutValue)
{
	FString Value;
	if (!ExtractInlineValue(Line, Key, Value))
	{
		return false;
	}
	OutValue = ToInt(Value);
	return true;
}

bool TryReadBool(const FString& Line, const TCHAR* Key, bool& OutValue)
{
	int32 Value = 0;
	if (!TryReadInt(Line, Key, Value))
	{
		return false;
	}
	OutValue = Value != 0;
	return true;
}

void ParsePlatformSettingLine(const FString& TrimmedLine, FPlatformSettings& Settings)
{
	FString BuildTarget;
	if (ExtractInlineValue(TrimmedLine, TEXT("buildTarget"), BuildTarget))
	{
		Settings.BuildTarget = StripUnityYamlScalar(BuildTarget);
		return;
	}

	int32 IntValue = 0;
	bool BoolValue = false;
	if (TryReadInt(TrimmedLine, TEXT("textureFormat"), IntValue) ||
		TryReadInt(TrimmedLine, TEXT("format"), IntValue))
	{
		Settings.bHasTextureFormat = true;
		Settings.TextureFormat = IntValue;
	}
	else if (TryReadInt(TrimmedLine, TEXT("textureCompression"), IntValue))
	{
		Settings.bHasTextureCompression = true;
		Settings.TextureCompression = IntValue;
	}
	else if (TryReadInt(TrimmedLine, TEXT("compressionQuality"), IntValue))
	{
		Settings.bHasCompressionQuality = true;
		Settings.CompressionQuality = IntValue;
	}
	else if (TryReadBool(TrimmedLine, TEXT("crunchedCompression"), BoolValue))
	{
		Settings.bHasCrunchedCompression = true;
		Settings.bCrunchedCompression = BoolValue;
	}
	else if (TryReadBool(TrimmedLine, TEXT("overridden"), BoolValue))
	{
		Settings.bHasOverridden = true;
		Settings.bOverridden = BoolValue;
	}
	else if (TryReadInt(TrimmedLine, TEXT("maxTextureSize"), IntValue))
	{
		Settings.bHasMaxTextureSize = true;
		Settings.MaxTextureSize = IntValue;
	}
}

void OverlayPlatformSettings(FPlatformSettings& Base, const FPlatformSettings& Overlay)
{
	Base.bPresent = Base.bPresent || Overlay.bPresent;
	if (!Overlay.BuildTarget.IsEmpty())
	{
		Base.BuildTarget = Overlay.BuildTarget;
	}
	if (Overlay.bHasOverridden)
	{
		Base.bHasOverridden = true;
		Base.bOverridden = Overlay.bOverridden;
	}
	if (Overlay.bHasTextureFormat)
	{
		Base.bHasTextureFormat = true;
		Base.TextureFormat = Overlay.TextureFormat;
	}
	if (Overlay.bHasTextureCompression)
	{
		Base.bHasTextureCompression = true;
		Base.TextureCompression = Overlay.TextureCompression;
	}
	if (Overlay.bHasCompressionQuality)
	{
		Base.bHasCompressionQuality = true;
		Base.CompressionQuality = Overlay.CompressionQuality;
	}
	if (Overlay.bHasCrunchedCompression)
	{
		Base.bHasCrunchedCompression = true;
		Base.bCrunchedCompression = Overlay.bCrunchedCompression;
	}
	if (Overlay.bHasMaxTextureSize)
	{
		Base.bHasMaxTextureSize = true;
		Base.MaxTextureSize = Overlay.MaxTextureSize;
	}
}

/** A field outside the platform lists. Section is the importer child mapping it sits in ("" at the top). */
void ParseImporterField(FImporterSettings& Result, const FString& Section, const FString& Key, const FString& Value)
{
	if (Key == TEXT("serializedVersion"))
	{
		if (Section.IsEmpty())
		{
			Result.bHasImporterSerializedVersion = true;
			Result.ImporterSerializedVersion = ToInt(Value);
		}
		else if (Section == GTextureSettingsKey)
		{
			Result.bHasTextureSettingsVersion = true;
		}
		return;
	}

	// The pre-5.5 platform fields sit directly under the importer.
	if (Section.IsEmpty())
	{
		if (Key == TEXT("textureFormat"))
		{
			Result.bHasLegacyTextureFormat = true;
			Result.LegacyTextureFormat = ToInt(Value);
			return;
		}
		if (Key == TEXT("textureCompression"))
		{
			Result.bHasLegacyTextureCompression = true;
			Result.LegacyTextureCompression = ToInt(Value);
			return;
		}
		if (Key == TEXT("compressionQuality"))
		{
			Result.bHasLegacyCompressionQuality = true;
			Result.LegacyCompressionQuality = ToInt(Value);
			return;
		}
		if (Key == TEXT("maxTextureSize"))
		{
			Result.bHasLegacyMaxTextureSize = true;
			Result.LegacyMaxTextureSize = ToInt(Value);
			return;
		}
	}

	struct FIntField
	{
		const TCHAR* Key;
		bool FImporterSettings::* Has;
		int32 FImporterSettings::* Value;
	};
	struct FBoolField
	{
		const TCHAR* Key;
		bool FImporterSettings::* Has;
		bool FImporterSettings::* Value;
	};
	struct FFloatField
	{
		const TCHAR* Key;
		bool FImporterSettings::* Has;
		float FImporterSettings::* Value;
	};
	static const FIntField IntFields[] = {
		{ TEXT("textureType"), &FImporterSettings::bHasTextureType, &FImporterSettings::TextureType },
		{ TEXT("alphaUsage"), &FImporterSettings::bHasAlphaUsage, &FImporterSettings::AlphaUsage },
		{ TEXT("singleChannelComponent"), &FImporterSettings::bHasSingleChannelComponent, &FImporterSettings::SingleChannelComponent },
		{ TEXT("textureShape"), &FImporterSettings::bHasTextureShape, &FImporterSettings::TextureShape },
		{ TEXT("generateCubemap"), &FImporterSettings::bHasGenerateCubemap, &FImporterSettings::GenerateCubemap },
		{ TEXT("cubemapConvolution"), &FImporterSettings::bHasCubemapConvolution, &FImporterSettings::CubemapConvolution },
		{ TEXT("nPOTScale"), &FImporterSettings::bHasNPOTScale, &FImporterSettings::NPOTScale },
		{ TEXT("normalMapFilter"), &FImporterSettings::bHasNormalMapFilter, &FImporterSettings::NormalMapFilter },
		{ TEXT("mipMapMode"), &FImporterSettings::bHasMipMapMode, &FImporterSettings::MipMapMode },
		{ TEXT("filterMode"), &FImporterSettings::bHasFilterMode, &FImporterSettings::FilterMode },
		{ TEXT("wrapMode"), &FImporterSettings::bHasWrapMode, &FImporterSettings::WrapMode },
		{ TEXT("wrapU"), &FImporterSettings::bHasWrapU, &FImporterSettings::WrapU },
		{ TEXT("wrapV"), &FImporterSettings::bHasWrapV, &FImporterSettings::WrapV },
	};
	static const FBoolField BoolFields[] = {
		{ TEXT("sRGBTexture"), &FImporterSettings::bHasSRGBTexture, &FImporterSettings::bSRGBTexture },
		{ TEXT("linearTexture"), &FImporterSettings::bHasLinearTexture, &FImporterSettings::bLinearTexture },
		{ TEXT("grayScaleToAlpha"), &FImporterSettings::bHasGrayScaleToAlpha, &FImporterSettings::bGrayScaleToAlpha },
		{ TEXT("lightmap"), nullptr, &FImporterSettings::bLightmapFlag },
		{ TEXT("convertToNormalMap"), nullptr, &FImporterSettings::bConvertToNormalMap },
		{ TEXT("flipGreenChannel"), &FImporterSettings::bHasFlipGreenChannel, &FImporterSettings::bFlipGreenChannel },
		{ TEXT("enableMipMap"), &FImporterSettings::bHasEnableMipMap, &FImporterSettings::bEnableMipMap },
		{ TEXT("borderMipMap"), &FImporterSettings::bHasBorderMipMap, &FImporterSettings::bBorderMipMap },
		{ TEXT("mipMapsPreserveCoverage"), &FImporterSettings::bHasMipMapsPreserveCoverage, &FImporterSettings::bMipMapsPreserveCoverage },
		{ TEXT("fadeOut"), &FImporterSettings::bHasFadeOut, &FImporterSettings::bFadeOut },
	};
	static const FFloatField FloatFields[] = {
		{ TEXT("heightScale"), &FImporterSettings::bHasHeightScale, &FImporterSettings::HeightScale },
		{ TEXT("alphaTestReferenceValue"), &FImporterSettings::bHasAlphaTestReferenceValue, &FImporterSettings::AlphaTestReferenceValue },
		{ TEXT("mipBias"), &FImporterSettings::bHasMipBias, &FImporterSettings::MipBias },
	};

	if (Key == TEXT("externalNormalMap"))
	{
		// Marks the legacy Advanced "Normal Map" import type. Unity 2022.3 did not read a "normalMap"
		// key in any placement tried, so only this spelling is read.
		Result.bNormalMapFlag = Result.bNormalMapFlag || ToBool(Value);
		return;
	}
	if (Key == TEXT("swizzle"))
	{
		Result.bHasSwizzle = true;
		Result.Swizzle = static_cast<uint32>(ParseInt64Value(Value, UnityIdentitySwizzle));
		return;
	}
	for (const FIntField& Field : IntFields)
	{
		if (Key == Field.Key)
		{
			Result.*Field.Has = true;
			Result.*Field.Value = ToInt(Value);
			return;
		}
	}
	for (const FBoolField& Field : BoolFields)
	{
		if (Key == Field.Key)
		{
			if (Field.Has)
			{
				Result.*Field.Has = true;
			}
			Result.*Field.Value = ToBool(Value);
			return;
		}
	}
	for (const FFloatField& Field : FloatFields)
	{
		if (Key == Field.Key)
		{
			Result.*Field.Has = true;
			Result.*Field.Value = ParseFloatValue(Value, Result.*Field.Value);
			return;
		}
	}
}

const FFormatMapping* FindFormatMapping(int32 UnityFormat)
{
	for (const FFormatMapping& Mapping : GFormatMappings)
	{
		if (Mapping.UnityFormat == UnityFormat)
		{
			return &Mapping;
		}
	}
	return nullptr;
}

bool IsKnownUnsupportedHDRFormat(int32 UnityFormat)
{
	return UnityFormat >= 66 && UnityFormat <= 71;
}

bool IsKnownUnsupportedPlatformFormat(int32 UnityFormat)
{
	return (UnityFormat >= 30 && UnityFormat <= 61) || UnityFormat == 64 || UnityFormat == 65 ||
		IsKnownUnsupportedHDRFormat(UnityFormat);
}

void AddUnsupportedFormatDiagnostic(FBuildDecision& Decision, int32 UnityFormat, const FString& Name)
{
	Decision.Diagnostics.Add({
		TEXT("UnsupportedUnityTextureFormat"),
		FString::Printf(
			TEXT("Unity texture format %s (%d) has no exact Win64 Unreal texture-build equivalent; preserving decoded pixels with an uncompressed fallback."),
			*Name,
			UnityFormat)
	});
}

void ApplyPolicy(
	FBuildDecision& Decision,
	EFormatPolicy Policy,
	bool bNormalMapSemantic,
	bool bHasAlpha)
{
	Decision.bCompressionNoAlpha = false;
	Decision.bCompressionForceAlpha = false;
	Decision.bCompressionNone = false;
	Decision.bNormalizeNormals = false;
	Decision.bForceLinear = false;
	Decision.bUsesEightBitChannels = true;

	switch (Policy)
	{
	case EFormatPolicy::DXT1:
		Decision.CompressionSettings = TC_Default;
		Decision.bCompressionNoAlpha = true;
		Decision.bNormalizeNormals = bNormalMapSemantic;
		Decision.bForceLinear = bNormalMapSemantic;
		break;
	case EFormatPolicy::DXT5:
		Decision.CompressionSettings = TC_Default;
		Decision.bCompressionForceAlpha = true;
		Decision.bNormalizeNormals = bNormalMapSemantic;
		Decision.bForceLinear = bNormalMapSemantic;
		break;
	case EFormatPolicy::RGB565:
		Decision.CompressionSettings = TC_LQ;
		Decision.bCompressionNoAlpha = true;
		break;
	case EFormatPolicy::Alpha8:
		Decision.CompressionSettings = TC_Displacementmap;
		Decision.bCompressionNone = true;
		Decision.bForceLinear = true;
		break;
	case EFormatPolicy::R8:
		Decision.CompressionSettings = TC_Grayscale;
		Decision.bCompressionNone = true;
		Decision.bForceLinear = true;
		break;
	case EFormatPolicy::R16:
		Decision.CompressionSettings = TC_Grayscale;
		Decision.bCompressionNone = true;
		Decision.bForceLinear = true;
		Decision.bUsesEightBitChannels = false;
		break;
	case EFormatPolicy::Uncompressed8:
	case EFormatPolicy::Unsupported8:
		Decision.CompressionSettings = TC_VectorDisplacementmap;
		Decision.bCompressionNone = true;
		Decision.bCompressionNoAlpha = !bHasAlpha;
		break;
	case EFormatPolicy::RHalf:
		Decision.CompressionSettings = TC_HalfFloat;
		Decision.bCompressionNone = true;
		Decision.bForceLinear = true;
		Decision.bUsesEightBitChannels = false;
		break;
	case EFormatPolicy::RGBAHalf:
	case EFormatPolicy::UnsupportedHDR:
		Decision.CompressionSettings = TC_HDR;
		Decision.bCompressionNone = true;
		Decision.bForceLinear = true;
		Decision.bUsesEightBitChannels = false;
		break;
	case EFormatPolicy::RFloat:
		Decision.CompressionSettings = TC_SingleFloat;
		Decision.bCompressionNone = true;
		Decision.bForceLinear = true;
		Decision.bUsesEightBitChannels = false;
		break;
	case EFormatPolicy::RGBAFloat:
		Decision.CompressionSettings = TC_HDR_F32;
		Decision.bCompressionNone = true;
		Decision.bForceLinear = true;
		Decision.bUsesEightBitChannels = false;
		break;
	case EFormatPolicy::BC4:
		Decision.CompressionSettings = TC_Alpha;
		Decision.bCompressionNoAlpha = true;
		Decision.bForceLinear = true;
		break;
	case EFormatPolicy::BC5:
		Decision.CompressionSettings = TC_Normalmap;
		Decision.bCompressionNoAlpha = true;
		Decision.bNormalizeNormals = bNormalMapSemantic;
		Decision.bForceLinear = true;
		break;
	case EFormatPolicy::BC6H:
		Decision.CompressionSettings = TC_HDR_Compressed;
		Decision.bCompressionNoAlpha = true;
		Decision.bForceLinear = true;
		Decision.bUsesEightBitChannels = false;
		break;
	case EFormatPolicy::BC7:
		Decision.CompressionSettings = TC_BC7;
		break;
	}
}

/**
 * The Standalone format Unity 2022.3 picks for an automatic platform format. Measured with the public
 * TextureImporter API (GetAutomaticFormat and the imported texture's format):
 * normal maps take an LDR format even from an HDR source; a Single
 * Channel texture's format follows its component.
 */
int32 ResolveAutomaticUnityFormat(
	int32 SerializedAutomaticFormat,
	int32 TextureCompression,
	bool bCrunchedCompression,
	int32 TextureType,
	int32 SingleChannelComponent,
	const FSourceCharacteristics& Source)
{
	// The obsolete automatic formats of a pre-5.5 .meta act as a compression setting.
	if (SerializedAutomaticFormat == -2 || SerializedAutomaticFormat == -7)
	{
		TextureCompression = static_cast<int32>(EUnityTextureImporterCompression::Compressed);
	}
	else if (SerializedAutomaticFormat == -3 || SerializedAutomaticFormat == -6)
	{
		TextureCompression = static_cast<int32>(EUnityTextureImporterCompression::Uncompressed);
	}
	else if (SerializedAutomaticFormat == -5)
	{
		TextureCompression = static_cast<int32>(EUnityTextureImporterCompression::Compressed);
		bCrunchedCompression = true;
	}
	const bool bUncompressed = TextureCompression == static_cast<int32>(EUnityTextureImporterCompression::Uncompressed);
	const bool bHighQuality = TextureCompression == static_cast<int32>(EUnityTextureImporterCompression::CompressedHQ);

	if (TextureType == static_cast<int32>(EUnityTextureImporterType::NormalMap))
	{
		if (bUncompressed)
		{
			return 4;
		}
		if (bHighQuality)
		{
			return 25;
		}
		return bCrunchedCompression ? 29 : 12;
	}

	if (Source.bHDR)
	{
		return bUncompressed ? 17 : 24;
	}

	if (TextureType == static_cast<int32>(EUnityTextureImporterType::SingleChannel))
	{
		// Alpha component: Alpha8. Red component: R8, or BC4 at any compression quality.
		if (SingleChannelComponent == 1)
		{
			return bUncompressed ? 63 : 26;
		}
		return 1;
	}

	if (bUncompressed)
	{
		return Source.bHasAlpha ? 4 : 3;
	}
	if (bHighQuality)
	{
		return 25;
	}
	return Source.bHasAlpha ? (bCrunchedCompression ? 29 : 12) : (bCrunchedCompression ? 28 : 10);
}

float ReadSwizzledChannel(const FLinearColor& Color, uint32 Source)
{
	switch (Source)
	{
	case 0: return Color.R;
	case 1: return Color.G;
	case 2: return Color.B;
	case 3: return Color.A;
	case 4: return 1.0f - Color.R;
	case 5: return 1.0f - Color.G;
	case 6: return 1.0f - Color.B;
	case 7: return 1.0f - Color.A;
	case 8: return 0.0f;
	case 9:
	default: return 1.0f;
	}
}

bool IsValidSwizzle(uint32 Swizzle)
{
	for (int32 Shift = 0; Shift < 32; Shift += 8)
	{
		if (((Swizzle >> Shift) & 0xFFu) > 9u)
		{
			return false;
		}
	}
	return true;
}

int32 AddressPixel(int32 Index, int32 Size, TextureAddress Address)
{
	if (Address == TA_Wrap)
	{
		return ((Index % Size) + Size) % Size;
	}
	// A one-pixel mirror at the edge reads the edge pixel, as clamp does.
	return FMath::Clamp(Index, 0, Size - 1);
}

const TCHAR* GetTextureTypeName(int32 Type)
{
	switch (Type)
	{
	case -1: return TEXT("Advanced (-1)");
	case 0: return TEXT("Default");
	case 1: return TEXT("Normal map");
	case 2: return TEXT("Editor GUI and Legacy GUI");
	case 3: return TEXT("Cubemap (obsolete)");
	case 4: return TEXT("Cookie");
	case 5: return TEXT("Advanced (obsolete)");
	case 6: return TEXT("Lightmap");
	case 7: return TEXT("Cursor");
	case 8: return TEXT("Sprite");
	case 9: return TEXT("HDRI (obsolete)");
	case 10: return TEXT("Single Channel");
	case 11: return TEXT("Shadowmask");
	case 12: return TEXT("Directional Lightmap");
	default: return TEXT("unknown");
	}
}

TextureAddress ConvertWrapMode(int32 WrapMode, const TCHAR* Axis, FTextureRules& Rules)
{
	switch (WrapMode)
	{
	case -1:
		// -1 is Unity's "not set": the texture keeps Texture's default, Repeat.
	case 0:
		return TA_Wrap;
	case 1:
		return TA_Clamp;
	case 2:
		return TA_Mirror;
	case 3:
		Rules.Diagnostics.Add({
			TEXT("UnityTextureMirrorOnceApproximated"),
			FString::Printf(TEXT("Unity wrap mode Mirror Once (%s) has no Unreal address mode; using Mirror, as Unity does where Mirror Once is unsupported."), Axis),
			EDecisionSeverity::Info
		});
		return TA_Mirror;
	default:
		Rules.Diagnostics.Add({
			TEXT("UnknownUnityTextureWrapMode"),
			FString::Printf(TEXT("Unknown Unity wrap mode %d (%s); using Unity's default Repeat."), WrapMode, Axis)
		});
		return TA_Wrap;
	}
}
}

bool FImporterSettings::IsLegacySchema() const
{
	if (bHasPlatformSettings)
	{
		return false;
	}
	// Unity 2022.3 reads the top-level platform fields only below TextureImporter serializedVersion 4
	// (measured); from 4 on, platform data is in platformSettings.
	return !bHasImporterSerializedVersion || ImporterSerializedVersion < 4;
}

bool FImporterSettings::GetEffectivePlatformSettings(
	FPlatformSettings& OutSettings,
	FString& OutSource) const
{
	// Unity's defaults: Automatic, Compressed, quality 50, no crunch, 2048. Unity uses an overridden
	// Standalone entry as a whole (a field it lacks takes the default, not DefaultTexturePlatform's
	// value); fields are overlaid here, which differs only for an entry missing fields, which Unity 2022.3
	// does not write.
	OutSettings = FPlatformSettings();
	OutSettings.bPresent = true;
	OutSource = TEXT("Unity default platform settings");
	bool bFromMeta = false;

	if (IsLegacySchema())
	{
		if (bHasLegacyTextureFormat || bHasLegacyTextureCompression ||
			bHasLegacyCompressionQuality || bHasLegacyMaxTextureSize)
		{
			FPlatformSettings Legacy;
			Legacy.bPresent = true;
			Legacy.BuildTarget = TEXT("Legacy");
			Legacy.bHasTextureFormat = bHasLegacyTextureFormat;
			Legacy.TextureFormat = LegacyTextureFormat;
			Legacy.bHasTextureCompression = bHasLegacyTextureCompression;
			Legacy.TextureCompression = LegacyTextureCompression;
			Legacy.bHasCompressionQuality = bHasLegacyCompressionQuality;
			Legacy.CompressionQuality = LegacyCompressionQuality;
			Legacy.bHasMaxTextureSize = bHasLegacyMaxTextureSize;
			Legacy.MaxTextureSize = LegacyMaxTextureSize;
			OverlayPlatformSettings(OutSettings, Legacy);
			OutSource = TEXT("legacy TextureImporter fields");
			bFromMeta = true;
		}
	}
	else if (DefaultPlatform.bPresent)
	{
		OverlayPlatformSettings(OutSettings, DefaultPlatform);
		OutSource = TEXT("DefaultTexturePlatform");
		bFromMeta = true;
	}

	if (StandalonePlatform.bPresent && StandalonePlatform.bHasOverridden && StandalonePlatform.bOverridden)
	{
		OverlayPlatformSettings(OutSettings, StandalonePlatform);
		OutSource = TEXT("Standalone override");
		bFromMeta = true;
	}
	return bFromMeta;
}

int32 GetEffectiveTextureShape(const FImporterSettings& Settings)
{
	if (Settings.bHasTextureShape)
	{
		return Settings.TextureShape;
	}
	if (Settings.bHasTextureType &&
		(Settings.TextureType == static_cast<int32>(EUnityTextureImporterType::LegacyCubemap) ||
			Settings.TextureType == static_cast<int32>(EUnityTextureImporterType::LegacyHDRI)))
	{
		return static_cast<int32>(EUnityTextureImporterShape::TextureCube);
	}
	return static_cast<int32>(EUnityTextureImporterShape::Texture2D);
}

FImporterSettings ParseImporterSettings(const FString& MetaText)
{
	FImporterSettings Result;
	TArray<FString> Lines;
	MetaText.ParseIntoArrayLines(Lines, false);

	bool bInImporter = false;
	int32 ChildIndent = INDEX_NONE;
	FString Section;
	FPlatformSettings CurrentPlatform;
	bool bHasCurrentPlatform = false;

	auto CommitCurrentPlatform = [&]()
	{
		if (!bHasCurrentPlatform)
		{
			return;
		}
		CurrentPlatform.bPresent = true;
		if (Section == GBuildTargetSettingsKey && !CurrentPlatform.bHasOverridden)
		{
			// A buildTargetSettings entry overrides the defaults without an "overridden" field
			// (measured in Unity 2022.3).
			CurrentPlatform.bHasOverridden = true;
			CurrentPlatform.bOverridden = true;
		}
		if (CurrentPlatform.BuildTarget.Equals(TEXT("DefaultTexturePlatform"), ESearchCase::IgnoreCase))
		{
			Result.DefaultPlatform = CurrentPlatform;
		}
		else if (CurrentPlatform.BuildTarget.Equals(TEXT("Standalone"), ESearchCase::IgnoreCase))
		{
			Result.StandalonePlatform = CurrentPlatform;
		}
		CurrentPlatform = FPlatformSettings();
		bHasCurrentPlatform = false;
	};

	for (const FString& Line : Lines)
	{
		const FString Trimmed = Line.TrimStartAndEnd();
		if (Trimmed.IsEmpty() || Trimmed.StartsWith(TEXT("#")))
		{
			continue;
		}
		const int32 Indent = CountLeadingWhitespace(Line);
		if (Indent == 0)
		{
			CommitCurrentPlatform();
			Section.Reset();
			bInImporter = false;
			if (Trimmed == TEXT("TextureImporter:"))
			{
				Result.Kind = EUnityTextureImporterKind::TextureImporter;
				bInImporter = true;
			}
			else if (Trimmed == TEXT("IHVImageFormatImporter:"))
			{
				Result.Kind = EUnityTextureImporterKind::IHVImageFormatImporter;
				bInImporter = true;
			}
			continue;
		}
		if (!bInImporter)
		{
			continue;
		}
		if (ChildIndent == INDEX_NONE)
		{
			ChildIndent = Indent;
		}

		const bool bListItem = Trimmed == TEXT("-") || Trimmed.StartsWith(TEXT("- "));
		if (Indent <= ChildIndent && !bListItem)
		{
			// A new child of the importer: a field, or a mapping/list that the next lines fill.
			CommitCurrentPlatform();
			Section.Reset();
			FString Key;
			FString Value;
			if (!SplitKeyValue(Trimmed, Key, Value))
			{
				continue;
			}
			if (Key == GPlatformSettingsKey)
			{
				Result.bHasPlatformSettings = true;
			}
			if (Value.IsEmpty())
			{
				Section = Key;
			}
			else if (Value != TEXT("[]") && Value != TEXT("{}"))
			{
				ParseImporterField(Result, FString(), Key, Value);
			}
			continue;
		}

		if (Section == GPlatformSettingsKey || Section == GBuildTargetSettingsKey)
		{
			if (bListItem)
			{
				CommitCurrentPlatform();
				bHasCurrentPlatform = true;
				ParsePlatformSettingLine(Trimmed.Mid(1).TrimStartAndEnd(), CurrentPlatform);
			}
			else if (bHasCurrentPlatform)
			{
				ParsePlatformSettingLine(Trimmed, CurrentPlatform);
			}
			continue;
		}
		// Only the mappings that hold importer settings; sprite sheets and name tables reuse keys.
		if (bListItem ||
			(Section != GMipmapsKey && Section != GBumpmapKey && Section != GTextureSettingsKey))
		{
			continue;
		}

		FString Key;
		FString Value;
		if (SplitKeyValue(Trimmed, Key, Value) && !Value.IsEmpty())
		{
			ParseImporterField(Result, Section, Key, Value);
		}
	}

	CommitCurrentPlatform();
	return Result;
}

FTextureRules ResolveTextureRules(const FImporterSettings& Settings)
{
	FTextureRules Rules;
	Rules.Kind = Settings.Kind;
	const bool bIHV = Settings.Kind == EUnityTextureImporterKind::IHVImageFormatImporter;
	const bool bMissing = Settings.Kind == EUnityTextureImporterKind::Missing;
	auto Defaulted = [&Rules, bMissing](const TCHAR* Field)
	{
		if (!bMissing)
		{
			Rules.DefaultedFields.Add(Field);
		}
	};
	if (bMissing)
	{
		Rules.Diagnostics.Add({
			TEXT("UnityTextureImporterMissing"),
			TEXT("The .meta has no TextureImporter settings; using Unity's TextureImporter defaults (Default type, sRGB, alpha from input, mipmaps, Bilinear, Repeat, Automatic Compressed, max size 2048).")
		});
	}

	// Texture type, with Unity's upgrades of the obsolete types. Unity 2022.3 applies these upgrades,
	// and the linearTexture / grayScaleToAlpha fallbacks below, only below TextureImporter
	// serializedVersion 4; this code applies them whenever the value or field appears. The two differ
	// only for files that Unity 2022.3 does not write and no scanned package contains.
	int32 Type = static_cast<int32>(EUnityTextureImporterType::Default);
	if (!bIHV)
	{
		if (Settings.bHasTextureType)
		{
			Type = Settings.TextureType;
		}
		else
		{
			Defaulted(TEXT("textureType"));
		}
	}
	const int32 SerializedType = Type;
	switch (static_cast<EUnityTextureImporterType>(Type))
	{
	case EUnityTextureImporterType::SerializedAdvanced:
	case EUnityTextureImporterType::LegacyAdvanced:
		// Advanced reads its own import type: Normal Map, Lightmap, or a plain texture.
		Type = Settings.bNormalMapFlag || Settings.bConvertToNormalMap
			? static_cast<int32>(EUnityTextureImporterType::NormalMap)
			: Settings.bLightmapFlag
				? static_cast<int32>(EUnityTextureImporterType::Lightmap)
				: static_cast<int32>(EUnityTextureImporterType::Default);
		break;
	case EUnityTextureImporterType::LegacyCubemap:
	case EUnityTextureImporterType::LegacyHDRI:
		// Both are upgraded to Default with a Cube shape (GetEffectiveTextureShape), as Unity 2022.3
		// does.
		Type = static_cast<int32>(EUnityTextureImporterType::Default);
		break;
	case EUnityTextureImporterType::Default:
	case EUnityTextureImporterType::NormalMap:
	case EUnityTextureImporterType::GUI:
	case EUnityTextureImporterType::Cookie:
	case EUnityTextureImporterType::Cursor:
	case EUnityTextureImporterType::Sprite:
	case EUnityTextureImporterType::SingleChannel:
	case EUnityTextureImporterType::Lightmap:
	case EUnityTextureImporterType::Shadowmask:
	case EUnityTextureImporterType::DirectionalLightmap:
		break;
	default:
		Rules.Diagnostics.Add({
			TEXT("UnknownUnityTextureType"),
			FString::Printf(TEXT("Unknown Unity textureType %d; using Unity's default type Default."), Type)
		});
		Type = static_cast<int32>(EUnityTextureImporterType::Default);
		break;
	}
	if (Type == static_cast<int32>(EUnityTextureImporterType::Lightmap) ||
		Type == static_cast<int32>(EUnityTextureImporterType::Shadowmask) ||
		Type == static_cast<int32>(EUnityTextureImporterType::DirectionalLightmap))
	{
		Rules.Diagnostics.Add({
			TEXT("UnityTextureTypeApproximated"),
			FString::Printf(TEXT("Unity texture type %s encodes its pixels for Unity's lightmap decoding; it is imported as a Default texture."), GetTextureTypeName(Type))
		});
	}
	if (!bIHV && !bMissing && Settings.IsLegacySchema() && Settings.bHasTextureType &&
		(SerializedType == static_cast<int32>(EUnityTextureImporterType::GUI) ||
			SerializedType == static_cast<int32>(EUnityTextureImporterType::Cookie) ||
			SerializedType == static_cast<int32>(EUnityTextureImporterType::Cursor) ||
			SerializedType == static_cast<int32>(EUnityTextureImporterType::Sprite)))
	{
		Rules.Diagnostics.Add({
			TEXT("UnityLegacyTextureTypePresetApproximated"),
			FString::Printf(TEXT("Unity 5.4 and earlier applied a preset for texture type %s at import time; the serialized fields are used instead."), GetTextureTypeName(SerializedType))
		});
	}
	Rules.TextureType = Type;
	Rules.bNormalMap = Type == static_cast<int32>(EUnityTextureImporterType::NormalMap);
	Rules.TextureShape = bIHV ? static_cast<int32>(EUnityTextureImporterShape::Texture2D) : GetEffectiveTextureShape(Settings);

	// Color space: sRGBTexture, or the legacy linearTexture ("Bypass sRGB Sampling").
	if (Settings.bHasSRGBTexture)
	{
		Rules.bSRGB = Settings.bSRGBTexture;
	}
	else if (Settings.bHasLinearTexture)
	{
		Rules.bSRGB = !Settings.bLinearTexture;
	}
	else
	{
		Rules.bSRGB = true;
		Defaulted(TEXT("sRGBTexture"));
	}
	if (Rules.bNormalMap)
	{
		Rules.bSRGB = false;
	}

	// Alpha Source: alphaUsage, or the legacy grayScaleToAlpha ("Alpha from Grayscale").
	if (!bIHV)
	{
		if (Settings.bHasAlphaUsage)
		{
			if (Settings.AlphaUsage >= static_cast<int32>(EUnityTextureAlphaUsage::None) &&
				Settings.AlphaUsage <= static_cast<int32>(EUnityTextureAlphaUsage::FromGrayScale))
			{
				Rules.AlphaUsage = static_cast<EUnityTextureAlphaUsage>(Settings.AlphaUsage);
			}
			else
			{
				Rules.Diagnostics.Add({
					TEXT("UnknownUnityTextureAlphaUsage"),
					FString::Printf(TEXT("Unknown Unity alphaUsage %d; using Unity's default Input Texture Alpha."), Settings.AlphaUsage)
				});
			}
		}
		else if (Settings.bHasGrayScaleToAlpha)
		{
			Rules.AlphaUsage = Settings.bGrayScaleToAlpha
				? EUnityTextureAlphaUsage::FromGrayScale
				: EUnityTextureAlphaUsage::FromInput;
		}
		else
		{
			Defaulted(TEXT("alphaUsage"));
		}
		if (Rules.bNormalMap)
		{
			// The Normal map type has no Alpha Source.
			Rules.AlphaUsage = EUnityTextureAlphaUsage::FromInput;
		}

		if (Settings.bHasSwizzle)
		{
			if (IsValidSwizzle(Settings.Swizzle))
			{
				Rules.Swizzle = Settings.Swizzle;
			}
			else
			{
				Rules.Diagnostics.Add({
					TEXT("UnknownUnityTextureSwizzle"),
					FString::Printf(TEXT("Unknown Unity swizzle 0x%08X; using the identity RGBA swizzle."), Settings.Swizzle)
				});
			}
		}
	}

	// Normal maps: Create from Grayscale, Bumpiness, Filtering, Flip Green Channel.
	Rules.bNormalFromGrayscale = Rules.bNormalMap && Settings.bConvertToNormalMap;
	Rules.Bumpiness = Settings.bHasHeightScale ? Settings.HeightScale : 0.25f;
	if (Settings.bHasNormalMapFilter)
	{
		if (Settings.NormalMapFilter == 0 || Settings.NormalMapFilter == 1)
		{
			Rules.NormalMapFilter = Settings.NormalMapFilter;
		}
		else if (Rules.bNormalFromGrayscale)
		{
			Rules.Diagnostics.Add({
				TEXT("UnknownUnityNormalMapFilter"),
				FString::Printf(TEXT("Unknown Unity normalMapFilter %d; using Smooth."), Settings.NormalMapFilter)
			});
		}
	}
	if (Rules.bNormalFromGrayscale)
	{
		Rules.Diagnostics.Add({
			TEXT("UnityNormalMapFromGrayscaleApproximated"),
			FString::Printf(
				TEXT("Unity creates this normal map from the grayscale (mean of RGB) heightmap with the %s filter and Bumpiness %g. Unity does not document the Bumpiness scale, so the slope per pixel is multiplied by %g x Bumpiness; bump strength can differ from Unity."),
				Rules.NormalMapFilter == 1 ? TEXT("Sharp (Sobel)") : TEXT("Smooth (forward differences)"),
				Rules.Bumpiness,
				UnityBumpinessToSlopeScale)
		});
	}
	Rules.bUnityFlipGreenChannel = Settings.bHasFlipGreenChannel && Settings.bFlipGreenChannel;

	// Sampling: -1 is Unity's "not set" (the Texture defaults Bilinear and Repeat).
	if (!Settings.bHasFilterMode)
	{
		Defaulted(TEXT("filterMode"));
	}
	switch (Settings.bHasFilterMode ? Settings.FilterMode : -1)
	{
	case -1:
	case 1:
		Rules.Filter = TF_Bilinear;
		break;
	case 0:
		Rules.Filter = TF_Nearest;
		break;
	case 2:
		Rules.Filter = TF_Trilinear;
		break;
	default:
		Rules.Diagnostics.Add({
			TEXT("UnknownUnityTextureFilterMode"),
			FString::Printf(TEXT("Unknown Unity filterMode %d; using Unity's default Bilinear."), Settings.FilterMode)
		});
		Rules.Filter = TF_Bilinear;
		break;
	}
	int32 WrapU = -1;
	int32 WrapV = -1;
	if (Settings.bHasWrapU || Settings.bHasWrapV)
	{
		WrapU = Settings.bHasWrapU ? Settings.WrapU : -1;
		WrapV = Settings.bHasWrapV ? Settings.WrapV : -1;
	}
	else if (Settings.bHasWrapMode)
	{
		WrapU = Settings.WrapMode;
		WrapV = Settings.WrapMode;
	}
	else
	{
		Defaulted(TEXT("wrapU/wrapV"));
	}
	Rules.AddressX = ConvertWrapMode(WrapU, TEXT("U"), Rules);
	Rules.AddressY = ConvertWrapMode(WrapV, TEXT("V"), Rules);

	// Mipmaps. The IHV importer keeps the file's own mips.
	Rules.bControlsMipmaps = !bIHV;
	if (!bIHV)
	{
		if (Settings.bHasEnableMipMap)
		{
			Rules.bMipmaps = Settings.bEnableMipMap;
		}
		else
		{
			Defaulted(TEXT("enableMipMap"));
		}
		Rules.bPreserveBorder = Settings.bHasBorderMipMap && Settings.bBorderMipMap;
		Rules.bPreserveCoverage = Settings.bHasMipMapsPreserveCoverage && Settings.bMipMapsPreserveCoverage;
		Rules.AlphaTestReferenceValue = Settings.bHasAlphaTestReferenceValue
			? FMath::Clamp(Settings.AlphaTestReferenceValue, 0.0f, 1.0f)
			: 0.5f;
		if (Rules.bMipmaps && Settings.bHasMipMapMode && Settings.MipMapMode == 1)
		{
			Rules.Diagnostics.Add({
				TEXT("UnityTextureMipFilterApproximated"),
				TEXT("Unity filters the mipmaps with the Kaiser filter; Unreal builds them with its texture group's filter."),
				EDecisionSeverity::Info
			});
		}
		if (Rules.bMipmaps && Settings.bHasFadeOut && Settings.bFadeOut)
		{
			Rules.Diagnostics.Add({
				TEXT("UnityTextureMipFadeoutNotApplied"),
				TEXT("Unity fades the mipmaps of this texture to gray (Fadeout Mip Maps); Unreal keeps plain mipmaps."),
				EDecisionSeverity::Info
			});
		}
	}

	// Mip bias: -100 (and -1 in the Unity 5.4 schema) is "not set". Unity 2022.3 reads -1 as "not set"
	// up to TextureImporter serializedVersion 5 (measured); the bias only
	// feeds a diagnostic here.
	if (Settings.bHasMipBias)
	{
		const bool bUnset = Settings.MipBias <= -100.0f ||
			(!Settings.bHasTextureSettingsVersion && Settings.MipBias == -1.0f);
		Rules.MipBias = bUnset ? 0.0f : Settings.MipBias;
	}
	if (Rules.MipBias != 0.0f)
	{
		Rules.Diagnostics.Add({
			TEXT("UnityTextureMipBiasNotApplied"),
			FString::Printf(
				TEXT("Unity samples this texture with a mip bias of %g. Unreal has no per-texture sampler bias (UTexture::LODBias drops mip levels instead), so the bias is not applied."),
				Rules.MipBias),
			EDecisionSeverity::Info
		});
	}

	// Non-Power of 2 and the platform's maximum size and compression quality.
	if (bIHV)
	{
		Rules.NPOTScale = EUnityTextureNPOTScale::None;
		Rules.MaxTextureSize = 0;
	}
	else
	{
		if (Settings.bHasNPOTScale)
		{
			if (Settings.NPOTScale >= static_cast<int32>(EUnityTextureNPOTScale::None) &&
				Settings.NPOTScale <= static_cast<int32>(EUnityTextureNPOTScale::ToSmaller))
			{
				Rules.NPOTScale = static_cast<EUnityTextureNPOTScale>(Settings.NPOTScale);
			}
			else
			{
				Rules.Diagnostics.Add({
					TEXT("UnknownUnityTextureNPOTScale"),
					FString::Printf(TEXT("Unknown Unity nPOTScale %d; using Unity's default To Nearest."), Settings.NPOTScale)
				});
			}
		}
		else
		{
			Defaulted(TEXT("nPOTScale"));
		}

		FPlatformSettings Platform;
		FString PlatformSource;
		if (!Settings.GetEffectivePlatformSettings(Platform, PlatformSource))
		{
			Defaulted(TEXT("platformSettings"));
		}
		Rules.MaxTextureSize = Platform.MaxTextureSize > 0 ? Platform.MaxTextureSize : 0;
		Rules.CompressionQuality = Platform.CompressionQuality;
	}

	if (!Rules.DefaultedFields.IsEmpty())
	{
		Rules.Diagnostics.Add({
			TEXT("UnityTextureImporterDefaultsUsed"),
			FString::Printf(
				TEXT("Fields absent from the .meta took Unity's TextureImporter defaults: %s."),
				*FString::Join(Rules.DefaultedFields, TEXT(", "))),
			EDecisionSeverity::Info
		});
	}
	return Rules;
}

FBuildDecision ResolveBuildDecision(
	const FImporterSettings& ImporterSettings,
	const FTextureRules& Rules,
	const FSourceCharacteristics& Source)
{
	FBuildDecision Decision;
	if (Rules.Kind == EUnityTextureImporterKind::IHVImageFormatImporter)
	{
		Decision.bKeepFactoryCompression = true;
		Decision.bAutomatic = false;
		Decision.Description = TEXT("IHVImageFormatImporter: the file's own pixel format");
		Decision.Diagnostics.Add({
			TEXT("UnityIHVTextureRecompressed"),
			TEXT("Unity samples this file's own pixel format and mips without recompressing; Unreal decodes the file and builds its own format for it."),
			EDecisionSeverity::Info
		});
		return Decision;
	}

	FPlatformSettings PlatformSettings;
	FString PlatformSource;
	ImporterSettings.GetEffectivePlatformSettings(PlatformSettings, PlatformSource);

	const int32 SerializedFormat = PlatformSettings.bHasTextureFormat
		? PlatformSettings.TextureFormat
		: -1;
	const bool bAutomatic = SerializedFormat < 0;
	Decision.bAutomatic = bAutomatic;
	int32 TextureCompression = PlatformSettings.TextureCompression;
	if (TextureCompression < static_cast<int32>(EUnityTextureImporterCompression::Uncompressed) ||
		TextureCompression > static_cast<int32>(EUnityTextureImporterCompression::CompressedLQ))
	{
		Decision.Diagnostics.Add({
			TEXT("UnknownUnityTextureCompression"),
			FString::Printf(
				TEXT("Unknown Unity textureCompression value %d; using Compressed for Win64 automatic-format resolution."),
				TextureCompression)
		});
		TextureCompression = static_cast<int32>(EUnityTextureImporterCompression::Compressed);
	}

	const int32 TextureType = Rules.TextureType;
	const bool bNormalMapSemantic = Rules.bNormalMap;
	const bool bSingleChannelSemantic = TextureType == static_cast<int32>(EUnityTextureImporterType::SingleChannel);
	int32 SingleChannelComponent = ImporterSettings.bHasSingleChannelComponent
		? ImporterSettings.SingleChannelComponent
		: 0;
	if (bSingleChannelSemantic && SingleChannelComponent != 0 && SingleChannelComponent != 1)
	{
		Decision.Diagnostics.Add({
			TEXT("UnknownUnitySingleChannelComponent"),
			FString::Printf(
				TEXT("Unknown Unity singleChannelComponent value %d; using the Unity default Alpha component."),
				SingleChannelComponent)
		});
		SingleChannelComponent = 0;
	}
	const bool bCrunched = PlatformSettings.bHasCrunchedCompression && PlatformSettings.bCrunchedCompression;
	const int32 ResolvedFormat = bAutomatic
		? ResolveAutomaticUnityFormat(
			SerializedFormat,
			TextureCompression,
			bCrunched,
			TextureType,
			SingleChannelComponent,
			Source)
		: SerializedFormat;

	const FFormatMapping* Mapping = FindFormatMapping(ResolvedFormat);
	if (Mapping)
	{
		ApplyPolicy(Decision, Mapping->Policy, bNormalMapSemantic, Source.bHasAlpha);
		if (bNormalMapSemantic)
		{
			Decision.bNormalizeNormals = true;
			Decision.bForceLinear = true;
		}
		// Unity fills Alpha8 from the source alpha and R8/R16/BC4 from the source red, whatever the
		// Single Channel component (measured). The matching UE
		// builds read the same channel (TC_Displacementmap replicates alpha; TC_Grayscale and
		// TC_Alpha replicate red), so no source channel is moved.

		const FString AutomaticDetails = bAutomatic
			? FString::Printf(TEXT(" (compression=%d)"), TextureCompression)
			: FString();
		Decision.Description = FString::Printf(
			TEXT("%s: %s%s -> %s"),
			*PlatformSource,
			bAutomatic ? TEXT("Automatic") : TEXT("Explicit"),
			*AutomaticDetails,
			Mapping->Name);
		if (!Mapping->bExact)
		{
			AddUnsupportedFormatDiagnostic(Decision, ResolvedFormat, Mapping->Name);
		}
		return Decision;
	}

	const bool bUnsupportedHDR = IsKnownUnsupportedHDRFormat(ResolvedFormat) || Source.bHDR;
	ApplyPolicy(
		Decision,
		bUnsupportedHDR ? EFormatPolicy::UnsupportedHDR : EFormatPolicy::Unsupported8,
		bNormalMapSemantic,
		Source.bHasAlpha);
	if (bNormalMapSemantic)
	{
		Decision.bNormalizeNormals = true;
		Decision.bForceLinear = true;
	}
	const FString FormatName = GetUnityTextureFormatName(ResolvedFormat);
	Decision.Description = FString::Printf(
		TEXT("%s: %s -> uncompressed fallback"),
		*PlatformSource,
		*FormatName);
	AddUnsupportedFormatDiagnostic(Decision, ResolvedFormat, FormatName);
	if (!IsKnownUnsupportedPlatformFormat(ResolvedFormat))
	{
		Decision.Diagnostics.Last().Code = TEXT("UnknownUnityTextureFormat");
	}
	return Decision;
}

bool RequiresSourcePixelRules(const FTextureRules& Rules)
{
	return Rules.Swizzle != UnityIdentitySwizzle ||
		Rules.bNormalFromGrayscale ||
		(!Rules.bNormalMap && Rules.AlphaUsage != EUnityTextureAlphaUsage::FromInput);
}

void ApplySourcePixelRules(
	TArrayView64<FLinearColor> Pixels,
	int32 Width,
	int32 Height,
	const FTextureRules& Rules)
{
	if (Width <= 0 || Height <= 0 || Pixels.Num() < static_cast<int64>(Width) * Height)
	{
		return;
	}

	if (Rules.Swizzle != UnityIdentitySwizzle)
	{
		const uint32 SourceR = Rules.Swizzle & 0xFFu;
		const uint32 SourceG = (Rules.Swizzle >> 8) & 0xFFu;
		const uint32 SourceB = (Rules.Swizzle >> 16) & 0xFFu;
		const uint32 SourceA = (Rules.Swizzle >> 24) & 0xFFu;
		for (FLinearColor& Pixel : Pixels)
		{
			const FLinearColor Input = Pixel;
			Pixel = FLinearColor(
				ReadSwizzledChannel(Input, SourceR),
				ReadSwizzledChannel(Input, SourceG),
				ReadSwizzledChannel(Input, SourceB),
				ReadSwizzledChannel(Input, SourceA));
		}
	}

	if (Rules.bNormalFromGrayscale)
	{
		// Each slice is one Width x Height image.
		const int64 SliceSize = static_cast<int64>(Width) * Height;
		const int64 SliceCount = Pixels.Num() / SliceSize;
		const float Strength = Rules.Bumpiness * UnityBumpinessToSlopeScale;
		TArray64<float> Heights;
		Heights.SetNumUninitialized(SliceSize);
		for (int64 Slice = 0; Slice < SliceCount; ++Slice)
		{
			FLinearColor* SlicePixels = Pixels.GetData() + Slice * SliceSize;
			for (int64 Index = 0; Index < SliceSize; ++Index)
			{
				const FLinearColor& Pixel = SlicePixels[Index];
				Heights[Index] = (Pixel.R + Pixel.G + Pixel.B) / 3.0f;
			}
			auto HeightAt = [&Heights, Width, Height, &Rules](int32 X, int32 Y)
			{
				return Heights[static_cast<int64>(AddressPixel(Y, Height, Rules.AddressY)) * Width +
					AddressPixel(X, Width, Rules.AddressX)];
			};
			for (int32 Y = 0; Y < Height; ++Y)
			{
				for (int32 X = 0; X < Width; ++X)
				{
					// +U is right, +V is up the image (towards row 0).
					float SlopeU = 0.0f;
					float SlopeV = 0.0f;
					if (Rules.NormalMapFilter == 1)
					{
						SlopeU = ((HeightAt(X + 1, Y - 1) + 2.0f * HeightAt(X + 1, Y) + HeightAt(X + 1, Y + 1)) -
							(HeightAt(X - 1, Y - 1) + 2.0f * HeightAt(X - 1, Y) + HeightAt(X - 1, Y + 1))) / 8.0f;
						SlopeV = ((HeightAt(X - 1, Y - 1) + 2.0f * HeightAt(X, Y - 1) + HeightAt(X + 1, Y - 1)) -
							(HeightAt(X - 1, Y + 1) + 2.0f * HeightAt(X, Y + 1) + HeightAt(X + 1, Y + 1))) / 8.0f;
					}
					else
					{
						SlopeU = HeightAt(X + 1, Y) - HeightAt(X, Y);
						SlopeV = HeightAt(X, Y - 1) - HeightAt(X, Y);
					}
					const FVector3f Normal = FVector3f(-SlopeU * Strength, -SlopeV * Strength, 1.0f).GetSafeNormal();
					SlicePixels[static_cast<int64>(Y) * Width + X] = FLinearColor(
						Normal.X * 0.5f + 0.5f,
						Normal.Y * 0.5f + 0.5f,
						Normal.Z * 0.5f + 0.5f,
						1.0f);
				}
			}
		}
		return;
	}

	if (Rules.bNormalMap)
	{
		return;
	}
	if (Rules.AlphaUsage == EUnityTextureAlphaUsage::FromGrayScale)
	{
		// "the average values of the texture source file's RGB channels"
		for (FLinearColor& Pixel : Pixels)
		{
			Pixel.A = (Pixel.R + Pixel.G + Pixel.B) / 3.0f;
		}
	}
	else if (Rules.AlphaUsage == EUnityTextureAlphaUsage::None)
	{
		for (FLinearColor& Pixel : Pixels)
		{
			Pixel.A = 1.0f;
		}
	}
}

void ApplySourceChannelTransform(
	TArrayView64<FColor> Pixels,
	ESourceChannelTransform Transform)
{
	for (FColor& Pixel : Pixels)
	{
		if (Transform == ESourceChannelTransform::RedToAlpha)
		{
			Pixel.A = Pixel.R;
		}
		else if (Transform == ESourceChannelTransform::AlphaToRed)
		{
			Pixel.R = Pixel.A;
		}
	}
}

int32 ResolveNPOTScaledSize(int32 Size, EUnityTextureNPOTScale Scale)
{
	// Measured per axis in Unity 2022.3: To Nearest picks the power
	// of two nearer by linear distance, and the larger one on a tie.
	if (Size <= 0 || FMath::IsPowerOfTwo(Size) || Scale == EUnityTextureNPOTScale::None)
	{
		return Size;
	}
	const int32 Larger = static_cast<int32>(FMath::RoundUpToPowerOfTwo(static_cast<uint32>(Size)));
	const int32 Smaller = Larger >> 1;
	switch (Scale)
	{
	case EUnityTextureNPOTScale::ToLarger:
		return Larger;
	case EUnityTextureNPOTScale::ToSmaller:
		return Smaller;
	case EUnityTextureNPOTScale::ToNearest:
	default:
		return Size - Smaller < Larger - Size ? Smaller : Larger;
	}
}

FString GetUnityTextureFormatName(int32 Format)
{
	if (Format == -1)
	{
		return TEXT("Automatic");
	}
	if (const FFormatMapping* Mapping = FindFormatMapping(Format))
	{
		return Mapping->Name;
	}
	if (IsKnownUnsupportedHDRFormat(Format))
	{
		return FString::Printf(TEXT("ASTC_HDR_%d"), Format);
	}
	if (IsKnownUnsupportedPlatformFormat(Format))
	{
		return FString::Printf(TEXT("platform format %d"), Format);
	}
	return FString::Printf(TEXT("unknown format %d"), Format);
}
}
