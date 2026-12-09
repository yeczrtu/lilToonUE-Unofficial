#include "UnityPackageArchiveReader.h"

#include "UnityPackageDiagnostics.h"
#include "UnityPackagePathResolver.h"
#include "UnityTextureAssetImporter.h"
#include "HAL/PlatformProcess.h"
#include "IO/IoHash.h"
#include "Misc/Compression.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LoglilToonUnityPackageArchiveReader, Log, All);

namespace
{
bool IsZeroBlock(const uint8* Data, int32 NumBytes)
{
	for (int32 Index = 0; Index < NumBytes; ++Index)
	{
		if (Data[Index] != 0)
		{
			return false;
		}
	}
	return true;
}

bool TryRoundTarPayloadSize(int64 Size, int64& OutPaddedSize)
{
	if (Size < 0 || Size > MAX_int64 - 511)
	{
		return false;
	}
	OutPaddedSize = ((Size + 511) / 512) * 512;
	return OutPaddedSize >= Size;
}

uint64 ComputeTarHeaderChecksum(const uint8* Header)
{
	uint64 Sum = 0;
	for (int32 Index = 0; Index < 512; ++Index)
	{
		Sum += Index >= 148 && Index < 156 ? static_cast<uint8>(' ') : Header[Index];
	}
	return Sum;
}

FString TarPayloadToString(const uint8* Data, int64 Size)
{
	FString Text;
	if (Size > 0 && Size <= MAX_int32)
	{
		FFileHelper::BufferToString(Text, Data, static_cast<int32>(Size));
	}
	return Text.TrimStartAndEnd();
}

bool FailTar(
	FlilToonUnityPackageImportContext& Context,
	const TCHAR* Code,
	const FString& Message)
{
	AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Critical, Code, Message);
	UE_LOG(LoglilToonUnityPackageArchiveReader, Warning, TEXT("%s: %s"), Code, *Message);
	return false;
}

bool IsStrictUnityGuid(const FString& Guid)
{
	if (Guid.Len() != 32)
	{
		return false;
	}
	for (const TCHAR Character : Guid)
	{
		if (!FChar::IsHexDigit(Character))
		{
			return false;
		}
	}
	return true;
}
}

const FUnityPackageArchiveLimits& GetDefaultUnityPackageArchiveLimits()
{
	static const FUnityPackageArchiveLimits Limits;
	return Limits;
}

FString HashBytes(const TArray<uint8>& Bytes)
{
	return Bytes.Num() > 0
		? TEXT("blake3-160:") + LexToString(FIoHash::HashBuffer(Bytes.GetData(), static_cast<uint64>(Bytes.Num())))
		: FString();
}

FString BytesToString(const TArray<uint8>& Bytes)
{
	FString Text;
	if (Bytes.Num() > 0)
	{
		FFileHelper::BufferToString(Text, Bytes.GetData(), Bytes.Num());
	}
	Text.TrimStartAndEndInline();
	return Text;
}

FString ReadTarString(const uint8* Data, int32 MaxLen)
{
	int32 Len = 0;
	while (Len < MaxLen && Data[Len] != 0)
	{
		++Len;
	}
	if (Len <= 0)
	{
		return FString();
	}

	FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Data), Len);
	return FString(Converted.Length(), Converted.Get());
}

bool TryReadTarNumber(const uint8* Data, int32 MaxLen, bool bAllowBase256, int64& OutValue)
{
	OutValue = 0;
	if (!Data || MaxLen <= 0)
	{
		return false;
	}

	// GNU/POSIX base-256 extension. Negative values are intentionally rejected:
	// no archive-controlled offset or size used by this importer may be negative.
	if ((Data[0] & 0x80u) != 0)
	{
		if (!bAllowBase256 || (Data[0] & 0x40u) != 0)
		{
			return false;
		}

		uint64 Value = Data[0] & 0x3fu;
		for (int32 Index = 1; Index < MaxLen; ++Index)
		{
			if (Value > (static_cast<uint64>(MAX_int64) - Data[Index]) / 256u)
			{
				return false;
			}
			Value = Value * 256u + Data[Index];
		}
		OutValue = static_cast<int64>(Value);
		return true;
	}

	int32 Index = 0;
	while (Index < MaxLen && Data[Index] == ' ')
	{
		++Index;
	}

	bool bReadDigit = false;
	int64 Value = 0;
	for (; Index < MaxLen; ++Index)
	{
		const uint8 C = Data[Index];
		if (C >= '0' && C <= '7')
		{
			const int64 Digit = C - '0';
			if (Value > (MAX_int64 - Digit) / 8)
			{
				return false;
			}
			Value = Value * 8 + Digit;
			bReadDigit = true;
			continue;
		}

		if (C != 0 && C != ' ')
		{
			return false;
		}

		for (++Index; Index < MaxLen; ++Index)
		{
			if (Data[Index] != 0 && Data[Index] != ' ')
			{
				return false;
			}
		}
		break;
	}

	if (!bReadDigit)
	{
		return false;
	}
	OutValue = Value;
	return true;
}

bool IsSafeUnityPackagePath(const FString& Path)
{
	if (Path.IsEmpty() || FPaths::IsRelative(Path) == false || Path.Contains(TEXT(":")) || Path.Contains(TEXT("\\")))
	{
		return false;
	}

	TArray<FString> Parts;
	Path.ParseIntoArray(Parts, TEXT("/"), false);
	for (const FString& Part : Parts)
	{
		if (Part.IsEmpty() || Part == TEXT(".") || Part == TEXT(".."))
		{
			return false;
		}
	}
	return true;
}

FString MakeUnityPackageImportTempBase()
{
	FString TempBase = FPlatformProcess::UserTempDir();
	FPaths::NormalizeDirectoryName(TempBase);
	return TempBase / TEXT("lilToonUE/UnityPackageImport");
}

FString MakeUnityPackageImportTempWorkRoot(const FString& PackageHash)
{
	const FString HashPart = PackageHash.IsEmpty() ? TEXT("package") : MakeSafeObjectName(PackageHash);
	return MakeUnityPackageImportTempBase() / (HashPart + TEXT("_") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
}

bool DeleteUnityPackageImportTempWorkRoot(const FString& WorkRoot)
{
	if (WorkRoot.IsEmpty())
	{
		return true;
	}

	const FString TempBase = MakeUnityPackageImportTempBase();
	if (!FPaths::IsUnderDirectory(WorkRoot, TempBase))
	{
		UE_LOG(LoglilToonUnityPackageArchiveReader, Warning, TEXT("Skipped unitypackage temp cleanup because the work directory was outside the importer temp root."));
		return false;
	}

	IFileManager& FileManager = IFileManager::Get();
	if (!FileManager.DirectoryExists(*WorkRoot))
	{
		return true;
	}

	if (!FileManager.DeleteDirectory(*WorkRoot, false, true))
	{
		UE_LOG(LoglilToonUnityPackageArchiveReader, Warning, TEXT("Failed to remove unitypackage temp extraction directory."));
		return false;
	}
	return true;
}

bool InflateUnityPackage(
	const FString& Filename,
	TArray<uint8>& OutTarBytes,
	FString& OutHash,
	FString& OutError,
	const FUnityPackageArchiveLimits& Limits)
{
	OutTarBytes.Reset();
	OutHash.Reset();
	OutError.Reset();

	if (Limits.MaxCompressedBytes <= 0 ||
		Limits.MaxInflatedBytes <= 0 ||
		Limits.MaxCompressedBytes > MAX_int32 ||
		Limits.MaxInflatedBytes > MAX_int32)
	{
		OutError = TEXT("Invalid unitypackage archive limits.");
		return false;
	}

	const int64 PackageFileSize = IFileManager::Get().FileSize(*Filename);
	if (PackageFileSize < 0)
	{
		OutError = TEXT("unitypackage could not be opened.");
		return false;
	}
	if (PackageFileSize == 0)
	{
		OutError = TEXT("unitypackage is empty.");
		return false;
	}
	if (PackageFileSize > Limits.MaxCompressedBytes || PackageFileSize > MAX_int32)
	{
		OutError = FString::Printf(
			TEXT("unitypackage exceeds the compressed-size limit (%lld > %lld bytes)."),
			PackageFileSize,
			Limits.MaxCompressedBytes);
		return false;
	}

	TArray<uint8> PackageBytes;
	if (!FFileHelper::LoadFileToArray(PackageBytes, *Filename))
	{
		OutError = TEXT("unitypackage を読み込めませんでした。");
		return false;
	}
	if (PackageBytes.Num() > Limits.MaxCompressedBytes)
	{
		OutError = TEXT("unitypackage changed while it was being read and now exceeds the compressed-size limit.");
		return false;
	}

	OutHash = HashBytes(PackageBytes);
	const bool bLooksLikeGzip = PackageBytes.Num() >= 4 && PackageBytes[0] == 0x1f && PackageBytes[1] == 0x8b;
	if (!bLooksLikeGzip)
	{
		if (PackageBytes.Num() > Limits.MaxInflatedBytes)
		{
			OutError = FString::Printf(
				TEXT("Uncompressed unitypackage exceeds the archive-size limit (%d > %lld bytes)."),
				PackageBytes.Num(),
				Limits.MaxInflatedBytes);
			return false;
		}
		OutTarBytes = MoveTemp(PackageBytes);
		return true;
	}

	if (PackageBytes.Num() < 18)
	{
		OutError = TEXT("gzip ヘッダが短すぎます。");
		return false;
	}

	const int32 SizeOffset = PackageBytes.Num() - 4;
	const uint32 InflatedSize32 =
		static_cast<uint32>(PackageBytes[SizeOffset]) |
		(static_cast<uint32>(PackageBytes[SizeOffset + 1]) << 8) |
		(static_cast<uint32>(PackageBytes[SizeOffset + 2]) << 16) |
		(static_cast<uint32>(PackageBytes[SizeOffset + 3]) << 24);

	if (InflatedSize32 == 0 || InflatedSize32 > static_cast<uint64>(Limits.MaxInflatedBytes) || InflatedSize32 > MAX_int32)
	{
		OutError = FString::Printf(TEXT("MVP の gzip 展開上限を超えています。展開後サイズ: %u bytes"), InflatedSize32);
		return false;
	}

	OutTarBytes.SetNumUninitialized(static_cast<int32>(InflatedSize32));
	if (!FCompression::UncompressMemory(NAME_Gzip, OutTarBytes.GetData(), OutTarBytes.Num(), PackageBytes.GetData(), PackageBytes.Num()))
	{
		OutError = TEXT("gzip の展開に失敗しました。");
		OutTarBytes.Reset();
		return false;
	}

	return true;
}

bool ParseUnityPackageTar(
	FlilToonUnityPackageImportContext& Context,
	const TArray<uint8>& TarBytes,
	FlilToonImportProgress EnterProgress,
	float WorkBudget,
	const FUnityPackageArchiveLimits& Limits)
{
	Context.Entries.Reset();
	Context.EntriesByGuid.Reset();
	if (Limits.MaxInflatedBytes <= 0 || Limits.MaxEntryBytes < 0 ||
		Limits.MaxTotalPayloadBytes < 0 || Limits.MaxMetadataBytes < 0 ||
		Limits.MaxEntries <= 0 || Limits.MaxLongNameBytes <= 0)
	{
		return FailTar(Context, TEXT("TarInvalidLimits"), TEXT("Invalid unitypackage tar limits."));
	}
	if (TarBytes.Num() <= 0)
	{
		return FailTar(Context, TEXT("TarEmpty"), TEXT("unitypackage tar is empty."));
	}
	if (TarBytes.Num() > Limits.MaxInflatedBytes)
	{
		return FailTar(
			Context,
			TEXT("TarSizeLimitExceeded"),
			FString::Printf(TEXT("unitypackage tar exceeds the archive-size limit (%d > %lld bytes)."), TarBytes.Num(), Limits.MaxInflatedBytes));
	}

	TMap<FString, FUnityPackageFileEntry> EntryMap;
	TSet<FString> SeenTarPaths;
	FString PendingLongName;
	int64 Offset = 0;
	int64 TotalPayloadBytes = 0;
	int32 HeaderCount = 0;
	int32 ParsedFiles = 0;
	float ProgressSpent = 0.0f;
	const auto TickProgress = [&EnterProgress, WorkBudget, &ProgressSpent, &HeaderCount, &ParsedFiles](bool bForce)
	{
		if (WorkBudget <= 0.0f)
		{
			return true;
		}
		if (!bForce && (HeaderCount % 64) != 0)
		{
			return true;
		}

		const float Step = bForce
			? FMath::Max(WorkBudget - ProgressSpent, 0.0f)
			: FMath::Min(WorkBudget * 0.04f, FMath::Max(WorkBudget - ProgressSpent, 0.0f));
		if (Step <= 0.0f)
		{
			return true;
		}
		ProgressSpent += Step;
		return EnterProgress(
			Step,
			FText::Format(
				NSLOCTEXT("lilToonUE", "UnityPackageImportParseTarProgress", "Parsing unitypackage manifest ({0} files)"),
				FText::AsNumber(ParsedFiles)));
	};

	bool bSawTerminator = false;
	while (Offset <= static_cast<int64>(TarBytes.Num()) - 512)
	{
		const uint8* Header = TarBytes.GetData() + Offset;
		if (IsZeroBlock(Header, 512))
		{
			bSawTerminator = true;
			for (int64 TrailingOffset = Offset; TrailingOffset < TarBytes.Num(); ++TrailingOffset)
			{
				if (TarBytes[TrailingOffset] != 0)
				{
					return FailTar(Context, TEXT("TarTrailingData"), TEXT("unitypackage tar contains non-zero data after its terminator."));
				}
			}
			break;
		}

		++HeaderCount;
		if (HeaderCount > Limits.MaxEntries)
		{
			return FailTar(Context, TEXT("TarEntryCountLimitExceeded"), TEXT("unitypackage tar contains too many entries."));
		}

		int64 StoredChecksum = 0;
		if (!TryReadTarNumber(Header + 148, 8, false, StoredChecksum) ||
			static_cast<uint64>(StoredChecksum) != ComputeTarHeaderChecksum(Header))
		{
			return FailTar(Context, TEXT("TarChecksumInvalid"), TEXT("unitypackage tar contains a header with an invalid checksum."));
		}

		int64 Size = 0;
		if (!TryReadTarNumber(Header + 124, 12, true, Size))
		{
			return FailTar(Context, TEXT("TarSizeInvalid"), TEXT("unitypackage tar contains an invalid or overflowing size field."));
		}
		if (Size > Limits.MaxEntryBytes)
		{
			return FailTar(
				Context,
				TEXT("TarEntrySizeLimitExceeded"),
				FString::Printf(TEXT("unitypackage tar entry exceeds the per-entry limit (%lld > %lld bytes)."), Size, Limits.MaxEntryBytes));
		}
		if (Size > Limits.MaxTotalPayloadBytes || TotalPayloadBytes > Limits.MaxTotalPayloadBytes - Size)
		{
			return FailTar(Context, TEXT("TarTotalSizeLimitExceeded"), TEXT("unitypackage tar payloads exceed the cumulative-size limit."));
		}
		TotalPayloadBytes += Size;

		const TCHAR TypeFlag = static_cast<TCHAR>(Header[156]);
		const int64 DataOffset = Offset + 512;
		int64 PaddedSize = 0;
		if (!TryRoundTarPayloadSize(Size, PaddedSize) ||
			DataOffset > TarBytes.Num() ||
			PaddedSize > static_cast<int64>(TarBytes.Num()) - DataOffset)
		{
			return FailTar(Context, TEXT("TarTruncated"), TEXT("unitypackage tar is truncated."));
		}

		if (TypeFlag == TEXT('L'))
		{
			if (!PendingLongName.IsEmpty() || Size <= 0 || Size > Limits.MaxLongNameBytes)
			{
				return FailTar(Context, TEXT("TarLongNameInvalid"), TEXT("unitypackage tar contains an invalid GNU long-name record."));
			}
			PendingLongName = TarPayloadToString(TarBytes.GetData() + DataOffset, Size);
			if (!IsSafeUnityPackagePath(PendingLongName))
			{
				return FailTar(Context, TEXT("UnsafeTarEntry"), TEXT("unitypackage tar contains an unsafe GNU long-name path."));
			}
		}
		else if (TypeFlag == 0 || TypeFlag == TEXT('0') || TypeFlag == TEXT('5'))
		{
			FString Name;
			if (!PendingLongName.IsEmpty())
			{
				Name = MoveTemp(PendingLongName);
				PendingLongName.Reset();
			}
			else
			{
				Name = ReadTarString(Header, 100);
				const FString Prefix = ReadTarString(Header + 345, 155);
				if (!Prefix.IsEmpty())
				{
					Name = Prefix + TEXT("/") + Name;
				}
			}

			FString SafetyPath = Name;
			if (TypeFlag == TEXT('5'))
			{
				SafetyPath.RemoveFromEnd(TEXT("/"));
			}
			if (!IsSafeUnityPackagePath(SafetyPath))
			{
				return FailTar(Context, TEXT("UnsafeTarEntry"), FString::Printf(TEXT("unitypackage tar contains an unsafe entry path: %s"), *Name));
			}

			if (TypeFlag != TEXT('5'))
			{
				const FString CollisionKey = Name.ToLower();
				if (SeenTarPaths.Contains(CollisionKey))
				{
					return FailTar(Context, TEXT("TarDuplicateEntry"), FString::Printf(TEXT("unitypackage tar contains a duplicate entry: %s"), *Name));
				}
				SeenTarPaths.Add(CollisionKey);

				TArray<FString> Parts;
				Name.ParseIntoArray(Parts, TEXT("/"), true);
				if (Parts.Num() >= 2)
				{
					++ParsedFiles;
					FUnityPackageFileEntry& Entry = EntryMap.FindOrAdd(Parts[0]);
					Entry.EntryId = Parts[0];
					const FString Leaf = Parts.Last();
					if (Leaf == TEXT("pathname"))
					{
						if (Entry.bHasPathname || Size > Limits.MaxLongNameBytes)
						{
							return FailTar(Context, TEXT("TarPathnameInvalid"), TEXT("unitypackage tar contains a duplicate or oversized pathname record."));
						}
						Entry.UnityPath = TarPayloadToString(TarBytes.GetData() + DataOffset, Size);
						if (!IsSafeUnityPackagePath(Entry.UnityPath))
						{
							return FailTar(Context, TEXT("UnsafeUnityPath"), FString::Printf(TEXT("unitypackage pathname is unsafe: %s"), *Entry.UnityPath));
						}
						Entry.Extension = FPaths::GetExtension(Entry.UnityPath).ToLower();
						Entry.bHasPathname = true;
					}
					else if (Leaf == TEXT("asset.meta"))
					{
						if (Entry.bHasMeta || Size > Limits.MaxMetadataBytes)
						{
							return FailTar(Context, TEXT("TarMetadataInvalid"), TEXT("unitypackage tar contains a duplicate or oversized metadata record."));
						}
						Entry.MetaText = TarPayloadToString(TarBytes.GetData() + DataOffset, Size);
						Entry.bHasMeta = true;
					}
					else if (Leaf == TEXT("asset"))
					{
						if (Entry.bHasAsset || Size > MAX_int32)
						{
							return FailTar(Context, TEXT("TarAssetInvalid"), TEXT("unitypackage tar contains a duplicate or oversized asset record."));
						}
						Entry.AssetBytes.SetNumUninitialized(static_cast<int32>(Size));
						if (Size > 0)
						{
							FMemory::Memcpy(Entry.AssetBytes.GetData(), TarBytes.GetData() + DataOffset, static_cast<SIZE_T>(Size));
						}
						Entry.AssetHash = HashBytes(Entry.AssetBytes);
						Entry.bHasAsset = true;
					}
				}
			}
		}
		else
		{
			const FString TypeDescription = Header[156] == 0 ? TEXT("NUL") : FString::Chr(TypeFlag);
			return FailTar(
				Context,
				TEXT("TarEntryTypeRejected"),
				FString::Printf(TEXT("unitypackage tar entry type '%s' is not permitted (links, devices, and extension records are rejected)."), *TypeDescription));
		}

		Offset = DataOffset + PaddedSize;
		if (!TickProgress(false))
		{
			return false;
		}
	}

	if (!bSawTerminator)
	{
		return FailTar(Context, TEXT("TarMissingTerminator"), TEXT("unitypackage tar has no zero-block terminator."));
	}
	if (!PendingLongName.IsEmpty())
	{
		return FailTar(Context, TEXT("TarLongNameDangling"), TEXT("unitypackage tar ends with a dangling GNU long-name record."));
	}

	TMap<FString, FString> EntryIdByUnityPath;
	TMap<FString, FString> EntryIdByGuid;
	Context.Entries.Reserve(EntryMap.Num());
	for (TPair<FString, FUnityPackageFileEntry>& Pair : EntryMap)
	{
		FUnityPackageFileEntry& Entry = Pair.Value;
		const bool bHasGuidLine = Entry.MetaText.Split(TEXT("guid:"), nullptr, &Entry.UnityGuid);
		if (bHasGuidLine)
		{
			Entry.UnityGuid = Entry.UnityGuid.TrimStart();
			int32 NewlineIndex = INDEX_NONE;
			if (Entry.UnityGuid.FindChar(TEXT('\n'), NewlineIndex))
			{
				Entry.UnityGuid.LeftInline(NewlineIndex);
			}
			Entry.UnityGuid = Entry.UnityGuid.TrimStartAndEnd().ToLower();
		}
		if (Entry.bHasMeta && (!bHasGuidLine || !IsStrictUnityGuid(Entry.UnityGuid)))
		{
			return FailTar(
				Context,
				TEXT("UnityGuidInvalid"),
				FString::Printf(TEXT("unitypackage metadata contains a missing or invalid Unity GUID for entry %s."), *Entry.EntryId));
		}
		if (!Entry.bHasPathname)
		{
			return FailTar(
				Context,
				TEXT("UnityPathnameMissing"),
				FString::Printf(TEXT("unitypackage manifest entry %s has no pathname record."), *Entry.EntryId));
		}
		if (Entry.Extension.IsEmpty())
		{
			Entry.Extension = FPaths::GetExtension(Entry.UnityPath).ToLower();
		}

		if (!Entry.UnityPath.IsEmpty())
		{
			const FString PathKey = Entry.UnityPath.ToLower();
			if (const FString* ExistingEntryId = EntryIdByUnityPath.Find(PathKey))
			{
				return FailTar(
					Context,
					TEXT("UnityPathCollision"),
					FString::Printf(TEXT("Multiple unitypackage entries resolve to the same Unity path: %s and %s."), **ExistingEntryId, *Entry.EntryId));
			}
			EntryIdByUnityPath.Add(PathKey, Entry.EntryId);
		}
		if (!Entry.UnityGuid.IsEmpty())
		{
			if (const FString* ExistingEntryId = EntryIdByGuid.Find(Entry.UnityGuid))
			{
				return FailTar(
					Context,
					TEXT("UnityGuidCollision"),
					FString::Printf(TEXT("Multiple unitypackage entries contain the same Unity GUID: %s and %s."), **ExistingEntryId, *Entry.EntryId));
			}
			EntryIdByGuid.Add(Entry.UnityGuid, Entry.EntryId);
		}
		Context.Entries.Add(MoveTemp(Entry));
	}

	Context.Entries.Sort([](const FUnityPackageFileEntry& A, const FUnityPackageFileEntry& B)
	{
		const FString AKey = A.UnityPath.IsEmpty() ? A.EntryId : A.UnityPath;
		const FString BKey = B.UnityPath.IsEmpty() ? B.EntryId : B.UnityPath;
		const int32 PathCompare = AKey.Compare(BKey, ESearchCase::IgnoreCase);
		if (PathCompare != 0)
		{
			return PathCompare < 0;
		}
		return A.EntryId < B.EntryId;
	});

	for (FUnityPackageFileEntry& Entry : Context.Entries)
	{
		if (!Entry.UnityGuid.IsEmpty())
		{
			Context.EntriesByGuid.Add(Entry.UnityGuid, &Entry);
		}
	}
	return TickProgress(true);
}

FString MakeSafeExtractRelativePath(const FUnityPackageFileEntry& Entry)
{
	FString Path = Entry.UnityPath;
	if (Path.IsEmpty() || !IsSafeUnityPackagePath(Path))
	{
		Path = Entry.UnityGuid.IsEmpty() ? Entry.EntryId : Entry.UnityGuid;
		if (!Entry.Extension.IsEmpty())
		{
			Path += TEXT(".") + Entry.Extension;
		}
	}
	return Path;
}

bool IsUnityModelAssetExtension(const FString& Extension)
{
	return Extension == TEXT("fbx") ||
		Extension == TEXT("obj") ||
		Extension == TEXT("blend") ||
		Extension == TEXT("dae");
}

bool ShouldExtractAssetToTemp(const FUnityPackageFileEntry& Entry)
{
	return Entry.bHasAsset &&
		Entry.AssetBytes.Num() > 0 &&
		!Entry.UnityPath.IsEmpty() &&
		(IsTextureExtension(Entry.Extension) || IsUnityModelAssetExtension(Entry.Extension));
}

bool ExtractAssetsToTemp(
	FlilToonUnityPackageImportContext& Context,
	FlilToonImportProgress EnterProgress,
	float WorkBudget)
{
	IFileManager& FileManager = IFileManager::Get();
	FileManager.MakeDirectory(*Context.WorkRoot, true);

	int32 AssetCount = 0;
	for (const FUnityPackageFileEntry& Entry : Context.Entries)
	{
		if (ShouldExtractAssetToTemp(Entry))
		{
			++AssetCount;
		}
	}

	if (AssetCount == 0)
	{
		return EnterProgress(
			WorkBudget,
			NSLOCTEXT("lilToonUE", "UnityPackageImportNoExtractAssets", "No package assets to extract"));
	}

	const float WorkPerAsset = WorkBudget / static_cast<float>(AssetCount);
	int32 AssetIndex = 0;
	for (FUnityPackageFileEntry& Entry : Context.Entries)
	{
		if (!ShouldExtractAssetToTemp(Entry))
		{
			continue;
		}

		++AssetIndex;
		if (!EnterProgress(
				WorkPerAsset,
				FText::Format(
					NSLOCTEXT("lilToonUE", "UnityPackageImportExtractAssetProgress", "Extracting package asset {0}/{1}: {2}"),
					FText::AsNumber(AssetIndex),
					FText::AsNumber(AssetCount),
					FText::FromString(Entry.UnityPath))))
		{
			return false;
		}

		const FString ExtractedPath = Context.WorkRoot / TEXT("Extracted") / MakeSafeExtractRelativePath(Entry);
		FileManager.MakeDirectory(*FPaths::GetPath(ExtractedPath), true);
		if (FFileHelper::SaveArrayToFile(Entry.AssetBytes, *ExtractedPath))
		{
			Entry.AssetTempFilename = ExtractedPath;
			Entry.AssetBytes.Reset();
			Entry.AssetBytes.Shrink();
		}
		else
		{
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("ExtractFailed"), TEXT("asset の一時展開に失敗しました。"), Entry.UnityGuid, Entry.UnityPath);
		}
	}
	return true;
}
