#pragma once

#include "CoreMinimal.h"
#include "UnityPackageImportContext.h"

inline constexpr int64 MaxUnityPackageInflatedBytes = 1536ll * 1024ll * 1024ll;

/** Hard limits applied before allocating or copying archive-controlled sizes. */
struct FUnityPackageArchiveLimits
{
	int64 MaxCompressedBytes = MaxUnityPackageInflatedBytes;
	int64 MaxInflatedBytes = MaxUnityPackageInflatedBytes;
	int64 MaxEntryBytes = 768ll * 1024ll * 1024ll;
	int64 MaxTotalPayloadBytes = MaxUnityPackageInflatedBytes;
	int64 MaxMetadataBytes = 64ll * 1024ll * 1024ll;
	int32 MaxEntries = 250000;
	int32 MaxLongNameBytes = 64 * 1024;
};

const FUnityPackageArchiveLimits& GetDefaultUnityPackageArchiveLimits();

FString HashBytes(const TArray<uint8>& Bytes);
FString BytesToString(const TArray<uint8>& Bytes);
FString ReadTarString(const uint8* Data, int32 MaxLen);
bool TryReadTarNumber(const uint8* Data, int32 MaxLen, bool bAllowBase256, int64& OutValue);
bool IsSafeUnityPackagePath(const FString& Path);
FString MakeUnityPackageImportTempBase();
FString MakeUnityPackageImportTempWorkRoot(const FString& PackageHash);
bool DeleteUnityPackageImportTempWorkRoot(const FString& WorkRoot);
bool InflateUnityPackage(
	const FString& Filename,
	TArray<uint8>& OutTarBytes,
	FString& OutHash,
	FString& OutError,
	const FUnityPackageArchiveLimits& Limits = GetDefaultUnityPackageArchiveLimits());
bool ParseUnityPackageTar(
	FlilToonUnityPackageImportContext& Context,
	const TArray<uint8>& TarBytes,
	FlilToonImportProgress EnterProgress,
	float WorkBudget,
	const FUnityPackageArchiveLimits& Limits = GetDefaultUnityPackageArchiveLimits());
FString MakeSafeExtractRelativePath(const FUnityPackageFileEntry& Entry);
bool ExtractAssetsToTemp(
	FlilToonUnityPackageImportContext& Context,
	FlilToonImportProgress EnterProgress,
	float WorkBudget);
