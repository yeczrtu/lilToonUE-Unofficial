#include "UnityTextureAssetImporter.h"

#include "UnityAssetImportUtilities.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackageImporterLog.h"
#include "UnityPackagePathResolver.h"
#include "UnityTextureImportSettings.h"
#include "UnityYamlPrimitives.h"

#include "AssetImportTask.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureCube.h"
#include "Factories/TextureFactory.h"
#include "IAssetTools.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "ImageCoreUtils.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "TextureCompiler.h"
#include "TextureImportSettings.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
bool ConfigureUnityTextureImportTasks(
	const TArray<UAssetImportTask*>& Tasks,
	UTextureFactory* TextureFactory)
{
	if (!TextureFactory || Tasks.IsEmpty())
	{
		return false;
	}

	for (UAssetImportTask* Task : Tasks)
	{
		if (!Task)
		{
			return false;
		}
	}

	for (UAssetImportTask* Task : Tasks)
	{
		// Supplying a factory deliberately bypasses Interchange. UE 5.8 waits for
		// each Interchange texture's compilation before moving to the next source,
		// while UTextureFactory lets the existing batch FinishCompilation below
		// resolve all pending texture builds together. A long-lat Cube task already
		// carries its own factory.
		if (!Task->Factory)
		{
			Task->Factory = TextureFactory;
		}
		Task->bAsync = false;
	}
	return true;
}

enum class EUnityCubeTextureImport : uint8
{
	/** Not a Unity Cube texture: imported as a 2D texture. */
	None,
	/** Long-lat Radiance .hdr: UTextureFactory builds the long-lat UTextureCube. */
	LongLatHDR,
	/** Long-lat image UTextureFactory only imports as 2D (.exr): decoded here into a long-lat UTextureCube. */
	LongLatDecoded,
	/** A Cube source the importer cannot convert: imported as a 2D texture, with a diagnostic. */
	Unsupported
};

struct FUnityCubeTextureDecision
{
	EUnityCubeTextureImport Import = EUnityCubeTextureImport::None;
	FString Issue;
};

const TCHAR* GetUnityCubemapMappingName(int32 GenerateCubemap)
{
	using lilToon::UnityTextureImport::EUnityTextureImporterGenerateCubemap;
	switch (static_cast<EUnityTextureImporterGenerateCubemap>(GenerateCubemap))
	{
	case EUnityTextureImporterGenerateCubemap::Spheremap:
	case EUnityTextureImporterGenerateCubemap::SimpleSpheremap:
	case EUnityTextureImporterGenerateCubemap::NiceSpheremap:
		return TEXT("Mirrored Ball");
	case EUnityTextureImporterGenerateCubemap::Cylindrical:
		return TEXT("Latitude-Longitude Layout");
	case EUnityTextureImporterGenerateCubemap::FullCubemap:
		return TEXT("6 Frames Layout");
	case EUnityTextureImporterGenerateCubemap::AutoCubemap:
		return TEXT("Auto");
	default:
		return TEXT("unknown");
	}
}

bool ReadUnityTextureSourceSize(const FUnityPackageFileEntry& Entry, int64& OutWidth, int64& OutHeight)
{
	TArray64<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *Entry.AssetTempFilename))
	{
		return false;
	}
	IImageWrapperModule& ImageWrapperModule =
		FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
	const EImageFormat Format = ImageWrapperModule.DetectImageFormat(Bytes.GetData(), Bytes.Num());
	const TSharedPtr<IImageWrapper> Wrapper = Format == EImageFormat::Invalid
		? TSharedPtr<IImageWrapper>()
		: ImageWrapperModule.CreateImageWrapper(Format);
	// SetCompressed only parses the header; the pixels are decoded by the import itself.
	if (!Wrapper.IsValid() || !Wrapper->SetCompressed(Bytes.GetData(), Bytes.Num()))
	{
		return false;
	}
	OutWidth = Wrapper->GetWidth();
	OutHeight = Wrapper->GetHeight();
	return OutWidth > 0 && OutHeight > 0;
}

/**
 * Unity's TextureImporter turns a 2D image into a Cube texture when its shape is Cube. The importer
 * keeps UE's long-lat Cube (its face layout and orientation; lilToon reads material Custom Cubes
 * rotated to match Unity), so only Unity's long-lat mapping converts: Latitude-Longitude Layout,
 * or Auto on a 2:1 image. HDR sources only: UTextureFactory turns a Radiance .hdr into a long-lat
 * UTextureCube, and an .exr carries the same float data through the decoded path.
 * Measured in Unity 2022.3: Auto on a 2:1 image gives the same
 * faces as Latitude-Longitude Layout. Unity also reads other near-2:1 images (1.98:1 to 2.34:1 measured)
 * as long-lat; only an exact 2:1 is converted here.
 */
FUnityCubeTextureDecision ResolveUnityCubeTextureImport(
	const FUnityPackageFileEntry& Entry,
	const lilToon::UnityTextureImport::FImporterSettings& Settings)
{
	using namespace lilToon::UnityTextureImport;
	FUnityCubeTextureDecision Decision;
	if (GetEffectiveTextureShape(Settings) != static_cast<int32>(EUnityTextureImporterShape::TextureCube))
	{
		return Decision;
	}

	Decision.Import = EUnityCubeTextureImport::Unsupported;
	const bool bHDR = Entry.Extension == TEXT("hdr");
	if (!bHDR && Entry.Extension != TEXT("exr"))
	{
		Decision.Issue = FString::Printf(
			TEXT("Unity Cube texture %s is a .%s image; only long-lat .hdr and .exr Cube textures become a UTextureCube, so it is imported as a 2D texture."),
			*Entry.UnityPath,
			*Entry.Extension);
		return Decision;
	}

	const int32 Mapping = Settings.bHasGenerateCubemap
		? Settings.GenerateCubemap
		: static_cast<int32>(EUnityTextureImporterGenerateCubemap::AutoCubemap);
	if (Mapping == static_cast<int32>(EUnityTextureImporterGenerateCubemap::AutoCubemap))
	{
		int64 Width = 0;
		int64 Height = 0;
		if (!ReadUnityTextureSourceSize(Entry, Width, Height))
		{
			Decision.Issue = FString::Printf(
				TEXT("Could not read the image size of Unity Cube texture %s to resolve its Auto mapping; it is imported as a 2D texture."),
				*Entry.UnityPath);
			return Decision;
		}
		if (Width != Height * 2)
		{
			Decision.Issue = FString::Printf(
				TEXT("Unity Cube texture %s uses the Auto mapping on a %lldx%lld image; only a 2:1 image is converted as a long-lat layout, so it is imported as a 2D texture."),
				*Entry.UnityPath,
				Width,
				Height);
			return Decision;
		}
	}
	else if (Mapping != static_cast<int32>(EUnityTextureImporterGenerateCubemap::Cylindrical))
	{
		Decision.Issue = FString::Printf(
			TEXT("Unity Cube texture %s uses the %s mapping (generateCubemap %d); only the Latitude-Longitude Layout (or Auto on a 2:1 image) becomes a UTextureCube, so it is imported as a 2D texture."),
			*Entry.UnityPath,
			GetUnityCubemapMappingName(Mapping),
			Mapping);
		return Decision;
	}

	Decision.Import = bHDR ? EUnityCubeTextureImport::LongLatHDR : EUnityCubeTextureImport::LongLatDecoded;
	return Decision;
}

/** Builds the long-lat UTextureCube UTextureFactory would build from a Radiance .hdr, from another float image. */
UTextureCube* ImportDecodedLongLatTextureCube(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPackageFileEntry& Entry,
	UTextureFactory& TextureFactory,
	FString& OutError)
{
	const FString ObjectName = MakeSafeObjectName(FPaths::GetBaseFilename(Entry.UnityPath));
	const FPlannedAssetDestination* Destination = Context.PlannedImportedAssetDestinations.Find(
		MakePlannedAssetDestinationKey(Entry.UnityGuid, ObjectName));
	if (!Destination)
	{
		OutError = FString::Printf(TEXT("Missing preflight destination for texture %s."), *Entry.UnityPath);
		return nullptr;
	}

	FImage Image;
	if (!FImageUtils::LoadImage(*Entry.AssetTempFilename, Image) || Image.SizeX <= 0 || Image.SizeY <= 0)
	{
		OutError = FString::Printf(TEXT("Could not decode Unity Cube texture %s."), *Entry.UnityPath);
		return nullptr;
	}
	const ETextureSourceFormat SourceFormat = FImageCoreUtils::ConvertToTextureSourceFormat(Image.Format);
	if (SourceFormat == TSF_Invalid || !ERawImageFormat::IsHDR(Image.Format))
	{
		OutError = FString::Printf(
			TEXT("Unity Cube texture %s decoded as %s, not a float image."),
			*Entry.UnityPath,
			ERawImageFormat::GetName(Image.Format));
		return nullptr;
	}

	UPackage* Package = CreatePackage(*Destination->PackageName);
	// CreateTextureCube reuses or replaces an asset an earlier import left at this path, as the
	// import tasks do.
	UTextureCube* TextureCube = Package
		? TextureFactory.CreateTextureCube(Package, FName(*Destination->ObjectName), RF_Public | RF_Standalone | RF_Transactional)
		: nullptr;
	if (!TextureCube)
	{
		OutError = FString::Printf(TEXT("Could not create %s for Unity Cube texture %s."), *Destination->PackageName, *Entry.UnityPath);
		return nullptr;
	}

	// One slice, as UTextureFactory stores a Radiance .hdr: the texture build unwraps the long-lat
	// image into Cube faces.
	TextureCube->Source.Init(Image.SizeX, Image.SizeY, 1, 1, SourceFormat, Image.RawData.GetData());
	TextureCube->CompressionSettings = TC_HDR;
	TextureCube->SRGB = false;
	UE::TextureUtilitiesCommon::ApplyDefaultsForNewlyImportedTextures(TextureCube, false);
	FAssetRegistryModule::AssetCreated(TextureCube);
	TextureCube->MarkPackageDirty();
	TextureCube->PostEditChange();
	return TextureCube;
}

void AddTextureToCompilationBatch(
	UTexture* Texture,
	TSet<UTexture*>& InOutSeenTextures,
	TArray<UTexture*>& InOutTextures)
{
	if (Texture && !InOutSeenTextures.Contains(Texture))
	{
		InOutSeenTextures.Add(Texture);
		InOutTextures.Add(Texture);
	}
}
}

bool IsTextureExtension(const FString& Extension)
{
	// Unity texture files that UTextureFactory imports (UE 5.8 Formats list).
	return Extension == TEXT("png") || Extension == TEXT("jpg") || Extension == TEXT("jpeg") || Extension == TEXT("tga") ||
		Extension == TEXT("bmp") || Extension == TEXT("exr") || Extension == TEXT("hdr") || Extension == TEXT("tif") ||
		Extension == TEXT("tiff") || Extension == TEXT("psd") || Extension == TEXT("dds");
}

bool IsUnityTextureExtensionUnsupportedByUnreal(const FString& Extension)
{
	// Texture files Unity imports (TextureImporter, PSD Importer, IHVImageFormatImporter) or texture
	// assets it serializes, which UTextureFactory has no reader for.
	return Extension == TEXT("psb") || Extension == TEXT("gif") || Extension == TEXT("iff") ||
		Extension == TEXT("pict") || Extension == TEXT("pct") || Extension == TEXT("pic") ||
		Extension == TEXT("ktx") || Extension == TEXT("pvr") || Extension == TEXT("astc") ||
		Extension == TEXT("rendertexture") || Extension == TEXT("cubemap");
}

namespace
{
/** The texture class a text-serialized Unity asset holds, or nullptr. */
const TCHAR* FindSerializedUnityTextureClass(const TArray<uint8>& Bytes)
{
	static const char YamlHeader[] = "%YAML";
	if (Bytes.Num() < 5 || FMemory::Memcmp(Bytes.GetData(), YamlHeader, 5) != 0)
	{
		return nullptr;
	}
	struct FClass
	{
		const char* Tag;
		const TCHAR* Name;
	};
	static const FClass Classes[] = {
		{ "--- !u!28 ", TEXT("Texture2D") },
		{ "--- !u!89 ", TEXT("Cubemap") },
		{ "--- !u!117 ", TEXT("Texture3D") },
		{ "--- !u!187 ", TEXT("Texture2DArray") },
		{ "--- !u!188 ", TEXT("CubemapArray") },
		{ "--- !u!84 ", TEXT("RenderTexture") },
		{ "--- !u!86 ", TEXT("CustomRenderTexture") }
	};
	for (const FClass& Class : Classes)
	{
		const int32 TagLength = FCStringAnsi::Strlen(Class.Tag);
		for (int32 Index = 0; Index + TagLength <= Bytes.Num(); ++Index)
		{
			if (Bytes[Index] == '-' && FMemory::Memcmp(Bytes.GetData() + Index, Class.Tag, TagLength) == 0)
			{
				return Class.Name;
			}
		}
	}
	return nullptr;
}

void ReportUnsupportedUnityTextureFormats(FlilToonUnityPackageImportContext& Context)
{
	TSet<FString> Reported;
	auto Report = [&Context, &Reported](const FUnityPackageFileEntry& Entry, const FString& Kind)
	{
		if (Reported.Contains(Entry.UnityGuid))
		{
			return;
		}
		Reported.Add(Entry.UnityGuid);
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("UnityTextureFormatUnsupported"),
			FString::Printf(
				TEXT("Unity texture %s is %s, which Unreal cannot import; it is not imported and materials that sample it get no texture."),
				*Entry.UnityPath,
				*Kind),
			Entry.UnityGuid,
			Entry.UnityPath);
	};

	for (const FUnityPackageFileEntry& Entry : Context.Entries)
	{
		if (!Entry.bHasAsset || Entry.UnityPath.IsEmpty())
		{
			continue;
		}
		if (IsUnityTextureExtensionUnsupportedByUnreal(Entry.Extension))
		{
			Report(Entry, FString::Printf(TEXT("a .%s file"), *Entry.Extension));
		}
		else if (Entry.Extension == TEXT("asset"))
		{
			if (const TCHAR* ClassName = FindSerializedUnityTextureClass(Entry.AssetBytes))
			{
				Report(Entry, FString::Printf(TEXT("a serialized %s asset"), ClassName));
			}
		}
	}

	// A texture slot that points at another package entry (a binary-serialized asset, for one).
	for (const FUnityMaterialData& Material : Context.UnityMaterials)
	{
		for (const TPair<FString, FUnityTexEnvLite>& Pair : Material.Textures)
		{
			if (!Pair.Value.Texture.IsValid())
			{
				continue;
			}
			FUnityPackageFileEntry* const* Found = Context.EntriesByGuid.Find(Pair.Value.Texture.Guid);
			const FUnityPackageFileEntry* Entry = Found ? *Found : nullptr;
			// A model's embedded textures are model sub-assets, not a texture file format.
			const bool bModel = Entry &&
				(Entry->Extension == TEXT("fbx") || Entry->Extension == TEXT("obj") ||
					Entry->Extension == TEXT("blend") || Entry->Extension == TEXT("dae"));
			if (Entry && Entry->bHasAsset && !IsTextureExtension(Entry->Extension) && !bModel)
			{
				Report(*Entry, FString::Printf(
					TEXT("a .%s asset that material property %s samples"),
					*Entry->Extension,
					*Pair.Key));
			}
		}
	}
}
}

struct FUnityTextureImportAdjustment
{
	FString UnityTextureFormat;
	bool bUnityTextureFormatAutomatic = true;
	FString SourceFormatBefore;
	FString SourceFormatAfter;
	bool bNormalizedAutomaticRGBA16ToBGRA8 = false;
	TArray<lilToon::UnityTextureImport::FDecisionDiagnostic> Diagnostics;
};

struct FImportedTextureToFinalize
{
	/** A 2D texture or a long-lat UTextureCube. */
	UTexture* Texture = nullptr;
	const FUnityPackageFileEntry* SourceEntry = nullptr;
};

ETextureCompressionQuality ConvertUnityCompressionQualityToUE(int32 UnityCompressionQuality)
{
	if (UnityCompressionQuality >= 90)
	{
		return TCQ_Highest;
	}
	if (UnityCompressionQuality >= 70)
	{
		return TCQ_High;
	}
	if (UnityCompressionQuality >= 40)
	{
		return TCQ_Medium;
	}
	if (UnityCompressionQuality >= 20)
	{
		return TCQ_Low;
	}
	return TCQ_Lowest;
}

void ApplyUnityTextureSamplerSettings(UTexture* Texture, const lilToon::UnityTextureImport::FTextureRules& Rules)
{
	// A Cube texture has no address mode.
	if (UTexture2D* Texture2D = Cast<UTexture2D>(Texture))
	{
		Texture2D->AddressX = Rules.AddressX;
		Texture2D->AddressY = Rules.AddressY;
	}
	Texture->Filter = Rules.Filter;
	if (Rules.bControlsMipmaps)
	{
		Texture->MipGenSettings = Rules.bMipmaps ? TMGS_FromTextureGroup : TMGS_NoMipmaps;
		Texture->bPreserveBorder = Rules.bPreserveBorder;
		// Unity's Preserve Coverage scales the alpha channel only.
		Texture->bDoScaleMipsForAlphaCoverage = Rules.bPreserveCoverage;
		if (Rules.bPreserveCoverage)
		{
			Texture->AlphaCoverageThresholds = FVector4(0.0, 0.0, 0.0, Rules.AlphaTestReferenceValue);
		}
	}
	// Unity's mip bias is a sampler bias; UTexture::LODBias drops mip levels, so it is not mapped.
	Texture->MaxTextureSize = Rules.MaxTextureSize;
	if (Rules.Kind != lilToon::UnityTextureImport::EUnityTextureImporterKind::IHVImageFormatImporter)
	{
		Texture->CompressionQuality = ConvertUnityCompressionQualityToUE(Rules.CompressionQuality);
	}
}

void GatherTextureUsage(const FlilToonUnityPackageImportContext& Context, TMap<FString, TSet<FString>>& OutTextureUsages)
{
	// For the report only: import settings come from each texture's .meta, never from these names.
	for (const FUnityMaterialData& Material : Context.UnityMaterials)
	{
		for (const TPair<FString, FUnityTexEnvLite>& Pair : Material.Textures)
		{
			if (Pair.Value.Texture.IsValid())
			{
				OutTextureUsages.FindOrAdd(Pair.Value.Texture.Guid).Add(Pair.Key);
			}
		}
	}
}

bool ResolveUnityTextureSRGB(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityMaterialData& Material,
	const FString& Key,
	bool& bOutSRGB)
{
	const FUnityTexEnvLite* TexEnv = Material.Textures.Find(Key);
	if (!TexEnv || !TexEnv->Texture.IsValid())
	{
		return false;
	}

	// The imported texture samples in the color space Unity's importer gives it (including the
	// formats Unity always samples linearly).
	if (const UTexture2D* Texture = Context.TexturesByGuid.FindRef(TexEnv->Texture.Guid))
	{
		bOutSRGB = Texture->SRGB;
		return true;
	}

	FUnityPackageFileEntry* const* SourceEntry = Context.EntriesByGuid.Find(TexEnv->Texture.Guid);
	if (!SourceEntry || !*SourceEntry)
	{
		return false;
	}
	bOutSRGB = lilToon::UnityTextureImport::ResolveTextureRules(
		lilToon::UnityTextureImport::ParseImporterSettings((*SourceEntry)->MetaText)).bSRGB;
	return true;
}

bool GetUnityTextureNormalDecoding(
	const FlilToonUnityPackageImportContext& Context,
	const FString& TextureGuid,
	bool& bOutNormalMap,
	bool& bOutUnityFlipGreenChannel)
{
	FUnityPackageFileEntry* const* SourceEntry = Context.EntriesByGuid.Find(TextureGuid);
	if (!SourceEntry || !*SourceEntry)
	{
		return false;
	}
	const lilToon::UnityTextureImport::FTextureRules Rules = lilToon::UnityTextureImport::ResolveTextureRules(
		lilToon::UnityTextureImport::ParseImporterSettings((*SourceEntry)->MetaText));
	bOutNormalMap = Rules.bNormalMap;
	bOutUnityFlipGreenChannel = Rules.bUnityFlipGreenChannel;
	return true;
}

FString GetTextureSourceFormatName(ETextureSourceFormat Format)
{
	switch (Format)
	{
	case TSF_G8:
		return TEXT("TSF_G8");
	case TSF_BGRA8:
		return TEXT("TSF_BGRA8");
	case TSF_BGRE8:
		return TEXT("TSF_BGRE8");
	case TSF_RGBA16:
		return TEXT("TSF_RGBA16");
	case TSF_RGBA16F:
		return TEXT("TSF_RGBA16F");
	case TSF_RGBA8_DEPRECATED:
		return TEXT("TSF_RGBA8_DEPRECATED");
	case TSF_RGBE8_DEPRECATED:
		return TEXT("TSF_RGBE8_DEPRECATED");
	case TSF_G16:
		return TEXT("TSF_G16");
	case TSF_RGBA32F:
		return TEXT("TSF_RGBA32F");
	case TSF_R16F:
		return TEXT("TSF_R16F");
	case TSF_R32F:
		return TEXT("TSF_R32F");
	case TSF_Invalid:
	default:
		return TEXT("TSF_Invalid");
	}
}

FString GetTextureSourceFormatName(const UTexture* Texture)
{
	return Texture && Texture->Source.IsValid()
		? GetTextureSourceFormatName(Texture->Source.GetFormat())
		: TEXT("<invalid>");
}

/** Matches FImageCore::DetectAlphaChannel's threshold. */
constexpr float UnityTextureOpaqueAlphaThreshold = 254.5f / 255.0f;

lilToon::UnityTextureImport::FSourceCharacteristics InspectUnityTextureSource(UTexture* Texture)
{
	lilToon::UnityTextureImport::FSourceCharacteristics Result;
	Result.bHDR = Texture && Texture->HasHDRSource();

	// TextureFactory has already decoded the file and FTextureSource::Init caches
	// the mip-zero channel extrema. Reopening the original file here used to decode
	// every texture a second time, which was especially costly for large PNG/TGA
	// packages. Reading the cached extrema is constant-time and uses the exact same
	// source pixels that Unreal imported.
	if (Texture && Texture->Source.IsValid())
	{
		const ETextureSourceFormat SourceFormat = Texture->Source.GetFormat();
		TArray<FTextureSourceLayerColorInfo> LayerColorInfo;
		if (Texture->Source.HasLayerColorInfo())
		{
			Texture->Source.GetLayerColorInfo(LayerColorInfo);
		}

		auto HasNonOpaqueAlpha = [SourceFormat](float MinimumAlpha)
		{
			if (SourceFormat == TSF_BGRA8 ||
				SourceFormat == TSF_RGBA8_DEPRECATED ||
				SourceFormat == TSF_RGBA16)
			{
				return MinimumAlpha < 1.0f;
			}
			if (SourceFormat == TSF_RGBA16F || SourceFormat == TSF_RGBA32F)
			{
				return MinimumAlpha <= UnityTextureOpaqueAlphaThreshold;
			}
			return false;
		};

		if (!LayerColorInfo.IsEmpty())
		{
			for (const FTextureSourceLayerColorInfo& LayerInfo : LayerColorInfo)
			{
				Result.bHasAlpha |= HasNonOpaqueAlpha(LayerInfo.ColorMin.A);
			}
		}
		else
		{
			// Legacy or unusual factories may not populate the cache. Scanning the
			// existing TextureSource is still cheaper than reopening and decoding the
			// original image, and preserves the previous conservative fallback.
			bool bComputedSourceAlpha = false;
			for (int32 LayerIndex = 0; LayerIndex < Texture->Source.GetNumLayers(); ++LayerIndex)
			{
				FLinearColor ColorMin;
				FLinearColor ColorMax;
				if (Texture->Source.ComputeChannelLinearMinMax(LayerIndex, ColorMin, ColorMax))
				{
					bComputedSourceAlpha = true;
					Result.bHasAlpha |= HasNonOpaqueAlpha(ColorMin.A);
				}
			}
			if (!bComputedSourceAlpha)
			{
				Result.bHasAlpha = SourceFormat == TSF_BGRA8 ||
					SourceFormat == TSF_RGBA8_DEPRECATED ||
					SourceFormat == TSF_RGBA16 ||
					SourceFormat == TSF_RGBA16F ||
					SourceFormat == TSF_RGBA32F;
			}
		}
	}
	return Result;
}

/** The source format that keeps a rewritten image's precision: 8-bit, 16-bit, half or float RGBA. */
ERawImageFormat::Type GetUnityPixelRuleStorageFormat(ERawImageFormat::Type Format)
{
	switch (Format)
	{
	case ERawImageFormat::G8:
	case ERawImageFormat::BGRA8:
		return ERawImageFormat::BGRA8;
	case ERawImageFormat::G16:
	case ERawImageFormat::RGBA16:
		return ERawImageFormat::RGBA16;
	case ERawImageFormat::R16F:
	case ERawImageFormat::RGBA16F:
		return ERawImageFormat::RGBA16F;
	default:
		return ERawImageFormat::RGBA32F;
	}
}

/** Rewrites the stored source pixels with Unity's swizzle, alpha source and normal-from-grayscale rules. */
bool ApplyUnitySourcePixelRules(
	UTexture* Texture,
	const lilToon::UnityTextureImport::FTextureRules& Rules,
	bool& bOutHasAlpha)
{
	if (!Texture || !Texture->Source.IsValid())
	{
		return false;
	}
	FImage SourceImage;
	if (!Texture->Source.GetMipImage(SourceImage, 0) || SourceImage.SizeX <= 0 || SourceImage.SizeY <= 0)
	{
		return false;
	}

	// Unity's rules read the stored channel values: no gamma conversion either way.
	SourceImage.GammaSpace = EGammaSpace::Linear;
	FImage Values;
	SourceImage.CopyTo(Values, ERawImageFormat::RGBA32F, EGammaSpace::Linear);
	const TArrayView64<FLinearColor> Pixels = Values.AsRGBA32F();
	lilToon::UnityTextureImport::ApplySourcePixelRules(Pixels, Values.SizeX, Values.SizeY, Rules);
	bOutHasAlpha = false;
	for (const FLinearColor& Pixel : Pixels)
	{
		if (Pixel.A <= UnityTextureOpaqueAlphaThreshold)
		{
			bOutHasAlpha = true;
			break;
		}
	}

	const ERawImageFormat::Type StorageFormat = GetUnityPixelRuleStorageFormat(SourceImage.Format);
	FImage Stored;
	Values.CopyTo(Stored, StorageFormat, EGammaSpace::Linear);
	Texture->Source.Init(
		Stored.SizeX,
		Stored.SizeY,
		FMath::Max(Stored.NumSlices, 1),
		1,
		FImageCoreUtils::ConvertToTextureSourceFormat(StorageFormat),
		Stored.RawData.GetData());
	return true;
}

uint8 QuantizeUnityAutomatic16BitChannelTo8Bit(uint16 Value)
{
	return static_cast<uint8>((static_cast<uint32>(Value) + 128u) / 257u);
}

bool NormalizeRGBA16ImageToBGRA8TextureSource(UTexture* Texture, const FImage& SourceImage)
{
	if (!Texture || SourceImage.Format != ERawImageFormat::RGBA16 || SourceImage.SizeX <= 0 || SourceImage.SizeY <= 0)
	{
		return false;
	}

	const int32 NumSlices = FMath::Max(SourceImage.NumSlices, 1);
	const int64 PixelCount = static_cast<int64>(SourceImage.SizeX) * SourceImage.SizeY * NumSlices;
	const TArrayView64<const uint16> SourceChannels = SourceImage.AsRGBA16();
	if (SourceChannels.Num() < PixelCount * 4)
	{
		return false;
	}

	TArray64<uint8> ConvertedBGRA;
	ConvertedBGRA.SetNumUninitialized(PixelCount * 4);
	for (int64 PixelIndex = 0; PixelIndex < PixelCount; ++PixelIndex)
	{
		const int64 SourceOffset = PixelIndex * 4;
		const int64 DestOffset = PixelIndex * 4;
		ConvertedBGRA[DestOffset + 0] = QuantizeUnityAutomatic16BitChannelTo8Bit(SourceChannels[SourceOffset + 2]);
		ConvertedBGRA[DestOffset + 1] = QuantizeUnityAutomatic16BitChannelTo8Bit(SourceChannels[SourceOffset + 1]);
		ConvertedBGRA[DestOffset + 2] = QuantizeUnityAutomatic16BitChannelTo8Bit(SourceChannels[SourceOffset + 0]);
		ConvertedBGRA[DestOffset + 3] = QuantizeUnityAutomatic16BitChannelTo8Bit(SourceChannels[SourceOffset + 3]);
	}

	Texture->Source.Init(SourceImage.SizeX, SourceImage.SizeY, NumSlices, 1, TSF_BGRA8, ConvertedBGRA.GetData());
	return true;
}

bool NormalizeAutomaticRGBA16TextureSourceToBGRA8(UTexture* Texture, const FUnityPackageFileEntry& SourceEntry)
{
	if (!Texture || !Texture->Source.IsValid())
	{
		return false;
	}

	FImage SourceImage;
	if (!Texture->Source.GetMipImage(SourceImage, 0))
	{
		UE_LOG(
			LoglilToonUnityPackageImporter,
			Warning,
			TEXT("Failed to read imported texture source for Automatic RGBA16 normalization: %s"),
			*SourceEntry.UnityPath);
		return false;
	}

	if (NormalizeRGBA16ImageToBGRA8TextureSource(Texture, SourceImage))
	{
		return true;
	}

	UE_LOG(
		LoglilToonUnityPackageImporter,
		Warning,
		TEXT("Automatic texture %s imported as TSF_RGBA16 but could not be normalized from source image format %s"),
		*SourceEntry.UnityPath,
		ERawImageFormat::GetName(SourceImage.Format));
	return false;
}

bool ApplyUnitySourceChannelTransform(
	UTexture* Texture,
	lilToon::UnityTextureImport::ESourceChannelTransform Transform)
{
	using lilToon::UnityTextureImport::ESourceChannelTransform;
	if (Transform == ESourceChannelTransform::None)
	{
		return true;
	}
	if (!Texture || !Texture->Source.IsValid())
	{
		return false;
	}

	FImage SourceImage;
	if (!Texture->Source.GetMipImage(SourceImage, 0))
	{
		return false;
	}

	FImage ConvertedImage;
	SourceImage.CopyTo(ConvertedImage, ERawImageFormat::BGRA8, SourceImage.GammaSpace);
	if (ConvertedImage.SizeX <= 0 || ConvertedImage.SizeY <= 0 || ConvertedImage.RawData.IsEmpty())
	{
		return false;
	}

	lilToon::UnityTextureImport::ApplySourceChannelTransform(ConvertedImage.AsBGRA8(), Transform);

	Texture->Source.Init(
		ConvertedImage.SizeX,
		ConvertedImage.SizeY,
		FMath::Max(ConvertedImage.NumSlices, 1),
		1,
		TSF_BGRA8,
		ConvertedImage.RawData.GetData());
	return true;
}

/**
 * UE treats 16-bit source formats as linear regardless of Texture->SRGB. A texture Unity samples
 * as sRGB from an 8-bit-per-channel format keeps an 8-bit sRGB-capable source.
 */
bool ShouldNormalizeRGBA16ToBGRA8(
	const UTexture* Texture,
	bool bUsesEightBitChannels,
	bool bNormalMap)
{
	return Texture &&
		Texture->Source.IsValid() &&
		Texture->Source.GetFormat() == TSF_RGBA16 &&
		Texture->SRGB &&
		bUsesEightBitChannels &&
		!bNormalMap;
}

void AddTextureSummary(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPackageFileEntry& SourceEntry,
	const TSet<FString>* Usages,
	const UTexture* Texture,
	const FUnityTextureImportAdjustment* Adjustment = nullptr)
{
	if (!Context.Report || !Texture)
	{
		return;
	}

	const lilToon::UnityTextureImport::FImporterSettings ImporterSettings =
		lilToon::UnityTextureImport::ParseImporterSettings(SourceEntry.MetaText);
	const lilToon::UnityTextureImport::FTextureRules Rules =
		lilToon::UnityTextureImport::ResolveTextureRules(ImporterSettings);

	FlilToonUnityPackageTextureSummary& Summary = Context.Report->TextureSummaries.AddDefaulted_GetRef();
	Summary.UnityTextureName = FPaths::GetBaseFilename(SourceEntry.UnityPath);
	Summary.UnityGuid = SourceEntry.UnityGuid;
	Summary.UnityPath = SourceEntry.UnityPath;
	Summary.UEAssetPath = FSoftObjectPath(Texture);
	if (Usages)
	{
		for (const FString& Usage : *Usages)
		{
			Summary.UsageProperties.Add(Usage);
		}
		Summary.UsageProperties.Sort();
	}
	// Classified by Unity's importer settings: color = sampled as sRGB, normal = normal-map type.
	Summary.bClassifiedAsNormal = Rules.bNormalMap;
	Summary.bClassifiedAsColor = Texture->SRGB;
	Summary.bClassifiedAsMask = !Texture->SRGB && !Rules.bNormalMap;
	Summary.bSRGB = Texture->SRGB;
	Summary.CompressionSettings = static_cast<int32>(Texture->CompressionSettings);
	Summary.Filter = static_cast<int32>(Texture->Filter);
	if (const UTexture2D* Texture2D = Cast<UTexture2D>(Texture))
	{
		Summary.AddressX = static_cast<int32>(Texture2D->AddressX);
		Summary.AddressY = static_cast<int32>(Texture2D->AddressY);
	}
	Summary.MipGenSettings = static_cast<int32>(Texture->MipGenSettings);
	Summary.MaxTextureSize = Texture->MaxTextureSize;
	Summary.LODBias = Texture->LODBias;
	Summary.bPreserveBorder = Texture->bPreserveBorder;
	Summary.bScaleMipsForAlphaCoverage = Texture->bDoScaleMipsForAlphaCoverage;
	Summary.AlphaCoverageThresholds = Texture->AlphaCoverageThresholds;
	Summary.bCompressionNoAlpha = Texture->CompressionNoAlpha;
	Summary.CompressionQuality = static_cast<int32>(Texture->CompressionQuality);
	lilToon::UnityTextureImport::FPlatformSettings EffectivePlatformSettings;
	FString EffectivePlatformSource;
	ImporterSettings.GetEffectivePlatformSettings(EffectivePlatformSettings, EffectivePlatformSource);
	const int32 SerializedTextureFormat = EffectivePlatformSettings.bHasTextureFormat
		? EffectivePlatformSettings.TextureFormat
		: -1;
	Summary.UnityTextureFormat = Adjustment
		? Adjustment->UnityTextureFormat
		: FString::Printf(
			TEXT("%s: %s"),
			*EffectivePlatformSource,
			*lilToon::UnityTextureImport::GetUnityTextureFormatName(SerializedTextureFormat));
	Summary.bUnityTextureFormatAutomatic = Adjustment
		? Adjustment->bUnityTextureFormatAutomatic
		: SerializedTextureFormat < 0;
	Summary.SourceFormatBefore = Adjustment ? Adjustment->SourceFormatBefore : GetTextureSourceFormatName(Texture);
	Summary.SourceFormatAfter = Adjustment ? Adjustment->SourceFormatAfter : GetTextureSourceFormatName(Texture);
	Summary.bNormalizedAutomaticRGBA16ToBGRA8 = Adjustment && Adjustment->bNormalizedAutomaticRGBA16ToBGRA8;
	Summary.bUnityMetaHadSRGBTexture = ImporterSettings.bHasSRGBTexture;
	Summary.bUnityMetaSRGBTexture = ImporterSettings.bSRGBTexture;
	// The importer never overrides Unity's color space.
	Summary.bOverrodeSRGBForMaskData = false;
	Summary.UnityTextureType = Rules.TextureType;
	Summary.UnityAlphaSource = static_cast<int32>(Rules.AlphaUsage);
}

void ApplyUnityTextureImportSettings(
	UTexture* Texture,
	const FUnityPackageFileEntry& SourceEntry,
	FUnityTextureImportAdjustment* OutAdjustment = nullptr)
{
	using namespace lilToon::UnityTextureImport;
	if (!Texture)
	{
		return;
	}

	Texture->PreEditChange(nullptr);
	const FString SourceFormatBefore = GetTextureSourceFormatName(Texture);
	if (OutAdjustment)
	{
		OutAdjustment->SourceFormatBefore = SourceFormatBefore;
		OutAdjustment->SourceFormatAfter = SourceFormatBefore;
		OutAdjustment->bNormalizedAutomaticRGBA16ToBGRA8 = false;
		OutAdjustment->Diagnostics.Reset();
	}

	const FImporterSettings ImporterSettings = ParseImporterSettings(SourceEntry.MetaText);
	const FTextureRules Rules = ResolveTextureRules(ImporterSettings);
	TArray<FDecisionDiagnostic> Diagnostics = Rules.Diagnostics;
	FSourceCharacteristics SourceCharacteristics = InspectUnityTextureSource(Texture);

	// Swizzle, then Create from Grayscale or the Alpha Source, on the source pixels. Dropping the
	// alpha of an opaque source changes nothing.
	const bool bOnlyDropsOpaqueAlpha =
		Rules.AlphaUsage == EUnityTextureAlphaUsage::None &&
		Rules.Swizzle == UnityIdentitySwizzle &&
		!Rules.bNormalFromGrayscale &&
		!SourceCharacteristics.bHasAlpha;
	if (Rules.Kind != EUnityTextureImporterKind::IHVImageFormatImporter &&
		RequiresSourcePixelRules(Rules) && !bOnlyDropsOpaqueAlpha)
	{
		bool bHasAlpha = SourceCharacteristics.bHasAlpha;
		if (ApplyUnitySourcePixelRules(Texture, Rules, bHasAlpha))
		{
			SourceCharacteristics.bHasAlpha = bHasAlpha;
		}
		else
		{
			Diagnostics.Add({
				TEXT("UnityTextureSourcePixelRulesFailed"),
				TEXT("The texture source could not be read to apply Unity's swizzle, alpha source or normal-from-grayscale rule; the source pixels are imported unchanged.")
			});
		}
	}
	if (Rules.AlphaUsage == EUnityTextureAlphaUsage::None)
	{
		SourceCharacteristics.bHasAlpha = false;
	}
	else if (Rules.AlphaUsage == EUnityTextureAlphaUsage::FromGrayScale && !Rules.bNormalMap)
	{
		SourceCharacteristics.bHasAlpha = true;
	}

	FBuildDecision BuildDecision = ResolveBuildDecision(ImporterSettings, Rules, SourceCharacteristics);
	Diagnostics.Append(BuildDecision.Diagnostics);

	// Unity's color space; the formats Unity always samples linearly force it off.
	Texture->SRGB = Rules.bSRGB && !BuildDecision.bForceLinear && !Rules.bNormalMap;
	ApplyUnityTextureSamplerSettings(Texture, Rules);
	if (!BuildDecision.bKeepFactoryCompression)
	{
		Texture->CompressionSettings = BuildDecision.CompressionSettings;
		Texture->CompressionNoAlpha = BuildDecision.bCompressionNoAlpha;
		Texture->CompressionForceAlpha = BuildDecision.bCompressionForceAlpha;
		Texture->CompressionNone = BuildDecision.bCompressionNone;
		Texture->bNormalizeNormals = BuildDecision.bNormalizeNormals;
	}
	// Unity and Unreal use opposite tangent-space green conventions. A Unity-side
	// flip cancels the conversion; otherwise UE must flip during its texture build.
	Texture->bFlipGreenChannel = Rules.bNormalMap && !Rules.bUnityFlipGreenChannel;

	if (!ApplyUnitySourceChannelTransform(Texture, BuildDecision.SourceChannelTransform))
	{
		Diagnostics.Add({
			TEXT("UnityTextureSourceChannelTransformFailed"),
			TEXT("The Unity one-channel texture source could not be converted to the source channel required by the Unreal texture builder.")
		});
	}

	if (ShouldNormalizeRGBA16ToBGRA8(Texture, BuildDecision.bUsesEightBitChannels, Rules.bNormalMap))
	{
		const bool bNormalized = NormalizeAutomaticRGBA16TextureSourceToBGRA8(Texture, SourceEntry);
		if (OutAdjustment)
		{
			OutAdjustment->bNormalizedAutomaticRGBA16ToBGRA8 = bNormalized;
		}
	}

	// Non-Power of 2: Unity rescales a 2D texture whose sides are not powers of two.
	Texture->PowerOfTwoMode = ETexturePowerOfTwoSetting::None;
	Texture->ResizeDuringBuildX = 0;
	Texture->ResizeDuringBuildY = 0;
	if (Cast<UTexture2D>(Texture) && Texture->Source.IsValid() &&
		Rules.TextureShape == static_cast<int32>(EUnityTextureImporterShape::Texture2D))
	{
		const int32 Width = Texture->Source.GetSizeX();
		const int32 Height = Texture->Source.GetSizeY();
		const int32 ScaledWidth = ResolveNPOTScaledSize(Width, Rules.NPOTScale);
		const int32 ScaledHeight = ResolveNPOTScaledSize(Height, Rules.NPOTScale);
		if (ScaledWidth != Width || ScaledHeight != Height)
		{
			Texture->PowerOfTwoMode = ETexturePowerOfTwoSetting::ResizeToSpecificResolution;
			Texture->ResizeDuringBuildX = ScaledWidth;
			Texture->ResizeDuringBuildY = ScaledHeight;
		}
	}

	if (OutAdjustment)
	{
		OutAdjustment->UnityTextureFormat = BuildDecision.Description;
		OutAdjustment->bUnityTextureFormatAutomatic = BuildDecision.bAutomatic;
		OutAdjustment->SourceFormatAfter = GetTextureSourceFormatName(Texture);
		OutAdjustment->Diagnostics = MoveTemp(Diagnostics);
	}

	Texture->PostEditChange();
	Texture->MarkPackageDirty();
}

bool ImportTextureAssets(
	FlilToonUnityPackageImportContext& Context,
	FlilToonImportProgress EnterProgress,
	float WorkBudget)
{
	TArray<UAssetImportTask*> Tasks;
	TArray<TStrongObjectPtr<UAssetImportTask>> TaskOwners;
	TStrongObjectPtr<UTextureFactory> TextureFactory(NewObject<UTextureFactory>());
	// Unity's TextureImporter shape, not UE's prompt, decides whether a Radiance .hdr becomes a 2D
	// texture or a long-lat UTextureCube. The answer persists across the files of one factory.
	TextureFactory->HDRImportShouldBeLongLatCubeMap = EAppReturnType::NoAll;
	TStrongObjectPtr<UTextureFactory> CubeTextureFactory(NewObject<UTextureFactory>());
	CubeTextureFactory->HDRImportShouldBeLongLatCubeMap = EAppReturnType::YesAll;
	TArray<const FUnityPackageFileEntry*> DecodedCubeEntries;
	ReportUnsupportedUnityTextureFormats(Context);
	for (const FUnityPackageFileEntry& Entry : Context.Entries)
	{
		if (Entry.AssetTempFilename.IsEmpty() || !IsTextureExtension(Entry.Extension))
		{
			continue;
		}

		const lilToon::UnityTextureImport::FImporterSettings ImporterSettings =
			lilToon::UnityTextureImport::ParseImporterSettings(Entry.MetaText);
		const int32 TextureShape = lilToon::UnityTextureImport::GetEffectiveTextureShape(ImporterSettings);
		if (TextureShape == static_cast<int32>(lilToon::UnityTextureImport::EUnityTextureImporterShape::Texture2DArray) ||
			TextureShape == static_cast<int32>(lilToon::UnityTextureImport::EUnityTextureImporterShape::Texture3D))
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("UnityTextureShapeUnsupported"),
				FString::Printf(
					TEXT("Unity imports %s as a %s cut from its flipbook columns and rows; Unreal imports the whole image as a 2D texture."),
					*Entry.UnityPath,
					TextureShape == static_cast<int32>(lilToon::UnityTextureImport::EUnityTextureImporterShape::Texture3D)
						? TEXT("3D texture")
						: TEXT("2D array texture")),
				Entry.UnityGuid,
				Entry.UnityPath);
		}
		const FUnityCubeTextureDecision CubeDecision = ResolveUnityCubeTextureImport(Entry, ImporterSettings);
		if (CubeDecision.Import == EUnityCubeTextureImport::Unsupported)
		{
			Context.TextureCubeIssuesByGuid.Add(Entry.UnityGuid, CubeDecision.Issue);
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("UnsupportedUnityCubeTexture"), CubeDecision.Issue, Entry.UnityGuid, Entry.UnityPath);
		}
		else if (CubeDecision.Import != EUnityCubeTextureImport::None &&
			ImporterSettings.bHasCubemapConvolution && ImporterSettings.CubemapConvolution != 0)
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("UnityCubemapConvolutionNotApplied"),
				FString::Printf(
					TEXT("Unity convolves the mips of Cube texture %s (cubemapConvolution %d); the UTextureCube keeps plain downsampled mips, so blurred reflections differ."),
					*Entry.UnityPath,
					ImporterSettings.CubemapConvolution),
				Entry.UnityGuid,
				Entry.UnityPath);
		}
		if (CubeDecision.Import == EUnityCubeTextureImport::LongLatDecoded)
		{
			DecodedCubeEntries.Add(&Entry);
			continue;
		}

		UAssetImportTask* Task = NewObject<UAssetImportTask>();
		Task->Filename = Entry.AssetTempFilename;
		Task->DestinationPath = Context.DestinationRoot / MakeUnitySourceSubPath(Context, Entry, TEXT("Textures"));
		if (!ConfigureUnityAssetImportTaskDestination(Context, Task, FPaths::GetBaseFilename(Entry.UnityPath)))
		{
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Critical, TEXT("MissingImportDestinationPlan"), FString::Printf(TEXT("Missing preflight destination for texture %s."), *Entry.UnityPath), Entry.UnityGuid, Entry.UnityPath);
			continue;
		}
		if (CubeDecision.Import == EUnityCubeTextureImport::LongLatHDR)
		{
			Task->Factory = CubeTextureFactory.Get();
		}
		Task->bAutomated = true;
		Task->bSave = false;
		Tasks.Add(Task);
		TaskOwners.Emplace(Task);
	}

	const int32 ImportCount = Tasks.Num() + DecodedCubeEntries.Num();
	if (ImportCount == 0)
	{
		return EnterProgress(WorkBudget, NSLOCTEXT("lilToonUE", "UnityPackageImportNoTextures", "No textures to import"));
	}
	if (Tasks.Num() > 0 && !ConfigureUnityTextureImportTasks(Tasks, TextureFactory.Get()))
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Critical,
			TEXT("TextureImportFactoryConfigurationFailed"),
			TEXT("Failed to configure the texture import factory."));
		return false;
	}

	FAssetToolsModule& AssetToolsModule = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools"));
	TMap<FString, TSet<FString>> TextureUsages;
	GatherTextureUsage(Context, TextureUsages);
	TArray<FImportedTextureToFinalize> TexturesToFinalize;
	TexturesToFinalize.Reserve(ImportCount);
	TSet<UTexture*> SeenImportedTextures;
	TArray<UTexture*> ImportedTexturesToFinish;
	ImportedTexturesToFinish.Reserve(ImportCount);
	auto RegisterImportedObject = [
		&Context,
		&TexturesToFinalize,
		&SeenImportedTextures,
		&ImportedTexturesToFinish](const FUnityPackageFileEntry* SourceEntry, UObject* Object)
	{
		UTexture2D* Texture = Cast<UTexture2D>(Object);
		UTextureCube* TextureCube = Cast<UTextureCube>(Object);
		if (!Texture && !TextureCube)
		{
			return;
		}
		AddTextureToCompilationBatch(Cast<UTexture>(Object), SeenImportedTextures, ImportedTexturesToFinish);
		TexturesToFinalize.Add({ Cast<UTexture>(Object), SourceEntry });

		ClearGeneratedAssetImportSourceFiles(Object);
		Context.ImportedAssetsByGuid.Add(SourceEntry->UnityGuid, Object);
		if (Texture)
		{
			Context.TexturesByGuid.Add(SourceEntry->UnityGuid, Texture);
		}
		if (TextureCube)
		{
			Context.TextureCubesByGuid.Add(SourceEntry->UnityGuid, TextureCube);
		}
		AddGeneratedAsset(Context, TextureCube ? TEXT("TextureCube") : TEXT("Texture"), SourceEntry->UnityGuid, SourceEntry->UnityPath, Object);
		// The main object of a Unity texture: Texture2D (fileID 2800000), or Cubemap (8900000) for a Cube shape.
		AddGuidMapping(
			Context, SourceEntry->UnityGuid, SourceEntry->UnityPath, SourceEntry->AssetHash, Object,
			TextureCube ? 8900000 : 2800000, TextureCube ? TEXT("TextureCube") : TEXT("Texture"));
	};
	auto RegisterCompletedTask = [&Context, &RegisterImportedObject](UAssetImportTask* Task)
	{
		if (!Task)
		{
			return;
		}
		const FUnityPackageFileEntry* SourceEntry = FindSourceEntryForImportTask(Context, Task);
		if (!SourceEntry)
		{
			return;
		}

		TArray<UObject*> ImportedObjects = Task->GetObjects();
		if (ImportedObjects.Num() == 0)
		{
			const FString PackagePath = Task->DestinationPath / Task->DestinationName;
			const FString ObjectPath = PackagePath + TEXT(".") + Task->DestinationName;
			if (UObject* ImportedObject = StaticLoadObject(UObject::StaticClass(), nullptr, *ObjectPath))
			{
				ImportedObjects.Add(ImportedObject);
			}
		}

		for (UObject* Object : ImportedObjects)
		{
			RegisterImportedObject(SourceEntry, Object);
		}
	};

	const float ImportWorkBudget = WorkBudget * 0.85f;
	const float FinalizeWorkBudget = FMath::Max(WorkBudget - ImportWorkBudget, 0.0f);
	constexpr int32 MaxTextureTasksPerBatch = 32;
	bool bCancelRequestedDuringImport = false;
	TOptional<FUnityImportStepTimer> ImportTimer(InPlace, TEXT("Textures.Import"));
	for (int32 BatchStart = 0; BatchStart < Tasks.Num(); BatchStart += MaxTextureTasksPerBatch)
	{
		const int32 BatchCount = FMath::Min(MaxTextureTasksPerBatch, Tasks.Num() - BatchStart);
		const float BatchWorkBudget =
			ImportWorkBudget * static_cast<float>(BatchCount) / static_cast<float>(ImportCount);
		if (!EnterProgress(
			BatchWorkBudget,
			FText::Format(
				NSLOCTEXT("lilToonUE", "UnityPackageImportTexturesBatch", "Importing textures {0}-{1} of {2}"),
				FText::AsNumber(BatchStart + 1),
				FText::AsNumber(BatchStart + BatchCount),
				FText::AsNumber(ImportCount))))
		{
			bCancelRequestedDuringImport = true;
			break;
		}

		TArray<UAssetImportTask*> BatchTasks;
		BatchTasks.Append(Tasks.GetData() + BatchStart, BatchCount);
		AssetToolsModule.Get().ImportAssetTasks(BatchTasks);
		// Register each completed batch before exposing the next cancellation
		// point. If the user cancels there, rollback can still find every created
		// asset and the finalization path below owns every outstanding compile.
		for (UAssetImportTask* CompletedTask : BatchTasks)
		{
			RegisterCompletedTask(CompletedTask);
		}
	}
	for (int32 CubeIndex = 0; CubeIndex < DecodedCubeEntries.Num() && !bCancelRequestedDuringImport; ++CubeIndex)
	{
		const FUnityPackageFileEntry& Entry = *DecodedCubeEntries[CubeIndex];
		if (!EnterProgress(
			ImportWorkBudget / static_cast<float>(ImportCount),
			FText::Format(
				NSLOCTEXT("lilToonUE", "UnityPackageImportDecodedCubeTexture", "Importing textures {0} of {1}: {2}"),
				FText::AsNumber(Tasks.Num() + CubeIndex + 1),
				FText::AsNumber(ImportCount),
				FText::FromString(Entry.UnityPath))))
		{
			bCancelRequestedDuringImport = true;
			break;
		}

		FString Error;
		if (UTextureCube* TextureCube = ImportDecodedLongLatTextureCube(Context, Entry, *CubeTextureFactory, Error))
		{
			RegisterImportedObject(&Entry, TextureCube);
		}
		else
		{
			Context.TextureCubeIssuesByGuid.Add(Entry.UnityGuid, Error);
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("UnityCubeTextureImportFailed"), Error, Entry.UnityGuid, Entry.UnityPath);
		}
	}
	ImportTimer.Reset();

	if (TexturesToFinalize.Num() == 0)
	{
		const bool bContinue = EnterProgress(
			FinalizeWorkBudget,
			FText::Format(
				NSLOCTEXT("lilToonUE", "UnityPackageImportFinalizeNon2DTextureCompilation", "Finalizing imported texture compilation ({0} textures)"),
				FText::AsNumber(ImportedTexturesToFinish.Num())));
		FTextureCompilingManager::Get().FinishCompilation(ImportedTexturesToFinish);
		return bContinue && !bCancelRequestedDuringImport;
	}

	const float InitialCompileWork = FinalizeWorkBudget * 0.25f;
	const float FinalCompileWork = FinalizeWorkBudget * 0.25f;
	bool bCancelRequestedDuringFinalize = bCancelRequestedDuringImport || !EnterProgress(
		InitialCompileWork,
		FText::Format(
			NSLOCTEXT("lilToonUE", "UnityPackageImportFinalizeTextureCompilation", "Finalizing imported texture compilation ({0} textures)"),
			FText::AsNumber(ImportedTexturesToFinish.Num())));
	// UTextureFactory schedules builds asynchronously. Complete the source import
	// for every texture class, including HDR long-lat UTextureCube assets, before
	// applying Unity-specific settings to each texture.
	{
		FUnityImportStepTimer Timer(TEXT("Textures.WaitInitialBuild"));
		FTextureCompilingManager::Get().FinishCompilation(ImportedTexturesToFinish);
	}

	const float ApplySettingsWorkBudget = FMath::Max(
		FinalizeWorkBudget - InitialCompileWork - FinalCompileWork,
		0.0f);
	const float WorkPerTextureSetting = ApplySettingsWorkBudget / static_cast<float>(TexturesToFinalize.Num());
	TOptional<FUnityImportStepTimer> ApplySettingsTimer(InPlace, TEXT("Textures.ApplySettings"));
	for (int32 TextureIndex = 0; TextureIndex < TexturesToFinalize.Num(); ++TextureIndex)
	{
		const FImportedTextureToFinalize& TextureToFinalize = TexturesToFinalize[TextureIndex];
		const UTexture* Texture = TextureToFinalize.Texture;
		const FUnityPackageFileEntry* SourceEntry = TextureToFinalize.SourceEntry;
		const FString TextureLabel = SourceEntry ? SourceEntry->UnityPath : (Texture ? Texture->GetName() : FString());
		if (!EnterProgress(
				WorkPerTextureSetting,
				FText::Format(
					NSLOCTEXT("lilToonUE", "UnityPackageImportTextureSettingsItem", "Applying texture settings {0}/{1}: {2}"),
					FText::AsNumber(TextureIndex + 1),
					FText::AsNumber(TexturesToFinalize.Num()),
					FText::FromString(TextureLabel))))
		{
			bCancelRequestedDuringFinalize = true;
		}

		if (!TextureToFinalize.Texture || !TextureToFinalize.SourceEntry)
		{
			continue;
		}

		const TSet<FString>* Usages = TextureUsages.Find(TextureToFinalize.SourceEntry->UnityGuid);
		FUnityTextureImportAdjustment TextureAdjustment;
		ApplyUnityTextureImportSettings(
			TextureToFinalize.Texture,
			*TextureToFinalize.SourceEntry,
			&TextureAdjustment);
		for (const lilToon::UnityTextureImport::FDecisionDiagnostic& Diagnostic : TextureAdjustment.Diagnostics)
		{
			AddDiagnostic(
				Context,
				Diagnostic.Severity == lilToon::UnityTextureImport::EDecisionSeverity::Info
					? ElilToonUnityPackageDiagnosticSeverity::Info
					: ElilToonUnityPackageDiagnosticSeverity::Warning,
				Diagnostic.Code,
				Diagnostic.Message,
				TextureToFinalize.SourceEntry->UnityGuid,
				TextureToFinalize.SourceEntry->UnityPath);
		}
		AddTextureSummary(Context, *TextureToFinalize.SourceEntry, Usages, TextureToFinalize.Texture, &TextureAdjustment);
		ClearGeneratedAssetImportSourceFiles(TextureToFinalize.Texture);
	}
	ApplySettingsTimer.Reset();
	// ApplyUnityTextureImportSettings() calls PostEditChange(), which schedules a
	// new build after changing source format/compression/sRGB. Do one final batch
	// wait so downstream material generation, saving, and screenshots never see
	// placeholders and the reported import duration includes all texture work.
	if (!EnterProgress(
		FinalCompileWork,
		FText::Format(
			NSLOCTEXT("lilToonUE", "UnityPackageImportCompleteTextureCompilation", "Completing texture settings compilation ({0} textures)"),
			FText::AsNumber(ImportedTexturesToFinish.Num()))))
	{
		bCancelRequestedDuringFinalize = true;
	}
	FUnityImportStepTimer FinalBuildTimer(TEXT("Textures.WaitFinalBuild"));
	FTextureCompilingManager::Get().FinishCompilation(ImportedTexturesToFinish);
	return !bCancelRequestedDuringFinalize;
}
