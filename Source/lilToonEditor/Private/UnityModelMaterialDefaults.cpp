#include "UnityModelMaterialDefaults.h"
#include "UnityExternalReferences.h"

#include "UnityFbxAssetImporter.h"
#include "UnityMaterialParser.h"
#include "UnityMaterialSlotResolverInternal.h"
#include "UnityModelMetaParser.h"
#include "UnityPackageDiagnostics.h"
#include "UnityRawFbxMetadataReader.h"
#include "UnityShaderResolver.h"
#include "UnityTextureAssetImporter.h"
#include "UnityYamlPrimitives.h"
#include "lilToonMaterialInstance.h"
#include "Misc/Paths.h"

using namespace UE::lilToon::UnityPackage::Private;

const TCHAR* const UnityDefaultMaterialGeneratedName = TEXT("Default-Material");

const TCHAR* LexToString(EUnityModelMaterialRule Rule)
{
	switch (Rule)
	{
	case EUnityModelMaterialRule::ExternalObjectsRemap: return TEXT("Remapped Materials");
	case EUnityModelMaterialRule::DefaultMaterial: return TEXT("Material Creation Mode None");
	case EUnityModelMaterialRule::LegacyExternalSearch: return TEXT("Use External Materials (Legacy)");
	case EUnityModelMaterialRule::Embedded: return TEXT("Use Embedded Materials");
	default: return TEXT("Unresolved");
	}
}

bool IsUnityBuiltinGuid(const FString& Guid)
{
	return Guid.Equals(TEXT("0000000000000000f000000000000000"), ESearchCase::IgnoreCase) ||
		Guid.Equals(TEXT("0000000000000000e000000000000000"), ESearchCase::IgnoreCase);
}

namespace
{
const FUnityPackageFileEntry* FindModelEntry(
	const FlilToonUnityPackageImportContext& Context,
	const FString& ModelGuid)
{
	FUnityPackageFileEntry* const* Entry = Context.EntriesByGuid.Find(ModelGuid.ToLower());
	return Entry && *Entry && IsUnityModelEntry(**Entry) ? *Entry : nullptr;
}

const FUnityModelImportSettings* FindModelSettings(
	const FlilToonUnityPackageImportContext& Context,
	const FString& ModelGuid)
{
	if (const FUnityModelImportSettings* Settings = Context.ModelImportSettingsByGuid.Find(ModelGuid))
	{
		return Settings;
	}
	for (const TPair<FString, FUnityModelImportSettings>& Pair : Context.ModelImportSettingsByGuid)
	{
		if (Pair.Key.Equals(ModelGuid, ESearchCase::IgnoreCase))
		{
			return &Pair.Value;
		}
	}
	return nullptr;
}

struct FUnityFbxMaterialRow
{
	FString MaterialName;
	FString BaseColorTextureName;
};

/**
 * The FBX materials of a model, once per name (case-sensitive). Reads the
 * raw uFBX metadata (cached by content hash) instead of building the FBX
 * material map: that map records import-time state and must not be built
 * before the FBX is imported.
 */
TArray<FUnityFbxMaterialRow> GatherUnityFbxMaterials(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPackageFileEntry& Model)
{
	TArray<FUnityFbxMaterialRow> Rows;
	auto AddRow = [&Rows](const FString& Name, const FString& Texture)
	{
		if (!Name.IsEmpty() &&
			!Rows.ContainsByPredicate([&Name](const FUnityFbxMaterialRow& Row) { return Row.MaterialName.Equals(Name, ESearchCase::CaseSensitive); }))
		{
			Rows.Add({Name, Texture});
		}
	};
	if (const FUnityFbxMaterialMap* Built = Context.FbxMaterialMapsByGuid.Find(Model.UnityGuid))
	{
		for (const FUnityFbxMaterialInfo& Row : Built->NodeMaterials)
		{
			AddRow(Row.MaterialName, Row.BaseColorTextureName);
		}
		return Rows;
	}
	if (Model.AssetTempFilename.IsEmpty())
	{
		return Rows;
	}
	const FUnityRawFbxMetadataReadResult Read = ReadUnityRawFbxMetadata(
		Model.AssetTempFilename,
		Model.AssetHash,
		ResolveUnityNodeNameCollisionStrategy(Context, Model));
	if (Read.IsSuccess())
	{
		for (const FUnityRawFbxMaterialSlot& Slot : Read.Metadata->MaterialSlots)
		{
			AddRow(Slot.MaterialName, Slot.BaseColorTextureName);
		}
	}
	return Rows;
}

/** The base texture name of one FBX material, if it has one. */
FString FindFbxMaterialBaseTexture(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPackageFileEntry& Model,
	const FString& FbxMaterialName)
{
	for (const FUnityFbxMaterialRow& Row : GatherUnityFbxMaterials(Context, Model))
	{
		if (Row.MaterialName.Equals(FbxMaterialName, ESearchCase::CaseSensitive))
		{
			return Row.BaseColorTextureName;
		}
	}
	return FString();
}

FString GetUnityParentFolder(const FString& UnityFolder)
{
	int32 Slash = INDEX_NONE;
	return UnityFolder.FindLastChar(TEXT('/'), Slash) ? UnityFolder.Left(Slash) : FString();
}

// Unity replaces / \ : * ? " < > | with '_' in the names of Materials it
// generates and in the .mat names it searches for (measured with Unity 2022.3).
FString MakeUnityFileSafeName(const FString& Name)
{
	FString Result = Name;
	for (TCHAR& C : Result)
	{
		if (FCString::Strchr(TEXT("/\\:*?\"<>|"), C) != nullptr)
		{
			C = TEXT('_');
		}
	}
	return Result;
}

bool UnityPathHasBaseName(const FString& UnityPath, const FString& Name)
{
	const FString BaseName = FPaths::GetBaseFilename(UnityPath);
	return BaseName.Equals(Name, ESearchCase::IgnoreCase) ||
		BaseName.Equals(MakeUnityFileSafeName(Name), ESearchCase::IgnoreCase);
}

/**
 * Finds "<Name>.<extension>" among the package entries the predicate accepts,
 * looking in Folders in order, then (when bAnywhere) in every folder. Several
 * matches in the last step are ordered by Unity path, the first wins and
 * OutAmbiguous is set.
 */
const FUnityPackageFileEntry* FindPackageAssetByName(
	const FlilToonUnityPackageImportContext& Context,
	const TArray<FString>& Folders,
	bool bAnywhere,
	const FString& Name,
	TFunctionRef<bool(const FUnityPackageFileEntry&)> Accept,
	bool& bOutAmbiguous)
{
	bOutAmbiguous = false;
	for (const FString& Folder : Folders)
	{
		for (const FUnityPackageFileEntry& Entry : Context.Entries)
		{
			if (Accept(Entry) &&
				FPaths::GetPath(Entry.UnityPath).Equals(Folder, ESearchCase::IgnoreCase) &&
				UnityPathHasBaseName(Entry.UnityPath, Name))
			{
				return &Entry;
			}
		}
	}
	if (!bAnywhere)
	{
		return nullptr;
	}
	const FUnityPackageFileEntry* Found = nullptr;
	for (const FUnityPackageFileEntry& Entry : Context.Entries)
	{
		if (!Accept(Entry) || !UnityPathHasBaseName(Entry.UnityPath, Name))
		{
			continue;
		}
		if (!Found || Entry.UnityPath < Found->UnityPath)
		{
			bOutAmbiguous |= Found != nullptr;
			Found = &Entry;
		}
		else
		{
			bOutAmbiguous = true;
		}
	}
	return Found;
}

/**
 * Unity's texture lookup for a material generated from an FBX material: the
 * model's folder, its Textures subfolder, the Textures folder of every parent
 * folder up to Assets, then the whole project.
 */
const FUnityPackageFileEntry* FindUnityModelTexture(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPackageFileEntry& Model,
	const FString& TextureName,
	FString& OutDetail)
{
	if (TextureName.IsEmpty())
	{
		return nullptr;
	}
	const FString ModelFolder = FPaths::GetPath(Model.UnityPath);
	TArray<FString> Folders = {ModelFolder, ModelFolder / TEXT("Textures")};
	for (FString Folder = GetUnityParentFolder(ModelFolder); !Folder.IsEmpty(); Folder = GetUnityParentFolder(Folder))
	{
		Folders.Add(Folder / TEXT("Textures"));
	}
	bool bAmbiguous = false;
	const FUnityPackageFileEntry* Texture = FindPackageAssetByName(
		Context,
		Folders,
		true,
		TextureName,
		[](const FUnityPackageFileEntry& Entry) { return IsTextureExtension(Entry.Extension); },
		bAmbiguous);
	if (Texture)
	{
		OutDetail += FString::Printf(TEXT(" Base texture '%s' -> %s%s."),
			*TextureName,
			*Texture->UnityPath,
			bAmbiguous ? TEXT(" (several files have this name; the first by path was used)") : TEXT(""));
	}
	else
	{
		OutDetail += FString::Printf(TEXT(" Base texture '%s' is not in the package."), *TextureName);
	}
	return Texture;
}

int32 GetUnityModelMaterialImportMode(const FUnityModelImportSettings* Settings, FString& OutDetail)
{
	if (!Settings)
	{
		return 1;
	}
	if (Settings->bHasMaterialImportMode)
	{
		return Settings->MaterialImportMode;
	}
	if (Settings->bHasImportMaterials)
	{
		OutDetail += TEXT(" importMaterials (pre-2019.3 .meta) decides Material Creation Mode.");
		return Settings->bImportMaterials ? 1 : 0;
	}
	return 1;
}

int32 GetUnityModelMaterialLocation(const FUnityModelImportSettings* Settings, FString& OutDetail)
{
	if (!Settings)
	{
		// Unity 2017.2+ imports a model without settings with embedded Materials.
		return 1;
	}
	if (Settings->bHasMaterialLocation)
	{
		return Settings->MaterialLocation;
	}
	if (Settings->bHasImportMaterials || Settings->bHasMaterialName || Settings->bHasMaterialSearch)
	{
		// materialLocation appeared in Unity 2017.2. Older .meta files keep the
		// External (Legacy) behaviour the manual describes for those projects.
		OutDetail += TEXT(" The .meta predates materialLocation (Unity 2017.2), so External (Legacy) applies.");
		return 0;
	}
	return 1;
}

FString MakeUnityLegacyMaterialName(
	const FUnityModelImportSettings* Settings,
	const FUnityPackageFileEntry& Model,
	const FString& FbxMaterialName,
	const FString& BaseTextureName,
	FString& OutDetail)
{
	// The '-' between model and material name and the search order below were
	// measured with Unity 2022.3.
	const int32 Naming = Settings && Settings->bHasMaterialName ? Settings->MaterialName : 0;
	const FString ModelName = FPaths::GetBaseFilename(Model.UnityPath);
	switch (Naming)
	{
	case 1:
		OutDetail += TEXT(" Naming: From Model's Material.");
		return FbxMaterialName;
	case 2:
		OutDetail += TEXT(" Naming: Model Name + Model's Material.");
		return ModelName + TEXT("-") + FbxMaterialName;
	case 3:
		OutDetail += TEXT(" Naming: Base Texture Name or Model Name + Model's Material.");
		return BaseTextureName.IsEmpty() ? ModelName + TEXT("-") + FbxMaterialName : BaseTextureName;
	default:
		OutDetail += BaseTextureName.IsEmpty()
			? TEXT(" Naming: By Base Texture Name (no diffuse texture, so the material name).")
			: TEXT(" Naming: By Base Texture Name.");
		return BaseTextureName.IsEmpty() ? FbxMaterialName : BaseTextureName;
	}
}

UlilToonMaterialInstance* FindGeneratedModelMaterial(
	const FlilToonUnityPackageImportContext& Context,
	const FString& ModelGuid,
	const FString& Name)
{
	const TArray<TPair<FString, UlilToonMaterialInstance*>>* Generated =
		Context.ModelGeneratedMaterialsByGuid.Find(ModelGuid.ToLower());
	if (!Generated)
	{
		return nullptr;
	}
	for (const TPair<FString, UlilToonMaterialInstance*>& Pair : *Generated)
	{
		if (Pair.Key.Equals(Name, ESearchCase::CaseSensitive))
		{
			return Pair.Value;
		}
	}
	return nullptr;
}
}

FUnityModelMaterialDecision DecideUnityModelMaterial(
	FlilToonUnityPackageImportContext& Context,
	const FString& ModelGuid,
	const FString& FbxMaterialName)
{
	FUnityModelMaterialDecision Decision;
	const FUnityPackageFileEntry* Model = FindModelEntry(Context, ModelGuid);
	if (!Model)
	{
		Decision.Detail = FString::Printf(TEXT("Model %s is not in the package."), *ModelGuid);
		return Decision;
	}
	const FUnityModelImportSettings* Settings = FindModelSettings(Context, Model->UnityGuid);

	if (FbxMaterialName.IsEmpty())
	{
		// The FBX mesh has no material. The manual says Unity then uses its
		// diffuse Material, and Unity 2022.3 assigns the built-in
		// Default-Material for embedded and None. External (Legacy) instead
		// creates or finds a "No Name" .mat; that case is not reproduced.
		Decision.Rule = EUnityModelMaterialRule::DefaultMaterial;
		Decision.GeneratedName = UnityDefaultMaterialGeneratedName;
		Decision.Detail = TEXT("The FBX mesh has no material; Unity's default diffuse Material is assumed.");
		return Decision;
	}

	const bool bImportModeNone = GetUnityModelMaterialImportMode(Settings, Decision.Detail) == 0;
	// With Material Creation Mode None, remaps apply only when
	// remapMaterialsIfMaterialImportModeIsNone is set.
	const bool bUseRemaps = !bImportModeNone ||
		(Settings && Settings->bRemapMaterialsIfMaterialImportModeIsNone);

	const TArray<FUnityModelMaterialRemap>* Remaps = bUseRemaps
		? Context.ModelExactMaterialRemapsByGuid.Find(Model->UnityGuid.ToLower())
		: nullptr;
	if (Remaps)
	{
		// Unity matches a Remapped Materials entry against the ModelImporter material
		// name (invalid file-name characters replaced), case-sensitively.
		const FString UnityMaterialName = MakeUnityModelImporterMaterialName(FbxMaterialName);
		const FUnityModelMaterialRemap* Remap = Remaps->FindByPredicate(
			[&UnityMaterialName](const FUnityModelMaterialRemap& Candidate)
			{
				return Candidate.FbxMaterialName.Equals(UnityMaterialName, ESearchCase::CaseSensitive);
			});
		if (Remap && Remap->Material.IsValid())
		{
			Decision.Rule = EUnityModelMaterialRule::ExternalObjectsRemap;
			Decision.MaterialRef = Remap->Material;
			Decision.Detail = FString::Printf(
				TEXT("Remapped Materials entry '%s' -> guid %s fileID %lld.%s"),
				*FbxMaterialName,
				*Remap->Material.Guid,
				Remap->Material.FileId,
				Remap->bConflict ? TEXT(" The .meta lists this name more than once with different Materials; the first entry is used.") : TEXT(""));
			return Decision;
		}
	}

	if (bImportModeNone)
	{
		Decision.Rule = EUnityModelMaterialRule::DefaultMaterial;
		Decision.GeneratedName = UnityDefaultMaterialGeneratedName;
		Decision.Detail = TEXT("Material Creation Mode is None: Unity's default diffuse Material.") + Decision.Detail;
		return Decision;
	}

	FString LocationDetail;
	if (GetUnityModelMaterialLocation(Settings, LocationDetail) == 0)
	{
		const FString BaseTextureName = FindFbxMaterialBaseTexture(Context, *Model, FbxMaterialName);
		FString NameDetail;
		const FString SearchName = MakeUnityLegacyMaterialName(Settings, *Model, FbxMaterialName, BaseTextureName, NameDetail);
		const int32 Search = Settings && Settings->bHasMaterialSearch ? Settings->MaterialSearch : 1;
		const FString ModelFolder = FPaths::GetPath(Model->UnityPath);
		TArray<FString> Folders = {ModelFolder / TEXT("Materials")};
		if (Search >= 1)
		{
			for (FString Folder = GetUnityParentFolder(ModelFolder); !Folder.IsEmpty(); Folder = GetUnityParentFolder(Folder))
			{
				Folders.Add(Folder / TEXT("Materials"));
			}
		}
		bool bAmbiguous = false;
		const FUnityPackageFileEntry* Found = FindPackageAssetByName(
			Context,
			Folders,
			Search >= 2,
			SearchName,
			[](const FUnityPackageFileEntry& Entry) { return Entry.Extension == TEXT("mat"); },
			bAmbiguous);
		const TCHAR* SearchLabel = Search >= 2 ? TEXT("Project-Wide") : (Search == 1 ? TEXT("Recursive-Up") : TEXT("Local Materials Folder"));
		if (Found)
		{
			Decision.Rule = EUnityModelMaterialRule::LegacyExternalSearch;
			Decision.MaterialRef = FUnityObjectRefLite{2100000, Found->UnityGuid, 2};
			Decision.Detail = FString::Printf(
				TEXT("External (Legacy) search '%s' (%s) -> %s%s.%s%s"),
				*SearchName,
				SearchLabel,
				*Found->UnityPath,
				bAmbiguous ? TEXT(" (several .mat files have this name; the first by path was used)") : TEXT(""),
				*NameDetail,
				*LocationDetail);
			return Decision;
		}
		// Unity extracts a Material it cannot find into <model folder>/Materials.
		// The package does not carry that file, so its content is the one Unity
		// generates from the FBX material.
		Decision.Rule = EUnityModelMaterialRule::Embedded;
		Decision.GeneratedName = FbxMaterialName;
		Decision.Detail = FString::Printf(
			TEXT("External (Legacy) search '%s' (%s) found no .mat in the package; the Material Unity would extract is generated from the FBX material.%s%s"),
			*SearchName,
			SearchLabel,
			*NameDetail,
			*LocationDetail);
		return Decision;
	}

	Decision.Rule = EUnityModelMaterialRule::Embedded;
	Decision.GeneratedName = FbxMaterialName;
	Decision.Detail = TEXT("Use Embedded Materials with no Remapped Materials entry: generated from the FBX material.") + LocationDetail;
	return Decision;
}

void PlanUnityModelGeneratedMaterials(FlilToonUnityPackageImportContext& Context)
{
	for (FUnityPackageFileEntry& Model : Context.Entries)
	{
		if (!IsUnityModelEntry(Model) || Model.UnityGuid.IsEmpty())
		{
			continue;
		}
		TArray<FString> MaterialNames;
		for (const FUnityFbxMaterialRow& Row : GatherUnityFbxMaterials(Context, Model))
		{
			MaterialNames.Add(Row.MaterialName);
		}

		const FUnityModelImportSettings* Settings = FindModelSettings(Context, Model.UnityGuid);
		const bool bGeneratedFileIds =
			Settings && Settings->bHasFileIdsGeneration && Settings->FileIdsGeneration == 2;
		const TMap<int64, FUnityModelExplicitSubassetName>* ExplicitNames =
			Context.ModelExplicitSubassetNamesByGuid.Find(Model.UnityGuid);
		TArray<FString> Lines;
		TArray<FString> GeneratedDetails;
		for (const FString& MaterialName : MaterialNames)
		{
			const FUnityModelMaterialDecision Decision = DecideUnityModelMaterial(Context, Model.UnityGuid, MaterialName);
			Lines.Add(FString::Printf(TEXT("'%s': %s. %s"), *MaterialName, LexToString(Decision.Rule), *Decision.Detail));
			if (Decision.Rule != EUnityModelMaterialRule::Embedded)
			{
				continue;
			}
			const bool bAlreadyPlanned = Context.UnityMaterials.ContainsByPredicate([&Model, &MaterialName](const FUnityMaterialData& Existing)
			{
				return Existing.bGeneratedByModelImporter && Existing.Source == &Model &&
					Existing.Name.Equals(MaterialName, ESearchCase::CaseSensitive);
			});
			if (bAlreadyPlanned)
			{
				continue;
			}

			FUnityMaterialData Material;
			Material.Source = &Model;
			Material.bGeneratedByModelImporter = true;
			Material.Name = MaterialName;
			// The Material subasset's fileID: the .meta's explicit row, or the one
			// Unity generates for "Material" and this name.
			if (ExplicitNames)
			{
				for (const TPair<int64, FUnityModelExplicitSubassetName>& Pair : *ExplicitNames)
				{
					// fileIDToRecycleName rows carry no class; their IDs are classID x 100000
					// + 2n (measured on .meta files Unity 2022.3 writes).
					const bool bMaterialRow = Pair.Value.bHasClassId ? Pair.Value.ClassId == 21 : Pair.Key / 100000 == 21;
					if (bMaterialRow && Pair.Value.Name.Equals(MaterialName, ESearchCase::CaseSensitive))
					{
						Material.UnityFileId = Pair.Key;
						break;
					}
				}
			}
			if (Material.UnityFileId == 0 && bGeneratedFileIds)
			{
				Material.UnityFileId = MakeUnityModelImporterLocalFileId(
					TEXT("Material"),
					MakeUnityModelImporterMaterialName(MaterialName));
			}
			// Unity generates a Standard Material: the FBX diffuse texture as albedo.
			Material.ShaderGuid = TEXT("0000000000000000f000000000000000");
			Material.ShaderFileId = 46;
			Material.Colors.Add(TEXT("_Color"), FLinearColor::White);
			FString TextureDetail;
			if (const FUnityPackageFileEntry* Texture = FindUnityModelTexture(
				Context,
				Model,
				FindFbxMaterialBaseTexture(Context, Model, MaterialName),
				TextureDetail))
			{
				FUnityTexEnvLite& MainTex = Material.Textures.Add(TEXT("_MainTex"));
				MainTex.Texture = FUnityObjectRefLite{2800000, Texture->UnityGuid, 3};
			}
			ResolveUnityMaterialShader(Context, Material);
			Context.UnityMaterials.Add(MoveTemp(Material));
			GeneratedDetails.Add(FString::Printf(TEXT("'%s'.%s"), *MaterialName, *TextureDetail));
		}
		if (!GeneratedDetails.IsEmpty())
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("UnityModelEmbeddedMaterialGenerated"),
				FString::Printf(
					TEXT("%s: Unity generates %d Material(s) from FBX materials that have no Remapped Materials entry. They were generated with the FBX base-color texture and a white color; the FBX diffuse color is not read. %s"),
					*Model.UnityPath,
					GeneratedDetails.Num(),
					*FString::Join(GeneratedDetails, TEXT(" "))),
				Model.UnityGuid,
				Model.UnityPath);
		}
		if (!Lines.IsEmpty())
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Info,
				TEXT("UnityModelMaterialDefaults"),
				FString::Printf(TEXT("%s default Materials (ModelImporter rules): %s"), *Model.UnityPath, *FString::Join(Lines, TEXT(" | "))),
				Model.UnityGuid,
				Model.UnityPath);
		}
	}
}

UlilToonMaterialInstance* FindUnityModelDefaultMaterial(
	FlilToonUnityPackageImportContext& Context,
	const FString& ModelGuid,
	const FString& FbxMaterialName,
	FString* OutDetail)
{
	const FUnityModelMaterialDecision Decision = DecideUnityModelMaterial(Context, ModelGuid, FbxMaterialName);
	UlilToonMaterialInstance* Material = nullptr;
	FString Detail = Decision.Detail;
	switch (Decision.Rule)
	{
	case EUnityModelMaterialRule::ExternalObjectsRemap:
	case EUnityModelMaterialRule::LegacyExternalSearch:
	{
		FString ReferenceDetail;
		Material = FindImportedMaterialByRef(Context, Decision.MaterialRef, &ReferenceDetail);
		if (!Material)
		{
			Detail += TEXT(" ") + ReferenceDetail;
		}
		break;
	}
	case EUnityModelMaterialRule::DefaultMaterial:
		Material = GetOrCreateUnityDefaultMaterial(Context);
		break;
	case EUnityModelMaterialRule::Embedded:
		Material = FindGeneratedModelMaterial(Context, ModelGuid, Decision.GeneratedName);
		if (!Material)
		{
			Detail += TEXT(" The generated Material was not created (material conversion is off or failed).");
		}
		break;
	default:
		break;
	}
	if (OutDetail)
	{
		*OutDetail = MoveTemp(Detail);
	}
	return Material;
}

bool ResolveUnityModelMaterialSubassetName(
	FlilToonUnityPackageImportContext& Context,
	const FUnityObjectRefLite& Reference,
	FString& OutFbxMaterialName)
{
	const FUnityPackageFileEntry* Model = FindModelEntry(Context, Reference.Guid);
	if (!Model || Reference.FileId == 0)
	{
		return false;
	}
	if (const TMap<int64, FUnityModelExplicitSubassetName>* ExplicitNames =
		Context.ModelExplicitSubassetNamesByGuid.Find(Model->UnityGuid))
	{
		if (const FUnityModelExplicitSubassetName* Row = ExplicitNames->Find(Reference.FileId))
		{
			if (!Row->bConflict && (Row->bHasClassId ? Row->ClassId == 21 : Reference.FileId / 100000 == 21))
			{
				OutFbxMaterialName = Row->Name;
				return true;
			}
		}
	}
	for (const FUnityFbxMaterialRow& Row : GatherUnityFbxMaterials(Context, *Model))
	{
		if (MakeUnityModelImporterLocalFileId(
				TEXT("Material"),
				MakeUnityModelImporterMaterialName(Row.MaterialName)) == Reference.FileId)
		{
			OutFbxMaterialName = Row.MaterialName;
			return true;
		}
	}
	return false;
}

UlilToonMaterialInstance* FindImportedMaterialByRef(
	FlilToonUnityPackageImportContext& Context,
	const FUnityObjectRefLite& Reference,
	FString* OutDetail,
	bool bAdditionalDraw)
{
	if (!Reference.IsValid())
	{
		if (OutDetail) { *OutDetail = TEXT("The reference is empty (None)."); }
		return nullptr;
	}
	if (UlilToonMaterialInstance* const* Exact =
		Context.MaterialsByObjectKey.Find(MakeUnityObjectKey(Reference.Guid, Reference.FileId)))
	{
		return *Exact;
	}
	if (Reference.FileId == 0)
	{
		if (UlilToonMaterialInstance* const* Main = Context.MaterialsByGuid.Find(Reference.Guid.ToLower()))
		{
			return *Main;
		}
	}
	if (IsUnityBuiltinGuid(Reference.Guid))
	{
		if (OutDetail) { *OutDetail = FString::Printf(TEXT("Built-in Material fileID %lld stands as Unity's default diffuse Material."), Reference.FileId); }
		return GetOrCreateUnityDefaultMaterial(Context);
	}
	if (FindModelEntry(Context, Reference.Guid))
	{
		FString FbxMaterialName;
		if (!ResolveUnityModelMaterialSubassetName(Context, Reference, FbxMaterialName))
		{
			if (OutDetail) { *OutDetail = FString::Printf(TEXT("Model %s has no Material subasset with fileID %lld."), *Reference.Guid, Reference.FileId); }
			return nullptr;
		}
		// A Material subasset exists only when Unity generated it.
		const FUnityModelMaterialDecision Decision = DecideUnityModelMaterial(Context, Reference.Guid, FbxMaterialName);
		if (Decision.Rule == EUnityModelMaterialRule::DefaultMaterial)
		{
			return GetOrCreateUnityDefaultMaterial(Context);
		}
		if (UlilToonMaterialInstance* Generated = FindGeneratedModelMaterial(Context, Reference.Guid, FbxMaterialName))
		{
			return Generated;
		}
		if (OutDetail)
		{
			*OutDetail = FString::Printf(
				TEXT("The reference names model material '%s', which Unity does not embed (%s)."),
				*FbxMaterialName,
				LexToString(Decision.Rule));
		}
		return nullptr;
	}
	// Another import's Material, or a placeholder until one provides it (null when the option is off).
	if (UlilToonMaterialInstance* External = ResolveExternalUnityMaterial(
			Context,
			Reference,
			FString::Printf(TEXT("%s %s"), bAdditionalDraw ? TEXT("Additional draw material") : TEXT("Material reference"), *Reference.Guid),
			bAdditionalDraw))
	{
		return External;
	}
	if (OutDetail)
	{
		*OutDetail = Context.EntriesByGuid.Contains(Reference.Guid.ToLower())
			? FString::Printf(TEXT("guid %s fileID %lld is in the package but is not a Material that was imported."), *Reference.Guid, Reference.FileId)
			: FString::Printf(TEXT("guid %s is not in the package."), *Reference.Guid);
	}
	return nullptr;
}
