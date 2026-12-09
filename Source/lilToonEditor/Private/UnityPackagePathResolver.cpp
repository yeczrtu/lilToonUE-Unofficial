#include "UnityPackagePathResolver.h"

#include "Misc/AssetRegistryInterface.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ObjectTools.h"
#include "PackageTools.h"

FString MakeSafeObjectName(const FString& InName)
{
	FString SafeName = ObjectTools::SanitizeObjectName(InName);
	// These names also name packages and folders, which reject a few more characters.
	ObjectTools::SanitizeInvalidCharsInline(SafeName, INVALID_LONGPACKAGE_CHARACTERS);
	SafeName.ReplaceInline(TEXT(" "), TEXT("_"));
	if (SafeName.IsEmpty())
	{
		SafeName = TEXT("Asset");
	}
	return SafeName;
}

FString NormalizeMaterialLookupKey(const FString& InName)
{
	FString SourceName = InName;
	SourceName.TrimStartAndEndInline();
	if (SourceName.IsEmpty())
	{
		return FString();
	}

	FString Key = MakeSafeObjectName(SourceName).ToLower();
	if (Key.StartsWith(TEXT("mi_")))
	{
		Key.RightChopInline(3);
	}
	Key.ReplaceInline(TEXT("-"), TEXT("_"));
	Key.ReplaceInline(TEXT("."), TEXT("_"));
	return Key;
}

namespace
{
// A name is taken when an object of that path is in memory (and is not one the asset
// registry hides, such as a transient or pending-kill object), or the package is on disk.
bool IsGeneratedPackageNameTaken(const FString& PackageName, const FString& AssetName)
{
	const FString ObjectPath = PackageName + TEXT(".") + AssetName;
	if (const UObject* Existing = FindObject<UObject>(nullptr, *ObjectPath))
	{
		if (!UE::AssetRegistry::FFiltering::ShouldSkipAsset(Existing))
		{
			return true;
		}
	}
	return FPackageName::DoesPackageExist(PackageName);
}
}

FString MakeUniqueGeneratedPackagePath(const FString& Root, const FString& SubPath, const FString& Prefix, const FString& Name)
{
	FString BasePackageName = Root / SubPath / (Prefix + MakeSafeObjectName(Name));
	BasePackageName.ReplaceInline(TEXT("//"), TEXT("/"));

	// The package and its asset share one name: <Name>, then <Name>_1, <Name>_2, ... until
	// one is free. Only existence is tested; gathering an in-memory asset's registry tags
	// (as FAssetData does) waits for a running AnimSequence compression.
	const FString ValidPackageName = UPackageTools::SanitizePackageName(BasePackageName);
	const FString PackagePath = FPackageName::GetLongPackagePath(ValidPackageName);
	const FString BaseAssetName = ObjectTools::SanitizeObjectName(FPackageName::GetLongPackageAssetName(ValidPackageName));

	for (int32 Attempt = 0;; ++Attempt)
	{
		const FString AssetName = Attempt == 0
			? BaseAssetName
			: FString::Printf(TEXT("%s_%d"), *BaseAssetName, Attempt);
		const FString PackageName = PackagePath / AssetName;
		if (!IsGeneratedPackageNameTaken(PackageName, AssetName))
		{
			return PackageName;
		}
	}
}

FString MakeLongPackagePath(const FString& Root, const FString& SubPath, const FString& Prefix, const FString& Name)
{
	return MakeUniqueGeneratedPackagePath(Root, SubPath, Prefix, Name);
}

FString MakeSafeUnityPackageSubPathFromDirectory(const FString& UnityDirectory, const FString& FallbackSubPath, bool bAllowEmpty)
{
	FString Directory = UnityDirectory;
	Directory.ReplaceInline(TEXT("\\"), TEXT("/"));
	Directory.TrimStartAndEndInline();

	TArray<FString> Parts;
	Directory.ParseIntoArray(Parts, TEXT("/"), true);

	TArray<FString> SafeParts;
	for (const FString& Part : Parts)
	{
		FString CleanPart = Part;
		CleanPart.TrimStartAndEndInline();
		if (CleanPart.Len() >= 2 &&
			((CleanPart.StartsWith(TEXT("\"")) && CleanPart.EndsWith(TEXT("\""))) ||
			 (CleanPart.StartsWith(TEXT("'")) && CleanPart.EndsWith(TEXT("'")))))
		{
			CleanPart = CleanPart.Mid(1, CleanPart.Len() - 2);
			CleanPart.TrimStartAndEndInline();
		}

		FString SafePart = MakeSafeObjectName(CleanPart);
		if (!SafePart.IsEmpty() && SafePart != TEXT(".") && SafePart != TEXT(".."))
		{
			SafeParts.Add(SafePart);
		}
	}

	if (SafeParts.Num() == 0)
	{
		return bAllowEmpty ? FString() : FallbackSubPath;
	}

	return FString::Join(SafeParts, TEXT("/"));
}

FString MakeUnitySourceSubPath(const FString& UnityPath, const FString& UnitySourceRoot, const FString& FallbackSubPath)
{
	FString Directory = FPaths::GetPath(UnityPath);
	Directory.ReplaceInline(TEXT("\\"), TEXT("/"));
	Directory.TrimStartAndEndInline();

	FString Root = UnitySourceRoot;
	Root.ReplaceInline(TEXT("\\"), TEXT("/"));
	Root.TrimStartAndEndInline();
	Root.RemoveFromEnd(TEXT("/"));

	bool bKnownSourceDirectory = !Directory.IsEmpty();
	if (!Root.IsEmpty())
	{
		if (Directory == Root)
		{
			Directory.Reset();
		}
		else if (Directory.StartsWith(Root + TEXT("/")))
		{
			Directory.RightChopInline(Root.Len() + 1);
		}
	}
	else if (Directory == TEXT("Assets"))
	{
		Directory.Reset();
	}
	else if (Directory.StartsWith(TEXT("Assets/")))
	{
		Directory.RightChopInline(7);
	}

	if (Directory == TEXT("Assets"))
	{
		Directory.Reset();
	}
	else if (Directory.StartsWith(TEXT("Assets/")))
	{
		Directory.RightChopInline(7);
	}

	return MakeSafeUnityPackageSubPathFromDirectory(Directory, FallbackSubPath, bKnownSourceDirectory);
}

FString MakeUnitySourceSubPath(const FlilToonUnityPackageImportContext& Context, const FString& UnityPath, const FString& FallbackSubPath)
{
	return MakeUnitySourceSubPath(UnityPath, Context.UnitySourceRoot, FallbackSubPath);
}

FString MakeUnitySourceSubPath(const FlilToonUnityPackageImportContext& Context, const FUnityPackageFileEntry& Entry, const FString& FallbackSubPath)
{
	return MakeUnitySourceSubPath(Context, Entry.UnityPath, FallbackSubPath);
}

FString GetPackageObjectName(const FString& LongPackageName)
{
	FString PackagePath;
	FString ObjectName;
	LongPackageName.Split(TEXT("/"), &PackagePath, &ObjectName, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	return ObjectName;
}

FString MakeDefaultDestinationRoot(const FString& /*Filename*/)
{
	return TEXT("/Game");
}

FString MakeUnitySourceRootSubPath(const FString& UnitySourceRoot)
{
	FString Root = UnitySourceRoot;
	Root.ReplaceInline(TEXT("\\"), TEXT("/"));
	Root.TrimStartAndEndInline();
	Root.RemoveFromEnd(TEXT("/"));
	if (Root == TEXT("Assets"))
	{
		Root.Reset();
	}
	else if (Root.StartsWith(TEXT("Assets/")))
	{
		Root.RightChopInline(7);
	}

	return MakeSafeUnityPackageSubPathFromDirectory(Root, FString(), true);
}

FString CombineDestinationRootWithUnitySourceRoot(
	const FString& ImportParentRoot,
	const FString& UnitySourceRoot,
	const FString& SourcePackagePath)
{
	FString Root = FPackageName::IsValidLongPackageName(ImportParentRoot) ? ImportParentRoot : FString(TEXT("/Game"));
	Root.ReplaceInline(TEXT("\\"), TEXT("/"));
	Root.RemoveFromEnd(TEXT("/"));

	const FString UnityRootSubPath = MakeUnitySourceRootSubPath(UnitySourceRoot);
	if (UnityRootSubPath.IsEmpty())
	{
		return Root;
	}

	TArray<FString> RootParts;
	FString RootRelative = Root;
	RootRelative.RemoveFromStart(TEXT("/Game"));
	RootRelative.RemoveFromStart(TEXT("/"));
	RootRelative.ParseIntoArray(RootParts, TEXT("/"), true);

	TArray<FString> UnityParts;
	UnityRootSubPath.ParseIntoArray(UnityParts, TEXT("/"), true);
	if (UnityParts.Num() == 0)
	{
		return Root;
	}

	const FString PackageRootPart = MakeSafeObjectName(FPaths::GetBaseFilename(SourcePackagePath));
	if (RootParts.Num() > 0 && !PackageRootPart.IsEmpty() && RootParts.Last().Equals(PackageRootPart, ESearchCase::IgnoreCase))
	{
		bool bPackageRootExistsInUnityRoot = false;
		for (const FString& UnityPart : UnityParts)
		{
			if (RootParts.Last().Equals(UnityPart, ESearchCase::IgnoreCase))
			{
				bPackageRootExistsInUnityRoot = true;
				break;
			}
		}

		if (!bPackageRootExistsInUnityRoot)
		{
			RootParts.Pop(EAllowShrinking::No);
			Root = TEXT("/Game");
			for (const FString& Part : RootParts)
			{
				Root /= Part;
			}
		}
	}

	int32 SharedCount = 0;
	const int32 MaxSharedCount = FMath::Min(RootParts.Num(), UnityParts.Num());
	for (int32 CandidateCount = MaxSharedCount; CandidateCount > 0; --CandidateCount)
	{
		bool bMatches = true;
		for (int32 Index = 0; Index < CandidateCount; ++Index)
		{
			if (!RootParts[RootParts.Num() - CandidateCount + Index].Equals(UnityParts[Index], ESearchCase::IgnoreCase))
			{
				bMatches = false;
				break;
			}
		}
		if (bMatches)
		{
			SharedCount = CandidateCount;
			break;
		}
	}

	if (SharedCount == 0 && RootParts.Num() > 0 && RootParts.Last().Equals(UnityParts.Last(), ESearchCase::IgnoreCase))
	{
		RootParts.Pop(EAllowShrinking::No);
		Root = TEXT("/Game");
		for (const FString& Part : RootParts)
		{
			Root /= Part;
		}
	}

	FString Combined = Root;
	for (int32 Index = SharedCount; Index < UnityParts.Num(); ++Index)
	{
		Combined /= UnityParts[Index];
	}
	Combined.ReplaceInline(TEXT("//"), TEXT("/"));
	return Combined;
}

bool IsUnityAvatarContentFolderName(const FString& FolderName)
{
	const FString Key = NormalizeMaterialLookupKey(FolderName);
	return Key == TEXT("animation") ||
		Key == TEXT("animations") ||
		Key == TEXT("animationclip") ||
		Key == TEXT("material") ||
		Key == TEXT("materials") ||
		Key == TEXT("texture") ||
		Key == TEXT("textures") ||
		Key == TEXT("prefab") ||
		Key == TEXT("prefabs") ||
		Key == TEXT("fbx") ||
		Key == TEXT("icon") ||
		Key == TEXT("icons") ||
		Key == TEXT("expression") ||
		Key == TEXT("expressions") ||
		Key == TEXT("vrc") ||
		Key == TEXT("controller") ||
		Key == TEXT("controllers") ||
		Key == TEXT("quest");
}

FString MakeUnitySourceRootCandidateFromEntry(const FUnityPackageFileEntry& Entry)
{
	FString Path = Entry.UnityPath;
	Path.ReplaceInline(TEXT("\\"), TEXT("/"));
	Path.TrimStartAndEndInline();
	if (!Path.StartsWith(TEXT("Assets/")))
	{
		return FString();
	}

	const FString Directory = FPaths::GetPath(Path);
	TArray<FString> Parts;
	Directory.ParseIntoArray(Parts, TEXT("/"), true);
	if (Parts.Num() < 2 || Parts[0] != TEXT("Assets"))
	{
		return TEXT("Assets");
	}

	int32 RootPartCount = Parts.Num();
	for (int32 Index = 1; Index < Parts.Num(); ++Index)
	{
		if (IsUnityAvatarContentFolderName(Parts[Index]))
		{
			RootPartCount = FMath::Max(Index, 1);
			break;
		}
	}

	if (RootPartCount <= 1)
	{
		return TEXT("Assets");
	}

	TArray<FString> RootParts;
	for (int32 Index = 0; Index < RootPartCount; ++Index)
	{
		RootParts.Add(Parts[Index]);
	}
	return FString::Join(RootParts, TEXT("/"));
}

FString InferUnityPackageSourceRoot(const FlilToonUnityPackageImportContext& Context)
{
	TMap<FString, int32> CandidateScores;
	TMap<FString, int32> CandidatePrefabCounts;
	TMap<FString, int32> CandidateModelCounts;
	TArray<FString> PrefabAndScenePaths;
	TArray<FString> ModelPaths;
	const FString PackageBaseName = MakeSafeObjectName(FPaths::GetBaseFilename(Context.SourcePackagePath));

	for (const FUnityPackageFileEntry& Entry : Context.Entries)
	{
		const FString CandidateRoot = MakeUnitySourceRootCandidateFromEntry(Entry);
		if (CandidateRoot.IsEmpty())
		{
			continue;
		}

		FString UnityPath = Entry.UnityPath;
		UnityPath.ReplaceInline(TEXT("\\"), TEXT("/"));
		UnityPath.TrimStartAndEndInline();
		int32 Weight = 1;
		if (Entry.Extension == TEXT("prefab"))
		{
			Weight = 50;
			CandidatePrefabCounts.FindOrAdd(CandidateRoot)++;
			PrefabAndScenePaths.Add(UnityPath);
		}
		else if (Entry.Extension == TEXT("unity"))
		{
			PrefabAndScenePaths.Add(UnityPath);
		}
		else if (Entry.Extension == TEXT("fbx"))
		{
			Weight = 20;
			CandidateModelCounts.FindOrAdd(CandidateRoot)++;
			ModelPaths.Add(UnityPath);
		}
		else if (Entry.Extension == TEXT("anim") || Entry.Extension == TEXT("mat"))
		{
			Weight = 5;
		}
		else if (Entry.Extension == TEXT("png") ||
			Entry.Extension == TEXT("jpg") ||
			Entry.Extension == TEXT("jpeg") ||
			Entry.Extension == TEXT("tga") ||
			Entry.Extension == TEXT("bmp") ||
			Entry.Extension == TEXT("exr") ||
			Entry.Extension == TEXT("hdr") ||
			Entry.Extension == TEXT("tif") ||
			Entry.Extension == TEXT("tiff") ||
			Entry.Extension == TEXT("psd"))
		{
			Weight = 3;
		}

		CandidateScores.FindOrAdd(CandidateRoot) += Weight;

		TArray<FString> Parts;
		CandidateRoot.ParseIntoArray(Parts, TEXT("/"), true);
		for (int32 Index = 1; Index < Parts.Num(); ++Index)
		{
			if (MakeSafeObjectName(Parts[Index]).Equals(PackageBaseName, ESearchCase::IgnoreCase))
			{
				CandidateScores.FindOrAdd(CandidateRoot) += Weight + 100;
			}
		}
	}

	// The root must hold the avatar body: every Prefab and Scene, or every FBX when
	// the package has neither. A folder that outscores it without holding it (a
	// bundled shader package with hundreds of textures, or the avatar's own folder of
	// animation clips) would otherwise put the avatar under that folder.
	const TArray<FString>& BodyPaths = PrefabAndScenePaths.Num() > 0 ? PrefabAndScenePaths : ModelPaths;
	FString BestRoot;
	int32 BestScore = 0;
	for (const TPair<FString, int32>& Pair : CandidateScores)
	{
		const FString RootPrefix = Pair.Key + TEXT("/");
		if (BodyPaths.ContainsByPredicate([&RootPrefix](const FString& BodyPath) { return !BodyPath.StartsWith(RootPrefix); }))
		{
			continue;
		}

		const int32 PrefabCount = CandidatePrefabCounts.FindRef(Pair.Key);
		const int32 ModelCount = CandidateModelCounts.FindRef(Pair.Key);
		const int32 BestPrefabCount = CandidatePrefabCounts.FindRef(BestRoot);
		const int32 BestModelCount = CandidateModelCounts.FindRef(BestRoot);
		if (Pair.Value > BestScore ||
			(Pair.Value == BestScore && PrefabCount > BestPrefabCount) ||
			(Pair.Value == BestScore && PrefabCount == BestPrefabCount && ModelCount > BestModelCount) ||
			(Pair.Value == BestScore && PrefabCount == BestPrefabCount && ModelCount == BestModelCount && Pair.Key.Len() < BestRoot.Len()))
		{
			BestRoot = Pair.Key;
			BestScore = Pair.Value;
		}
	}

	return BestRoot.IsEmpty() ? FString(TEXT("Assets")) : BestRoot;
}

