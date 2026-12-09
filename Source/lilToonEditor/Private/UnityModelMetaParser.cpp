#include "UnityModelMetaParser.h"
#include "UnityHumanDescriptionParser.h"

#include "UnityPackageDiagnostics.h"
#include "UnityPackagePathResolver.h"
#include "UnityYamlPrimitives.h"

bool IsUnityModelEntry(const FUnityPackageFileEntry& Entry)
{
	return Entry.bHasMeta &&
		(Entry.Extension == TEXT("fbx") ||
		 Entry.Extension == TEXT("obj") ||
		 Entry.Extension == TEXT("blend") ||
		 Entry.Extension == TEXT("dae"));
}

bool TryParseInt64Text(const FString& Text, int64& OutValue)
{
	FString CleanText = Text;
	CleanText.TrimStartAndEndInline();
	if (CleanText.IsEmpty())
	{
		return false;
	}

	TCHAR* EndPtr = nullptr;
	const int64 ParsedValue = FCString::Strtoi64(*CleanText, &EndPtr, 10);
	if (EndPtr == *CleanText)
	{
		return false;
	}

	OutValue = ParsedValue;
	return true;
}

uint64 RotateLeft64(uint64 Value, int32 Amount)
{
	return (Value << Amount) | (Value >> (64 - Amount));
}

uint64 ReadUInt32LittleEndian(const uint8* Data)
{
	return
		(uint64(Data[0]) << 0) |
		(uint64(Data[1]) << 8) |
		(uint64(Data[2]) << 16) |
		(uint64(Data[3]) << 24);
}

uint64 ReadUInt64LittleEndian(const uint8* Data)
{
	return
		(uint64(Data[0]) << 0) |
		(uint64(Data[1]) << 8) |
		(uint64(Data[2]) << 16) |
		(uint64(Data[3]) << 24) |
		(uint64(Data[4]) << 32) |
		(uint64(Data[5]) << 40) |
		(uint64(Data[6]) << 48) |
		(uint64(Data[7]) << 56);
}

// XXH64 (xxHash, Copyright (c) 2012-2020 Yann Collet, BSD 2-Clause License; ThirdParty/xxHash/LICENSE).
uint64 UnityXxHash64Round(uint64 Accumulator, uint64 Input)
{
	constexpr uint64 Prime1 = 11400714785074694791ull;
	constexpr uint64 Prime2 = 14029467366897019727ull;
	Accumulator += Input * Prime2;
	Accumulator = RotateLeft64(Accumulator, 31);
	Accumulator *= Prime1;
	return Accumulator;
}

uint64 UnityXxHash64MergeRound(uint64 Accumulator, uint64 Value)
{
	constexpr uint64 Prime1 = 11400714785074694791ull;
	constexpr uint64 Prime4 = 9650029242287828579ull;
	Accumulator ^= UnityXxHash64Round(0, Value);
	Accumulator = Accumulator * Prime1 + Prime4;
	return Accumulator;
}

uint64 UnityXxHash64Bytes(const uint8* Data, int32 Length)
{
	constexpr uint64 Prime1 = 11400714785074694791ull;
	constexpr uint64 Prime2 = 14029467366897019727ull;
	constexpr uint64 Prime3 = 1609587929392839161ull;
	constexpr uint64 Prime4 = 9650029242287828579ull;
	constexpr uint64 Prime5 = 2870177450012600261ull;

	int32 Offset = 0;
	uint64 Hash = 0;
	if (Length >= 32)
	{
		uint64 V1 = Prime1 + Prime2;
		uint64 V2 = Prime2;
		uint64 V3 = 0;
		uint64 V4 = uint64(0) - Prime1;
		const int32 Limit = Length - 32;
		while (Offset <= Limit)
		{
			V1 = UnityXxHash64Round(V1, ReadUInt64LittleEndian(Data + Offset));
			Offset += 8;
			V2 = UnityXxHash64Round(V2, ReadUInt64LittleEndian(Data + Offset));
			Offset += 8;
			V3 = UnityXxHash64Round(V3, ReadUInt64LittleEndian(Data + Offset));
			Offset += 8;
			V4 = UnityXxHash64Round(V4, ReadUInt64LittleEndian(Data + Offset));
			Offset += 8;
		}

		Hash =
			RotateLeft64(V1, 1) +
			RotateLeft64(V2, 7) +
			RotateLeft64(V3, 12) +
			RotateLeft64(V4, 18);
		Hash = UnityXxHash64MergeRound(Hash, V1);
		Hash = UnityXxHash64MergeRound(Hash, V2);
		Hash = UnityXxHash64MergeRound(Hash, V3);
		Hash = UnityXxHash64MergeRound(Hash, V4);
	}
	else
	{
		Hash = Prime5;
	}

	Hash += uint64(Length);
	while (Offset + 8 <= Length)
	{
		const uint64 K1 = UnityXxHash64Round(0, ReadUInt64LittleEndian(Data + Offset));
		Hash ^= K1;
		Hash = RotateLeft64(Hash, 27) * Prime1 + Prime4;
		Offset += 8;
	}
	if (Offset + 4 <= Length)
	{
		Hash ^= ReadUInt32LittleEndian(Data + Offset) * Prime1;
		Hash = RotateLeft64(Hash, 23) * Prime2 + Prime3;
		Offset += 4;
	}
	while (Offset < Length)
	{
		Hash ^= uint64(Data[Offset]) * Prime5;
		Hash = RotateLeft64(Hash, 11) * Prime1;
		++Offset;
	}

	Hash ^= Hash >> 33;
	Hash *= Prime2;
	Hash ^= Hash >> 29;
	Hash *= Prime3;
	Hash ^= Hash >> 32;
	return Hash;
}

int64 UnityXxHash64Utf8ToSigned(const FString& Text)
{
	const FTCHARToUTF8 Utf8Text(*Text);
	const uint64 Hash = UnityXxHash64Bytes(reinterpret_cast<const uint8*>(Utf8Text.Get()), Utf8Text.Length());
	if (Hash <= uint64(TNumericLimits<int64>::Max()))
	{
		return static_cast<int64>(Hash);
	}

	return static_cast<int64>(Hash & 0x7fffffffffffffffull) + TNumericLimits<int64>::Min();
}

int64 MakeUnityModelImporterLocalFileId(const TCHAR* TypeName, const FString& RegisteredName)
{
	// fileIdsGeneration 2: signed xxh64 of "Type:<class>-><identifier><n>". The
	// template is described publicly on Unity Discussions; the ModelImporter
	// identifiers (//RootNode/root paths, Mesh/Material/AnimationClip names) and
	// n = 0 for the first use of an identifier were measured on Unity-imported
	// FBX files in Unity 2022.3.
	return UnityXxHash64Utf8ToSigned(FString::Printf(TEXT("Type:%s->%s0"), TypeName, *RegisteredName));
}

FString MakeUnityModelImporterMaterialName(const FString& FbxMaterialName)
{
	// Measured with Unity 2022.3.
	FString Result = FbxMaterialName;
	for (TCHAR& Character : Result)
	{
		if (FCString::Strchr(TEXT("/\\:*?\"<>|"), Character) != nullptr)
		{
			Character = TEXT('_');
		}
	}
	return Result;
}

FString StripUnityModelImporterCloneSuffix(FString Name)
{
	Name.TrimStartAndEndInline();
	if (Name.EndsWith(TEXT("(Clone)")))
	{
		Name.LeftChopInline(7);
		Name.TrimStartAndEndInline();
	}
	return Name;
}

int64 AddUnityModelImporterObjectName(
	TMap<int64, FString>& ParsedNames,
	TMap<int64, FString>* ParsedPaths,
	const TCHAR* TypeName,
	const FString& RegisteredName,
	const FString& ObjectName)
{
	if (!TypeName || RegisteredName.IsEmpty() || ObjectName.IsEmpty())
	{
		return 0;
	}

	const int64 LocalFileId = MakeUnityModelImporterLocalFileId(TypeName, RegisteredName);
	ParsedNames.FindOrAdd(LocalFileId, ObjectName);
	if (ParsedPaths)
	{
		ParsedPaths->FindOrAdd(LocalFileId, RegisteredName);
	}
	return LocalFileId;
}

struct FUnityModelImporterSkeletonNode
{
	FString Name;
	FString ParentName;
};

void AddUnityModelImporterSkeletonObjectNames(
	TMap<int64, FString>& ParsedNames,
	TMap<int64, FString>& ParsedPaths,
	const TArray<FUnityModelImporterSkeletonNode>& SkeletonNodes)
{
	TMap<FString, FString> RegisteredPathsByNodeName;
	for (const FUnityModelImporterSkeletonNode& Node : SkeletonNodes)
	{
		if (Node.Name.IsEmpty())
		{
			continue;
		}

		FString RegisteredPath;
		if (Node.ParentName.IsEmpty())
		{
			RegisteredPath = TEXT("//RootNode/root");
		}
		else if (const FString* ParentPath = RegisteredPathsByNodeName.Find(Node.ParentName))
		{
			RegisteredPath = *ParentPath / Node.Name;
		}
		else
		{
			RegisteredPath = FString(TEXT("//RootNode/root/")) + Node.Name;
		}

		if (!RegisteredPathsByNodeName.Contains(Node.Name))
		{
			RegisteredPathsByNodeName.Add(Node.Name, RegisteredPath);
		}

		const FString ObjectName = StripUnityModelImporterCloneSuffix(Node.Name);
		AddUnityModelImporterObjectName(ParsedNames, &ParsedPaths, TEXT("GameObject"), RegisteredPath, ObjectName);
		AddUnityModelImporterObjectName(ParsedNames, &ParsedPaths, TEXT("Transform"), RegisteredPath / TEXT("Transform"), ObjectName);
	}
}

void ParseUnityModelObjectNames(FlilToonUnityPackageImportContext& Context, const FUnityPackageFileEntry& Entry)
{
	if (!Entry.bHasMeta || Entry.MetaText.IsEmpty() || Entry.UnityGuid.IsEmpty())
	{
		return;
	}

	TMap<int64, FString> ParsedNames;
	TMap<int64, FString> ParsedPaths;
	TMap<int64, FUnityModelExplicitSubassetName> ExplicitSubassets;
	TArray<FString> Lines;
	SplitUnityYamlLogicalLines(Entry.MetaText, Lines);

	bool bInRecycleNameTable = false;
	bool bInInternalNameTable = false;
	bool bInHumanSkeleton = false;
	int64 PendingInternalFileId = 0;
	bool bHasPendingInternalFileId = false;
	int32 PendingInternalClassId = 0;
	bool bHasPendingInternalClassId = false;
	TArray<FUnityModelImporterSkeletonNode> SkeletonNodes;
	FUnityModelImporterSkeletonNode PendingSkeletonNode;
	bool bHasPendingSkeletonNode = false;

	auto CommitPendingSkeletonNode = [&]()
	{
		if (bHasPendingSkeletonNode && !PendingSkeletonNode.Name.IsEmpty())
		{
			SkeletonNodes.Add(MoveTemp(PendingSkeletonNode));
		}
		PendingSkeletonNode = FUnityModelImporterSkeletonNode();
		bHasPendingSkeletonNode = false;
	};
	auto RecordExplicitSubasset = [
		&ExplicitSubassets](
			int64 FileId,
			const FString& Name,
			bool bHasClassId,
			int32 ClassId)
	{
		if (FileId == 0 || Name.IsEmpty())
		{
			return;
		}
		FUnityModelExplicitSubassetName& Explicit =
			ExplicitSubassets.FindOrAdd(FileId);
		if ((!Explicit.Name.IsEmpty() &&
			 !Explicit.Name.Equals(Name, ESearchCase::CaseSensitive)) ||
			(Explicit.bHasClassId && bHasClassId &&
			 Explicit.ClassId != ClassId))
		{
			Explicit.bConflict = true;
		}
		if (Explicit.Name.IsEmpty())
		{
			Explicit.Name = Name;
		}
		if (!Explicit.bHasClassId && bHasClassId)
		{
			Explicit.ClassId = ClassId;
			Explicit.bHasClassId = true;
		}
	};

	for (const FString& Line : Lines)
	{
		const FString Trimmed = Line.TrimStartAndEnd();
		if (Trimmed.IsEmpty())
		{
			continue;
		}

		if (Trimmed.StartsWith(TEXT("fileIDToRecycleName:")))
		{
			CommitPendingSkeletonNode();
			bInHumanSkeleton = false;
			bInRecycleNameTable = !Trimmed.Contains(TEXT("{}"));
			bInInternalNameTable = false;
			bHasPendingInternalFileId = false;
			bHasPendingInternalClassId = false;
			continue;
		}

		if (Trimmed.StartsWith(TEXT("internalIDToNameTable:")))
		{
			CommitPendingSkeletonNode();
			bInHumanSkeleton = false;
			bInRecycleNameTable = false;
			bInInternalNameTable = !Trimmed.Contains(TEXT("{}"));
			bHasPendingInternalFileId = false;
			bHasPendingInternalClassId = false;
			continue;
		}

		if (Trimmed.StartsWith(TEXT("skeleton:")))
		{
			CommitPendingSkeletonNode();
			bInRecycleNameTable = false;
			bInInternalNameTable = false;
			bHasPendingInternalFileId = false;
			bHasPendingInternalClassId = false;
			bInHumanSkeleton = true;
			continue;
		}

		if (Trimmed.StartsWith(TEXT("externalObjects:")) ||
			Trimmed.StartsWith(TEXT("materials:")) ||
			Trimmed.StartsWith(TEXT("animations:")) ||
			Trimmed.StartsWith(TEXT("meshes:")) ||
			Trimmed.StartsWith(TEXT("tangentSpace:")) ||
			Trimmed.StartsWith(TEXT("importAnimation:")) ||
			Trimmed.StartsWith(TEXT("humanDescription:")) ||
			Trimmed.StartsWith(TEXT("animationType:")))
		{
			CommitPendingSkeletonNode();
			bInRecycleNameTable = false;
			bInInternalNameTable = false;
			bInHumanSkeleton = false;
			bHasPendingInternalFileId = false;
			bHasPendingInternalClassId = false;
		}

		if (bInHumanSkeleton)
		{
			if (Trimmed.StartsWith(TEXT("armTwist:")) ||
				Trimmed.StartsWith(TEXT("foreArmTwist:")) ||
				Trimmed.StartsWith(TEXT("lastHumanDescriptionAvatarSource:")) ||
				Trimmed.StartsWith(TEXT("autoGenerateAvatarMappingIfUnspecified:")))
			{
				CommitPendingSkeletonNode();
				bInHumanSkeleton = false;
				continue;
			}

			if (Trimmed.StartsWith(TEXT("- name:")))
			{
				CommitPendingSkeletonNode();
				FString Value;
				if (ExtractInlineValue(Trimmed, TEXT("name"), Value))
				{
					PendingSkeletonNode.Name = StripUnityYamlScalar(Value);
					PendingSkeletonNode.Name.TrimStartAndEndInline();
					bHasPendingSkeletonNode = true;
				}
				continue;
			}

			if (bHasPendingSkeletonNode && Trimmed.StartsWith(TEXT("parentName:")))
			{
				FString Value;
				if (ExtractInlineValue(Trimmed, TEXT("parentName"), Value))
				{
					PendingSkeletonNode.ParentName = StripUnityYamlScalar(Value);
					PendingSkeletonNode.ParentName.TrimStartAndEndInline();
				}
				continue;
			}
		}

		if (bInRecycleNameTable)
		{
			int32 ColonIndex = INDEX_NONE;
			if (!Trimmed.FindChar(TEXT(':'), ColonIndex))
			{
				continue;
			}

			int64 FileId = 0;
			if (!TryParseInt64Text(Trimmed.Left(ColonIndex), FileId))
			{
				continue;
			}

			FString Name = StripUnityYamlScalar(Trimmed.Mid(ColonIndex + 1));
			Name.TrimStartAndEndInline();
			if (!Name.IsEmpty())
			{
				ParsedNames.Add(FileId, Name);
				RecordExplicitSubasset(FileId, Name, false, 0);
			}
			continue;
		}

		if (bInInternalNameTable)
		{
			if (Trimmed.StartsWith(TEXT("- first:")))
			{
				bHasPendingInternalFileId = false;
				bHasPendingInternalClassId = false;
				continue;
			}

			if (Trimmed.StartsWith(TEXT("second:")))
			{
				if (bHasPendingInternalFileId)
				{
					FString Name;
					if (ExtractInlineValue(Trimmed, TEXT("second"), Name))
					{
						Name = StripUnityYamlScalar(Name);
						Name.TrimStartAndEndInline();
						if (!Name.IsEmpty())
						{
							ParsedNames.Add(PendingInternalFileId, Name);
							RecordExplicitSubasset(
								PendingInternalFileId,
								Name,
								bHasPendingInternalClassId,
								PendingInternalClassId);
						}
					}
				}
				bHasPendingInternalFileId = false;
				bHasPendingInternalClassId = false;
				continue;
			}

			int32 ColonIndex = INDEX_NONE;
			if (Trimmed.FindChar(TEXT(':'), ColonIndex))
			{
				int64 FileId = 0;
				int64 ClassId = 0;
				if (TryParseInt64Text(Trimmed.Mid(ColonIndex + 1), FileId) &&
					TryParseInt64Text(Trimmed.Left(ColonIndex), ClassId) &&
					ClassId >= TNumericLimits<int32>::Min() &&
					ClassId <= TNumericLimits<int32>::Max())
				{
					PendingInternalFileId = FileId;
					bHasPendingInternalFileId = true;
					PendingInternalClassId = static_cast<int32>(ClassId);
					bHasPendingInternalClassId = true;
				}
			}
		}
	}

	CommitPendingSkeletonNode();
	const int32 ExplicitNameCount = ParsedNames.Num();
	AddUnityModelImporterSkeletonObjectNames(ParsedNames, ParsedPaths, SkeletonNodes);
	const int32 GeneratedNameCount = ParsedNames.Num() - ExplicitNameCount;

	if (ParsedNames.Num() == 0)
	{
		return;
	}

	Context.ModelObjectNamesByGuid.Add(Entry.UnityGuid, MoveTemp(ParsedNames));
	if (!ExplicitSubassets.IsEmpty())
	{
		Context.ModelExplicitSubassetNamesByGuid.Add(
			Entry.UnityGuid,
			MoveTemp(ExplicitSubassets));
	}
	if (ParsedPaths.Num() > 0)
	{
		Context.ModelObjectPathsByGuid.Add(Entry.UnityGuid, MoveTemp(ParsedPaths));
	}
	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Info,
		TEXT("UnityModelObjectNamesCaptured"),
		FString::Printf(
			TEXT("Captured %d Unity ModelPrefab object names from %s%s."),
			Context.ModelObjectNamesByGuid[Entry.UnityGuid].Num(),
			*Entry.UnityPath,
			GeneratedNameCount > 0 ? *FString::Printf(TEXT(" (%d generated from ModelImporter skeleton)"), GeneratedNameCount) : TEXT("")),
		Entry.UnityGuid,
		Entry.UnityPath);
}

void ParseUnityModelMaterialRemaps(FlilToonUnityPackageImportContext& Context, const FUnityPackageFileEntry& Entry)
{
	if (!Entry.bHasMeta || Entry.MetaText.IsEmpty() || Entry.UnityGuid.IsEmpty())
	{
		return;
	}

	TArray<FString> Lines;
	SplitUnityYamlLogicalLines(Entry.MetaText, Lines);

	bool bInExternalObjects = false;
	bool bCurrentObjectIsMaterial = false;
	FString PendingMaterialSlotName;
	TMap<FString, FUnityObjectRefLite> ParsedRemaps;
	TArray<FUnityModelMaterialRemap> ParsedExactRemaps;

	for (const FString& Line : Lines)
	{
		const FString Trimmed = Line.TrimStartAndEnd();
		if (Trimmed.StartsWith(TEXT("externalObjects:")))
		{
			bInExternalObjects = !Trimmed.Contains(TEXT("{}"));
			bCurrentObjectIsMaterial = false;
			PendingMaterialSlotName.Reset();
			continue;
		}

		if (!bInExternalObjects)
		{
			continue;
		}

		if (Trimmed.StartsWith(TEXT("materials:")) ||
			Trimmed.StartsWith(TEXT("animations:")) ||
			Trimmed.StartsWith(TEXT("meshes:")) ||
			Trimmed.StartsWith(TEXT("tangentSpace:")) ||
			Trimmed.StartsWith(TEXT("importAnimation:")))
		{
			break;
		}

		if (Trimmed.StartsWith(TEXT("- first:")))
		{
			bCurrentObjectIsMaterial = false;
			PendingMaterialSlotName.Reset();
			continue;
		}

		if (Trimmed.StartsWith(TEXT("type:")))
		{
			FString TypeText;
			if (ExtractInlineValue(Trimmed, TEXT("type"), TypeText))
			{
				bCurrentObjectIsMaterial = TypeText.Contains(TEXT("Material"), ESearchCase::IgnoreCase);
			}
			continue;
		}

		if (bCurrentObjectIsMaterial && Trimmed.StartsWith(TEXT("name:")))
		{
			ExtractInlineValue(Trimmed, TEXT("name"), PendingMaterialSlotName);
			// Unity writes non-ASCII names as double-quoted scalars of
			// backslash-u escapes. Undecoded, they never match FBX material names.
			PendingMaterialSlotName = StripUnityYamlScalar(PendingMaterialSlotName);
			continue;
		}

		if (bCurrentObjectIsMaterial && Trimmed.StartsWith(TEXT("second:")) && !PendingMaterialSlotName.IsEmpty())
		{
			const FUnityObjectRefLite MaterialRef = ParseUnityObjectRef(Trimmed);
			const FString SlotKey = NormalizeMaterialLookupKey(PendingMaterialSlotName);
			if (MaterialRef.IsValid())
			{
				if (!SlotKey.IsEmpty())
				{
					ParsedRemaps.Add(SlotKey, MaterialRef);
				}

				// Unity's SourceAssetIdentifier compares the FBX material name
				// ordinally, so "Body" and "body" are different entries.
				FUnityModelMaterialRemap* ExactRemap = ParsedExactRemaps.FindByPredicate(
					[&PendingMaterialSlotName](const FUnityModelMaterialRemap& Existing)
					{
						return Existing.FbxMaterialName.Equals(PendingMaterialSlotName, ESearchCase::CaseSensitive);
					});
				if (!ExactRemap)
				{
					ExactRemap = &ParsedExactRemaps.AddDefaulted_GetRef();
					ExactRemap->FbxMaterialName = PendingMaterialSlotName;
					ExactRemap->Material = MaterialRef;
				}
				else if (!ExactRemap->Material.Guid.Equals(MaterialRef.Guid, ESearchCase::IgnoreCase) ||
					ExactRemap->Material.FileId != MaterialRef.FileId ||
					ExactRemap->Material.Type != MaterialRef.Type)
				{
					ExactRemap->bConflict = true;
				}
			}
			bCurrentObjectIsMaterial = false;
			PendingMaterialSlotName.Reset();
		}
	}

	if (ParsedRemaps.IsEmpty() && ParsedExactRemaps.IsEmpty())
	{
		return;
	}
	const int32 ExactRemapCount = ParsedExactRemaps.Num();

	if (!ParsedRemaps.IsEmpty())
	{
		TMap<FString, FUnityObjectRefLite>& Remaps =
			Context.ModelMaterialRemapsByGuid.FindOrAdd(Entry.UnityGuid);
		for (const TPair<FString, FUnityObjectRefLite>& Pair : ParsedRemaps)
		{
			Remaps.Add(Pair.Key, Pair.Value);
		}
	}
	if (!ParsedExactRemaps.IsEmpty())
	{
		Context.ModelExactMaterialRemapsByGuid.Add(
			Entry.UnityGuid.ToLower(),
			MoveTemp(ParsedExactRemaps));
	}

	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Info,
		TEXT("UnityModelMaterialRemapsCaptured"),
		FString::Printf(TEXT("Captured %d Unity ModelImporter material remaps from %s."), ExactRemapCount, *Entry.UnityPath),
		Entry.UnityGuid,
		Entry.UnityPath);
}

bool TryParseUnityMetaInt(const FString& TrimmedLine, const TCHAR* Key, int32& OutValue)
{
	if (!TrimmedLine.StartsWith(FString(Key) + TEXT(":"), ESearchCase::IgnoreCase))
	{
		return false;
	}

	FString ValueText;
	if (!ExtractInlineValue(TrimmedLine, Key, ValueText))
	{
		return false;
	}
	OutValue = FMath::RoundToInt(ParseFloatValue(ValueText, 0.0f));
	return true;
}

bool TryParseUnityMetaDouble(const FString& TrimmedLine, const TCHAR* Key, double& OutValue)
{
	if (!TrimmedLine.StartsWith(FString(Key) + TEXT(":"), ESearchCase::IgnoreCase))
	{
		return false;
	}

	FString ValueText;
	return ExtractInlineValue(TrimmedLine, Key, ValueText) &&
		LexTryParseString(OutValue, *ValueText);
}

static void ParseUnityHumanBoneNames(const TArray<FString>& Lines, FUnityModelImportSettings& Settings)
{
	int32 DescriptionIndent = INDEX_NONE;
	int32 HumanIndent = INDEX_NONE;
	int32 RowIndent = INDEX_NONE;
	FString HumanName;
	FString BoneName;
	bool bHasRow = false;
	TSet<FString> AssignedBones;
	auto CommitRow = [&]()
	{
		if (bHasRow)
		{
			if (HumanName.IsEmpty() || BoneName.IsEmpty() ||
				Settings.HumanBoneNames.Contains(HumanName) || AssignedBones.Contains(BoneName))
			{
				Settings.bInvalidHumanBoneMapping = true;
			}
			else
			{
				Settings.HumanBoneNames.Add(HumanName, BoneName);
				AssignedBones.Add(BoneName);
			}
		}
		bHasRow = false;
		HumanName.Reset();
		BoneName.Reset();
	};
	for (const FString& Line : Lines)
	{
		FString Text = Line.TrimStartAndEnd();
		if (Text.IsEmpty() || Text.StartsWith(TEXT("#"))) { continue; }
		const int32 Indent = Line.Len() - Line.TrimStart().Len();
		if (Text == TEXT("humanDescription:"))
		{
			CommitRow();
			DescriptionIndent = Indent;
			HumanIndent = RowIndent = INDEX_NONE;
			continue;
		}
		if (DescriptionIndent == INDEX_NONE) { continue; }
		if (Indent <= DescriptionIndent)
		{
			CommitRow();
			DescriptionIndent = HumanIndent = RowIndent = INDEX_NONE;
			continue;
		}
		if (Text.StartsWith(TEXT("human:")))
		{
			CommitRow();
			HumanIndent = Text == TEXT("human:") ? Indent : INDEX_NONE;
			RowIndent = INDEX_NONE;
			continue;
		}
		if (HumanIndent == INDEX_NONE) { continue; }
		if (Indent < HumanIndent || (Indent == HumanIndent && !Text.StartsWith(TEXT("- "))))
		{
			CommitRow();
			HumanIndent = RowIndent = INDEX_NONE;
			continue;
		}
		if (Text.StartsWith(TEXT("- ")) && (RowIndent == INDEX_NONE || Indent == RowIndent))
		{
			CommitRow();
			RowIndent = Indent;
			bHasRow = true;
			Text.RightChopInline(2);
		}
		if (!bHasRow) { continue; }
		FString Value;
		if (Text.StartsWith(TEXT("boneName:")) && ExtractInlineValue(Text, TEXT("boneName"), Value))
		{
			Settings.bInvalidHumanBoneMapping |= !BoneName.IsEmpty();
			BoneName = StripUnityYamlScalar(Value).TrimStartAndEnd();
		}
		else if (Text.StartsWith(TEXT("humanName:")) && ExtractInlineValue(Text, TEXT("humanName"), Value))
		{
			Settings.bInvalidHumanBoneMapping |= !HumanName.IsEmpty();
			HumanName = StripUnityYamlScalar(Value).TrimStartAndEnd();
		}
	}
	CommitRow();
}

void ParseUnityModelImportSettings(FlilToonUnityPackageImportContext& Context, const FUnityPackageFileEntry& Entry)
{
	if (!Entry.bHasMeta || Entry.MetaText.IsEmpty() || Entry.UnityGuid.IsEmpty())
	{
		return;
	}

	FUnityModelImportSettings Settings;
	TArray<FString> Lines;
	SplitUnityYamlLogicalLines(Entry.MetaText, Lines);
	bool bInModelImporter = false;
	for (const FString& Line : Lines)
	{
		const FString Trimmed = Line.TrimStartAndEnd();
		const int32 Indent = Line.Len() - Line.TrimStart().Len();
		if (Indent == 0 && !Trimmed.IsEmpty())
		{
			bInModelImporter = Trimmed == TEXT("ModelImporter:");
			continue;
		}
		int32 Value = 0;
		double DoubleValue = 0.0;
		// clipAnimations may contain another globalScale. Unity's model setting is
		// the first value, so a later clip must not replace it.
		if (!Settings.bHasFileIdsGeneration &&
			TryParseUnityMetaInt(Trimmed, TEXT("fileIdsGeneration"), Value))
		{
			Settings.bHasFileIdsGeneration = true;
			Settings.FileIdsGeneration = Value;
		}
		// Nested records carry their own serializedVersion; only the importer's
		// own field (directly below ModelImporter:) dates the .meta.
		else if (!Settings.bHasSerializedVersion &&
			bInModelImporter &&
			Indent == 2 &&
			TryParseUnityMetaInt(Trimmed, TEXT("serializedVersion"), Value))
		{
			Settings.bHasSerializedVersion = true;
			Settings.SerializedVersion = Value;
		}
		else if (!Settings.bHasNodeNameCollisionStrategy &&
			TryParseUnityMetaInt(Trimmed, TEXT("nodeNameCollisionStrategy"), Value))
		{
			Settings.bHasNodeNameCollisionStrategy = true;
			Settings.NodeNameCollisionStrategy = Value;
		}
		else if (!Settings.bHasGlobalScale &&
			TryParseUnityMetaDouble(Trimmed, TEXT("globalScale"), DoubleValue))
		{
			Settings.bHasGlobalScale = true;
			Settings.GlobalScale = DoubleValue;
		}
		else if (!Settings.bHasUseFileScale &&
			TryParseUnityMetaInt(Trimmed, TEXT("useFileScale"), Value))
		{
			Settings.bHasUseFileScale = true;
			Settings.bUseFileScale = Value != 0;
		}
		else if (TryParseUnityMetaInt(Trimmed, TEXT("importBlendShapes"), Value))
		{
			Settings.bHasImportBlendShapes = true;
			Settings.bImportBlendShapes = Value != 0;
		}
		else if (TryParseUnityMetaInt(Trimmed, TEXT("bakeAxisConversion"), Value))
		{
			Settings.bHasBakeAxisConversion = true;
			Settings.bBakeAxisConversion = Value != 0;
		}
		else if (TryParseUnityMetaInt(Trimmed, TEXT("animationType"), Value))
		{
			Settings.bHasAnimationType = true;
			Settings.AnimationType = Value;
		}
		else if (TryParseUnityMetaInt(Trimmed, TEXT("avatarSetup"), Value))
		{
			Settings.bHasAvatarSetup = true;
			Settings.AvatarSetup = Value;
		}
		else if (TryParseUnityMetaInt(Trimmed, TEXT("normalImportMode"), Value))
		{
			Settings.bHasNormalImportMode = true;
			Settings.NormalImportMode = Value;
		}
		else if (TryParseUnityMetaInt(Trimmed, TEXT("tangentImportMode"), Value))
		{
			Settings.bHasTangentImportMode = true;
			Settings.TangentImportMode = Value;
		}
		else if (TryParseUnityMetaInt(Trimmed, TEXT("normalCalculationMode"), Value))
		{
			Settings.bHasNormalCalculationMode = true;
			Settings.NormalCalculationMode = Value;
		}
		else if (TryParseUnityMetaInt(Trimmed, TEXT("materialImportMode"), Value))
		{
			Settings.bHasMaterialImportMode = true;
			Settings.MaterialImportMode = Value;
		}
		else if (TryParseUnityMetaInt(Trimmed, TEXT("importMaterials"), Value))
		{
			Settings.bHasImportMaterials = true;
			Settings.bImportMaterials = Value != 0;
		}
		else if (TryParseUnityMetaInt(Trimmed, TEXT("materialName"), Value))
		{
			Settings.bHasMaterialName = true;
			Settings.MaterialName = Value;
		}
		else if (TryParseUnityMetaInt(Trimmed, TEXT("materialSearch"), Value))
		{
			Settings.bHasMaterialSearch = true;
			Settings.MaterialSearch = Value;
		}
		else if (TryParseUnityMetaInt(Trimmed, TEXT("materialLocation"), Value))
		{
			Settings.bHasMaterialLocation = true;
			Settings.MaterialLocation = Value;
		}
		else if (TryParseUnityMetaInt(Trimmed, TEXT("remapMaterialsIfMaterialImportModeIsNone"), Value))
		{
			Settings.bRemapMaterialsIfMaterialImportModeIsNone = Value != 0;
		}
	}

	if (!Settings.bHasFileIdsGeneration &&
		!Settings.bHasSerializedVersion &&
		!Settings.bHasNodeNameCollisionStrategy &&
		!Settings.bHasGlobalScale &&
		!Settings.bHasUseFileScale &&
		!Settings.bHasImportBlendShapes &&
		!Settings.bHasBakeAxisConversion &&
		!Settings.bHasAnimationType &&
		!Settings.bHasAvatarSetup &&
		!Settings.bHasNormalImportMode &&
		!Settings.bHasTangentImportMode &&
		!Settings.bHasNormalCalculationMode &&
		!Settings.bHasMaterialImportMode &&
		!Settings.bHasImportMaterials &&
		!Settings.bHasMaterialName &&
		!Settings.bHasMaterialSearch &&
		!Settings.bHasMaterialLocation)
	{
		return;
	}

	ParseUnityHumanBoneNames(Lines, Settings);
	ParseUnityHumanDescription(Lines, Settings);
	Context.ModelImportSettingsByGuid.Add(Entry.UnityGuid, Settings);
	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Info,
		TEXT("UnityModelImportSettingsCaptured"),
		FString::Printf(
			TEXT("Captured Unity ModelImporter settings from %s: serializedVersion=%d, nodeNameCollisionStrategy=%s, fileIdsGeneration=%d, globalScale=%g, useFileScale=%d, importBlendShapes=%d, bakeAxisConversion=%d, animationType=%d, avatarSetup=%d, normalImportMode=%d, tangentImportMode=%d, normalCalculationMode=%d, materialImportMode=%d, importMaterials=%d, materialName=%d, materialSearch=%d, materialLocation=%d."),
			*Entry.UnityPath,
			Settings.SerializedVersion,
			Settings.bHasNodeNameCollisionStrategy ? *LexToString(Settings.NodeNameCollisionStrategy) : TEXT("absent"),
			Settings.FileIdsGeneration,
			Settings.GlobalScale,
			Settings.bUseFileScale ? 1 : 0,
			Settings.bImportBlendShapes ? 1 : 0,
			Settings.bBakeAxisConversion ? 1 : 0,
			Settings.AnimationType,
			Settings.AvatarSetup,
			Settings.NormalImportMode,
			Settings.TangentImportMode,
			Settings.NormalCalculationMode,
			Settings.MaterialImportMode,
			Settings.bImportMaterials ? 1 : 0,
			Settings.MaterialName,
			Settings.MaterialSearch,
			Settings.MaterialLocation),
		Entry.UnityGuid,
		Entry.UnityPath);
}

EUnityNodeNameCollisionStrategy ResolveUnityNodeNameCollisionStrategy(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPackageFileEntry& Entry)
{
	if (!Entry.bHasMeta)
	{
		// Unity writes a fresh .meta, which uses the current default.
		return EUnityNodeNameCollisionStrategy::Siblings;
	}
	const FUnityModelImportSettings* Settings = Context.ModelImportSettingsByGuid.Find(Entry.UnityGuid);
	if (Settings && Settings->bHasNodeNameCollisionStrategy)
	{
		return Settings->NodeNameCollisionStrategy == 0 ? EUnityNodeNameCollisionStrategy::WholeHierarchy
			: Settings->NodeNameCollisionStrategy == 1 ? EUnityNodeNameCollisionStrategy::Siblings
			: EUnityNodeNameCollisionStrategy::Unknown;
	}
	if (Settings && Settings->bHasSerializedVersion)
	{
		// Unity 2022.3.62f3 upgrades a .meta without the field to the legacy rule
		// up to serializedVersion 21201 and to the sibling rule from 21202.
		constexpr int32 FirstSiblingDefaultSerializedVersion = 21202;
		return Settings->SerializedVersion < FirstSiblingDefaultSerializedVersion
			? EUnityNodeNameCollisionStrategy::WholeHierarchy
			: EUnityNodeNameCollisionStrategy::Siblings;
	}
	return EUnityNodeNameCollisionStrategy::Unknown;
}
