#include "lilToonUnityPackageImporter.h"
#include "lilToonUEStandardMaterial.h"
#include "Materials/Material.h"
#include "UnityShaderConversion.h"
#include "UnitySceneSaveCoordinator.h"
#include "UnitySceneImport.h"
#include "Engine/World.h"
#include "UnityAnimatorParser.h"
#include "UnityAnimatorAssetBuilder.h"
#include "UnityStateTargetBuilder.h"
#include "Engine/Blueprint.h"
#include "lilToonUnityPackageImporterInternal.h"

#include "UnityPackageArchiveReader.h"
#include "UnitySerializedMesh.h"
#include "UnityAssetImportUtilities.h"
#include "UnityExternalReferences.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackageImporterLog.h"
#include "UnityPackageImportContext.h"
#include "UnityPackagePathResolver.h"
#include "UnityYamlPrimitives.h"
#include "UnityAnimationParser.h"
#include "UnityFbxAssetImporter.h"
#include "UnityTextureAssetImporter.h"
#include "UnityMaterialParser.h"
#include "UnityModelMaterialDefaults.h"
#include "UnityModelMetaParser.h"
#include "UnityHumanoidRetargetBuilder.h"
#include "UnityHumanoidControlRigBuilder.h"
#include "lilToonSecondaryMotionConversionCommon.h"
#include "UnitySecondaryMotionAssetBuilder.h"
#include "UnityPrefabParser.h"
#include "UnityProjectSettingsParser.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Async/ParallelFor.h"
#include "Engine/Engine.h"
#include "Engine/Texture.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopedSlowTask.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "lilToonRendererSettings.h"
#include "lilToonUnityPackageImportData.h"

DEFINE_LOG_CATEGORY(LoglilToonUnityPackageImporter);

namespace UE::lilToon::UnityPackage::Private
{
FString GetEnumValueName(const UEnum* Enum, int64 Value)
{
	if (!Enum)
	{
		return FString::FromInt(static_cast<int32>(Value));
	}

	FString Name = Enum->GetNameStringByValue(Value);
	if (Name.IsEmpty())
	{
		Name = FString::FromInt(static_cast<int32>(Value));
	}
	return Name;
}

namespace
{
void CaptureRendererSettingsSummary(FlilToonUnityPackageImportContext& Context)
{
	if (!Context.Report)
	{
		return;
	}

	const UlilToonRendererSettings* Settings = GetDefault<UlilToonRendererSettings>();
	if (!Settings)
	{
		return;
	}

	FlilToonUnityPackageRendererSettingsSummary& Summary = Context.Report->RendererSettingsSummary;
	Summary.RenderPipeline = GetEnumValueName(StaticEnum<ElilToonRenderPipeline>(), static_cast<int64>(Settings->RenderPipeline));
	Summary.ReferenceIlluminanceLux = Settings->ReferenceIlluminanceLux;
	Summary.CompositeLocation = GetEnumValueName(StaticEnum<ElilToonCompositeLocation>(), static_cast<int64>(Settings->CompositeLocation));
	Summary.AntiAliasing = GetEnumValueName(StaticEnum<ElilToonAAType>(), static_cast<int64>(Settings->AntiAliasing));
	Summary.MainDirectionalLightIntensityScale = Settings->MainDirectionalLightIntensityScale;
	Summary.AdditionalLightIntensityScale = Settings->AdditionalLightIntensityScale;
	Summary.EnvironmentLightingPolicy = TEXT("Automatic: Lumen GI Volume when available, otherwise SkyLight SH. Selected per view at render time.");
	Summary.EnvironmentSHBoost = Settings->EnvironmentSHBoost;
	Summary.EnvironmentDirectStrength = Settings->EnvironmentDirectStrength;
	Summary.EnvironmentIndirectStrength = Settings->EnvironmentIndirectStrength;
	Summary.VisualParityNotes = Settings->CompositeLocation == ElilToonCompositeLocation::ReferenceColor
		? TEXT("Reference Color composites lilToon after tonemapping in linear space and encodes it for the output automatically: sRGB for the viewport and SDR captures, linear for Movie Render Queue, HDR scene captures and linear EXR.")
		: TEXT("Scene Integrated composites lilToon before tonemapping; the output encoding follows UE's tonemapper.");
}

bool ParseUnityYamlSources(
	FlilToonUnityPackageImportContext& Context,
	FlilToonImportProgress EnterProgress,
	float WorkBudget)
{
	int32 SourceCount = 0;
	int32 PrefabSourceCount = 0;
	for (const FUnityPackageFileEntry& Entry : Context.Entries)
	{
		if ((Entry.bHasAsset &&
			(UnityAssetContainsMaterialDocument(Entry) ||
			 Entry.Extension == TEXT("anim") ||
			 Entry.Extension == TEXT("prefab") ||
			 Entry.Extension == TEXT("unity") ||
			 Entry.Extension == TEXT("mesh") ||
			 IsUnityProjectSettingsEntry(Entry))) ||
			IsUnityModelEntry(Entry))
		{
			++SourceCount;
			if (Entry.Extension == TEXT("prefab"))
			{
				++PrefabSourceCount;
			}
		}
	}

	if (SourceCount == 0)
	{
		return EnterProgress(
			WorkBudget,
			NSLOCTEXT("lilToonUE", "UnityPackageImportNoUnityYamlSources", "No Unity YAML sources to read"));
	}

	const float WorkPerSource = WorkBudget / static_cast<float>(SourceCount);
	int32 SourceIndex = 0;
	TArray<FUnityPackageFileEntry*> OrderedSources;
	OrderedSources.Reserve(SourceCount);
	auto IsYamlSource = [](const FUnityPackageFileEntry& Entry)
	{
		return !((!Entry.bHasAsset && !IsUnityModelEntry(Entry)) ||
			(!UnityAssetContainsMaterialDocument(Entry) &&
			 Entry.Extension != TEXT("anim") &&
			 Entry.Extension != TEXT("prefab") &&
			 Entry.Extension != TEXT("unity") &&
			 Entry.Extension != TEXT("mesh") &&
			 !IsUnityModelEntry(Entry) &&
			 !IsUnityProjectSettingsEntry(Entry)));
	};
	// ModelImporter identities must be available before prefab expansion. The
	// archive order is not a dependency order, so retain stable order within
	// two explicit phases: models first, then every other YAML source.
	for (FUnityPackageFileEntry& Entry : Context.Entries)
	{
		if (IsYamlSource(Entry) && IsUnityModelEntry(Entry))
		{
			OrderedSources.Add(&Entry);
		}
	}
	for (FUnityPackageFileEntry& Entry : Context.Entries)
	{
		if (IsYamlSource(Entry) && !IsUnityModelEntry(Entry))
		{
			OrderedSources.Add(&Entry);
		}
	}

	// AnimationClips depend only on their own entry, so parse them in parallel here; the loop
	// below appends each result in source order, which keeps the clip list unchanged.
	const TArray<FUnityPackageFileEntry*> ClipSources = OrderedSources.FilterByPredicate(
		[](const FUnityPackageFileEntry* Entry) { return Entry->Extension == TEXT("anim"); });
	TArray<TArray<FUnityAnimationClipData>> ParsedClips;
	ParsedClips.SetNum(ClipSources.Num());
	ParallelFor(ClipSources.Num(), [&ClipSources, &ParsedClips](int32 Index)
	{
		ParsedClips[Index] = ParseUnityAnimationClips(*ClipSources[Index]);
	}, EParallelForFlags::Unbalanced);
	int32 NextParsedClips = 0;

	for (FUnityPackageFileEntry* EntryPtr : OrderedSources)
	{
		check(EntryPtr);
		FUnityPackageFileEntry& Entry = *EntryPtr;

		++SourceIndex;
		if (!EnterProgress(
				WorkPerSource,
				FText::Format(
					NSLOCTEXT("lilToonUE", "UnityPackageImportReadYamlProgress", "Reading Unity YAML {0}/{1}: {2}"),
					FText::AsNumber(SourceIndex),
					FText::AsNumber(SourceCount),
					FText::FromString(Entry.UnityPath))))
		{
			return false;
		}

		// A .asset may hold Materials beside other objects, so this is not
		// exclusive with the branches below.
		if (UnityAssetContainsMaterialDocument(Entry))
		{
			ParseUnityMaterial(Context, Entry);
		}
		if (Entry.Extension == TEXT("anim"))
		{
			check(ClipSources[NextParsedClips] == &Entry);
			Context.UnityAnimationClips.Append(MoveTemp(ParsedClips[NextParsedClips++]));
		}
		else if (Entry.Extension == TEXT("prefab"))
		{
			ParseUnityPrefab(Context, Entry);
		}
		else if (IsUnitySceneEntry(Entry))
		{
			ParseUnitySceneRenderSettings(Context, Entry);
			ParseUnityScene(Context, Entry);
		}
		else if (IsUnityModelEntry(Entry))
		{
			ParseUnityModelObjectNames(Context, Entry);
			// Raw ModelPrefab reconstruction consumes ModelImporter settings (for
			// example importBlendShapes). Parse them before building the raw FBX
			// baseline so the baseline cannot silently use default settings.
			ParseUnityModelImportSettings(Context, Entry);
			// raw-uFBX supplies deterministic local fileIDs, node paths, unit scale,
			// and morph identity. It is content-hash cached and reused by import.
			PopulateUnityFbxModelObjectNames(Context, Entry);
			ParseUnityModelMaterialRemaps(Context, Entry);
		}
		else if (Entry.Extension == TEXT("mesh") && GetUnitySerializedAssetClass(Entry) != 43)
		{
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("UnityMeshUnsupported"), TEXT("Unity 内部 .mesh は MVP では変換しません。FBX を package に含めてください。"), Entry.UnityGuid, Entry.UnityPath);
		}
		else if (IsUnityProjectSettingsEntry(Entry))
		{
			ParseUnityProjectSettings(Context, Entry);
		}
	}

	ResolveUnityMaterialVariants(Context);
	PlanUnityModelGeneratedMaterials(Context);
	ResolveUnityPipelineSettings(Context);
	SynthesizeUnityModelPrefabRenderers(Context);
	ExpandPrefabVariants(Context);
	ResolveUnitySceneHierarchies(Context);
	if (Context.Report && Context.Report->LightingSummaries.Num() == 0)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Info,
			TEXT("UnityLightingReferenceMissing"),
			TEXT("No Unity scene RenderSettings were included in the package. Lighting parity uses lilToonUE fallback Unity-style SH/ambient settings."),
			FString(),
			FString());
	}
	if (Context.Options.bImportUnityParticleSystems)
	{
		const FString Message = FString::Printf(
			TEXT("Unity ParticleSystem parse summary: prefabSources=%d, particleSystems=%d."),
			PrefabSourceCount,
			Context.ParticleSystems.Num());
		UE_LOG(LoglilToonUnityPackageImporter, Display, TEXT("%s"), *Message);
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Info,
			TEXT("UnityParticleSystemParseSummary"),
			Message,
			FString(),
			FString());
	}
	return true;
}

template <typename T>
T* CreateDataAsset(FlilToonUnityPackageImportContext& Context, const FString& SubPath, const FString& Prefix, const FString& Name)
{
	const FString PackageName = MakeLongPackagePath(Context.DestinationRoot, SubPath, Prefix, Name);
	UPackage* Package = CreatePackage(*PackageName);
	T* Asset = NewObject<T>(Package, *GetPackageObjectName(PackageName), RF_Public | RF_Standalone | RF_Transactional);
	FAssetRegistryModule::AssetCreated(Asset);
	Package->MarkPackageDirty();
	Context.TrackCreatedAsset(Asset);
	return Asset;
}

void InitializeDataAssets(FlilToonUnityPackageImportContext& Context)
{
	const FString BaseName = FPaths::GetBaseFilename(Context.SourcePackagePath);
	const FString SourcePackageDisplayName = FPaths::GetCleanFilename(Context.SourcePackagePath);
	TStrongObjectPtr<UlilToonUnityPackageImportReport> PreflightReport(Context.Report.Get());
	UlilToonUnityPackageImportReport* PersistentReport = CreateDataAsset<UlilToonUnityPackageImportReport>(Context, TEXT("Import"), TEXT("DA_"), BaseName + TEXT("_ImportReport"));
	if (PreflightReport.IsValid() && PreflightReport->GetOutermost() == GetTransientPackage())
	{
		UEngine::CopyPropertiesForUnrelatedObjects(PreflightReport.Get(), PersistentReport);
	}
	Context.Report = PersistentReport;
	Context.Session = CreateDataAsset<UlilToonUnityPackageImportSession>(Context, TEXT("Import"), TEXT("DA_"), BaseName + TEXT("_ImportSession"));
	Context.AvatarDescriptor = CreateDataAsset<UlilToonVrcAvatarDescriptorData>(Context, TEXT("Import"), TEXT("DA_"), BaseName + TEXT("_VrcAvatarDescriptor"));

	Context.Report->SourcePackagePath = SourcePackageDisplayName;
	Context.Report->SourcePackageHash = Context.PackageHash;
	Context.Report->DestinationRoot = Context.DestinationRoot;
	Context.Report->RequestedDestinationRoot = Context.RequestedDestinationRoot;
	Context.Report->ImportedAtUtc = FDateTime::UtcNow();
	Context.Report->Session = Context.Session.Get();

	Context.Session->SourcePackagePath = SourcePackageDisplayName;
	Context.Session->SourcePackageHash = Context.PackageHash;
	Context.Session->DestinationRoot = Context.DestinationRoot;
	Context.Session->LastReport = Context.Report;
	Context.Session->ImportedAtUtc = Context.Report->ImportedAtUtc;
	Context.Session->ImportOptionsJson = FString::Printf(
		TEXT("{\"bImportMorphTargets\":%s,\"bTranslateMaterials\":%s,\"bCreatePreviewBlueprint\":%s,\"bCreateHumanoidRetargetAssets\":%s,\"bCreateHumanoidControlRig\":%s,\"bCreateSecondaryMotionControlRig\":%s,\"SecondaryMotionConverter\":\"%s\",\"bImportUnityAnimationClips\":%s,\"bImportUnityAnimatorGraphs\":%s,\"bCreateUnityAnimatorBlueprints\":%s,\"bImportUnityParticleSystems\":%s,\"bCreateQueryCollision\":%s}"),
		Context.Options.bImportMorphTargets ? TEXT("true") : TEXT("false"),
		Context.Options.bTranslateMaterials ? TEXT("true") : TEXT("false"),
		Context.Options.bCreatePreviewBlueprint ? TEXT("true") : TEXT("false"),
		Context.Options.bCreateHumanoidRetargetAssets ? TEXT("true") : TEXT("false"),
		Context.Options.bCreateHumanoidControlRig ? TEXT("true") : TEXT("false"),
		Context.Options.bCreateSecondaryMotionControlRig ? TEXT("true") : TEXT("false"),
		GetSecondaryMotionConverterName(Context.Options.SecondaryMotionConverter),
		Context.Options.bImportUnityAnimationClips ? TEXT("true") : TEXT("false"),
		Context.Options.bImportUnityAnimatorGraphs ? TEXT("true") : TEXT("false"),
		Context.Options.bCreateUnityAnimatorBlueprints ? TEXT("true") : TEXT("false"),
		Context.Options.bImportUnityParticleSystems ? TEXT("true") : TEXT("false"),
		Context.Options.bCreateQueryCollision ? TEXT("true") : TEXT("false"));
}

bool ValidateImportPlan(const FlilToonUnityPackageImportContext& Context, FString& OutError)
{
	if (Context.Entries.Num() == 0)
	{
		OutError = TEXT("unitypackage contains no importable manifest entries.");
		return false;
	}

	for (const FUnityPackageFileEntry& Entry : Context.Entries)
	{
		if (Entry.EntryId.IsEmpty() ||
			(!Entry.UnityPath.IsEmpty() && !IsSafeUnityPackagePath(Entry.UnityPath)))
		{
			OutError = FString::Printf(TEXT("unitypackage contains an invalid manifest entry: %s."), *Entry.EntryId);
			return false;
		}
	}
	if (Context.Options.bResolveReferencesAcrossImports &&
		!ValidateUnityReferenceRoot(Context.Options.UnityReferenceRoot, Context.DestinationRoot, OutError))
	{
		return false;
	}
	return true;
}

} // namespace

FString ResolveCollisionFreeSafeDestinationRoot(
	const FString& RequestedRoot,
	const FString& SourcePackagePath,
	const FString& PackageHash,
	TFunctionRef<bool(const FString&)> IsOccupied)
{
	if (!IsOccupied(RequestedRoot))
	{
		return RequestedRoot;
	}

	const FString SourceName = MakeSafeObjectName(FPaths::GetBaseFilename(SourcePackagePath));
	const FString HashSuffix = PackageHash.IsEmpty() ? TEXT("Package") : PackageHash.Left(8);
	const FString CandidateStem = RequestedRoot / (SourceName + TEXT("_SafeImport_") + HashSuffix);
	for (int32 Suffix = 0; Suffix < 10000; ++Suffix)
	{
		const FString Candidate = Suffix == 0
			? CandidateStem
			: CandidateStem + FString::Printf(TEXT("_%d"), Suffix);
		if (FPackageName::IsValidLongPackageName(Candidate) && !IsOccupied(Candidate))
		{
			return Candidate;
		}
	}
	return FString();
}

bool BuildImportedAssetDestinationPlan(
	const FlilToonUnityPackageImportContext& Context,
	TMap<FString, FPlannedAssetDestination>& OutDestinations,
	FString& OutError)
{
	OutDestinations.Reset();
	OutError.Reset();

	struct FDestinationRequest
	{
		const FUnityPackageFileEntry* Entry = nullptr;
		FString ObjectName;
		FString PackageName;
		const TCHAR* Role = nullptr;
	};
	TArray<FDestinationRequest> Requests;
	TMap<FString, int32> RequestCountByPackageName;

	auto AddRequest = [&Context, &Requests, &RequestCountByPackageName, &OutError](
		const FUnityPackageFileEntry& Entry,
		const FString& RequestedObjectName,
		const FString& FallbackSubPath,
		const TCHAR* Role)
	{
		if (Entry.UnityGuid.IsEmpty())
		{
			OutError = FString::Printf(TEXT("Importable Unity entry has no GUID: %s."), *Entry.UnityPath);
			return false;
		}

		FDestinationRequest& Request = Requests.AddDefaulted_GetRef();
		Request.Entry = &Entry;
		Request.Role = Role;
		Request.ObjectName = MakeSafeObjectName(RequestedObjectName);
		Request.PackageName = Context.DestinationRoot /
			MakeUnitySourceSubPath(Context, Entry, FallbackSubPath) /
			Request.ObjectName;
		Request.PackageName.ReplaceInline(TEXT("//"), TEXT("/"));
		if (!FPackageName::IsValidLongPackageName(Request.PackageName))
		{
			OutError = FString::Printf(TEXT("Planned import destination is invalid for %s: %s."), *Entry.UnityPath, *Request.PackageName);
			return false;
		}
		++RequestCountByPackageName.FindOrAdd(Request.PackageName.ToLower());
		return true;
	};

	for (const FUnityPackageFileEntry& Entry : Context.Entries)
	{
		if (Entry.AssetTempFilename.IsEmpty())
		{
			continue;
		}
		const FString BaseName = FPaths::GetBaseFilename(Entry.UnityPath);
		if (IsTextureExtension(Entry.Extension))
		{
			if (!AddRequest(Entry, BaseName, TEXT("Textures"), TEXT("Texture")))
			{
				return false;
			}
		}
		else if (Entry.Extension == TEXT("fbx"))
		{
			if (!AddRequest(Entry, BaseName, TEXT("Meshes"), TEXT("FbxMesh")))
			{
				return false;
			}
		}
	}

	// A Unity path keeps its extension, so "Fur (1).jpg" and "Fur (1).png" can share a folder;
	// an Unreal name has none, and sanitization can merge other names too. Every file of such
	// a group takes its extension, then a number, in entry order. Names no other file wants are
	// reserved first and never change.
	TSet<FString> ReservedPackageNames;
	for (const TPair<FString, int32>& Pair : RequestCountByPackageName)
	{
		if (Pair.Value == 1)
		{
			ReservedPackageNames.Add(Pair.Key);
		}
	}

	for (const FDestinationRequest& Request : Requests)
	{
		const FUnityPackageFileEntry& Entry = *Request.Entry;
		const FString DestinationKey = MakePlannedAssetDestinationKey(Entry.UnityGuid, Request.ObjectName);
		if (OutDestinations.Contains(DestinationKey))
		{
			OutError = FString::Printf(TEXT("Duplicate planned destination key for Unity GUID %s and object %s."), *Entry.UnityGuid, *Request.ObjectName);
			return false;
		}

		FString ObjectName = Request.ObjectName;
		FString PackageName = Request.PackageName;
		if (RequestCountByPackageName.FindChecked(Request.PackageName.ToLower()) > 1)
		{
			const FString PackagePath = FPackageName::GetLongPackagePath(Request.PackageName);
			const FString ExtensionName = MakeSafeObjectName(Request.ObjectName + TEXT("_") + Entry.Extension);
			ObjectName = ExtensionName;
			for (int32 Suffix = 1; ReservedPackageNames.Contains((PackagePath / ObjectName).ToLower()); ++Suffix)
			{
				ObjectName = ExtensionName + FString::Printf(TEXT("_%d"), Suffix);
			}
			PackageName = PackagePath / ObjectName;
			ReservedPackageNames.Add(PackageName.ToLower());
		}

		FPlannedAssetDestination& Destination = OutDestinations.Add(DestinationKey);
		Destination.UnityGuid = Entry.UnityGuid;
		Destination.UnityPath = Entry.UnityPath;
		Destination.Role = Request.Role;
		Destination.PackageName = PackageName;
		Destination.ObjectName = ObjectName;
		if (ObjectName != Request.ObjectName)
		{
			Destination.RequestedPackageName = Request.PackageName;
		}
	}
	return true;
}

namespace
{
bool IsImportDestinationRootOccupied(const FString& DestinationRoot)
{
	if (!FPackageName::IsValidLongPackageName(DestinationRoot))
	{
		return true;
	}

	IAssetRegistry& AssetRegistry = FAssetRegistryModule::GetRegistry();
	TArray<FString> PathsToScan;
	PathsToScan.Add(DestinationRoot);
	AssetRegistry.ScanPathsSynchronous(PathsToScan, false, false);
	TArray<FAssetData> Assets;
	return AssetRegistry.GetAssetsByPath(FName(*DestinationRoot), Assets, true, false) && Assets.Num() > 0;
}

} // namespace

void FinalizeImportResultContract(
	UE::lilToon::UnityPackage::FImportResult& Result,
	bool bOperationCanceled,
	UObject* CandidatePrimaryAsset)
{
	Result.Status = bOperationCanceled
		? UE::lilToon::UnityPackage::EImportStatus::Canceled
		: (CandidatePrimaryAsset && Result.Error.IsEmpty()
			? UE::lilToon::UnityPackage::EImportStatus::Succeeded
			: UE::lilToon::UnityPackage::EImportStatus::Failed);
	if (Result.Status == UE::lilToon::UnityPackage::EImportStatus::Succeeded && Result.Report)
	{
		for (const FlilToonUnityPackageDiagnostic& Diagnostic : Result.Report->Diagnostics)
		{
			if (Diagnostic.Severity >= ElilToonUnityPackageDiagnosticSeverity::Warning)
			{
				Result.Status = UE::lilToon::UnityPackage::EImportStatus::PartiallySucceeded;
				break;
			}
		}
	}
	Result.PrimaryAsset = Result.IsSuccess() ? CandidatePrimaryAsset : nullptr;
}

namespace
{

void ReleaseCommittedObjectReferences(
	FlilToonUnityPackageImportContext& Context,
	UlilToonUnityPackageImportReport* PreservedReport)
{
	Context.Report = PreservedReport;
	Context.Session = nullptr;
	Context.AvatarDescriptor = nullptr;
	Context.ImportedAssetsByGuid.Reset();
	Context.TexturesByGuid.Reset();
	Context.TextureCubesByGuid.Reset();
	Context.ImportedSkeletalMeshSourceGraphsBySkeletalMesh.Reset();
	Context.SkeletalMeshesByGuid.Reset();
	Context.SerializedMeshesByRenderer.Reset();
	Context.SerializedMeshMorphChannels.Reset();
	Context.SerializedMeshInitialPoses.Reset();
	Context.InitialStateAnimationsByMesh.Reset();
	Context.StaticMeshesByGuid.Reset();
	Context.SerializedStaticMeshesByReference.Reset();
	Context.AnimationSequencesByGuid.Reset();
	Context.AnimatorImportData.Reset();
	Context.AnimationReferenceResolver.Reset();
	Context.MaterialsByGuid.Reset();
	Context.MaterialsByName.Reset();
	Context.MaterialsByObjectKey.Reset();
	Context.ModelGeneratedMaterialsByGuid.Reset();
	Context.UEStandardMaterialsByGuid.Reset();
	Context.UEStandardMaterialsBylilToonMaterial.Reset();
	Context.AssignedSkeletalMeshAssetMaterials.Reset();
	Context.AssignedStaticMeshAssetMaterials.Reset();
	Context.FinalizedRenderMaterials.Reset();
	Context.InvisibleMaterial = nullptr;
	Context.UnityDefaultMaterial = nullptr;
	Context.NiagaraSystemsByParticleKey.Reset();
	Context.ExternalReferences.Reset();
	Context.ResetCreatedAssets(PreservedReport);
}

class FCreatedAssetJournal
{
public:
	struct FRollbackResult
	{
		int32 DeletedAssetCount = 0;
		TArray<FString> ResidualAssetPaths;
	};

	explicit FCreatedAssetJournal(const FString& DestinationRoot)
	{
		if (!FPackageName::IsValidLongPackageName(DestinationRoot))
		{
			return;
		}

		DestinationPath = FName(*DestinationRoot);
		IAssetRegistry& AssetRegistry = FAssetRegistryModule::GetRegistry();
		TArray<FString> PathsToScan;
		PathsToScan.Add(DestinationRoot);
		AssetRegistry.ScanPathsSynchronous(PathsToScan, false, false);

		TArray<FAssetData> ExistingAssets;
		AssetRegistry.GetAssetsByPath(DestinationPath, ExistingAssets, true, false);
		for (const FAssetData& AssetData : ExistingAssets)
		{
			ExistingAssetPaths.Add(AssetData.GetSoftObjectPath());
		}
	}

	void AppendNewRegistryAssets(TArray<UObject*>& OutAssets) const
	{
		if (DestinationPath.IsNone())
		{
			return;
		}

		TArray<FAssetData> CurrentAssets;
		FAssetRegistryModule::GetRegistry().GetAssetsByPath(DestinationPath, CurrentAssets, true, false);
		for (const FAssetData& AssetData : CurrentAssets)
		{
			if (ExistingAssetPaths.Contains(AssetData.GetSoftObjectPath()))
			{
				continue;
			}
			if (UObject* Asset = AssetData.GetAsset())
			{
				OutAssets.AddUnique(Asset);
			}
		}
	}

	FRollbackResult Rollback(
		FlilToonUnityPackageImportContext& Context,
		UlilToonUnityPackageImportReport* PreservedReport) const
	{
		AppendNewRegistryAssets(Context.CreatedAssets);
		TArray<UObject*> AssetsToDelete;
		for (UObject* Asset : Context.CreatedAssets)
		{
			if (!IsValid(Asset) || Asset == PreservedReport || ExistingAssetPaths.Contains(FSoftObjectPath(Asset)))
			{
				continue;
			}
			if (UWorld* World = Cast<UWorld>(Asset)) { World->DestroyWorld(false); }
			AssetsToDelete.AddUnique(Asset);
		}
		// Placeholders this import created live outside the destination root.
		const TArray<FSoftObjectPath> CreatedStubPaths = GetCreatedUnityReferenceStubPaths(Context);

		ReleaseCommittedObjectReferences(Context, PreservedReport);
		FRollbackResult Result;
		Result.DeletedAssetCount = AssetsToDelete.Num() > 0
			? ObjectTools::DeleteObjectsUnchecked(AssetsToDelete)
			: 0;

		TArray<FAssetData> RemainingAssets;
		if (!DestinationPath.IsNone())
		{
			FAssetRegistryModule::GetRegistry().GetAssetsByPath(DestinationPath, RemainingAssets, true, false);
		}
		const FSoftObjectPath PreservedReportPath(PreservedReport);
		for (const FAssetData& AssetData : RemainingAssets)
		{
			const FSoftObjectPath AssetPath = AssetData.GetSoftObjectPath();
			if (!ExistingAssetPaths.Contains(AssetPath) && AssetPath != PreservedReportPath)
			{
				Result.ResidualAssetPaths.Add(AssetPath.ToString());
			}
		}
		for (const FSoftObjectPath& StubPath : CreatedStubPaths)
		{
			if (FAssetRegistryModule::GetRegistry().GetAssetByObjectPath(StubPath).IsValid())
			{
				Result.ResidualAssetPaths.AddUnique(StubPath.ToString());
			}
		}
		Result.ResidualAssetPaths.Sort();
		return Result;
	}

private:
	FName DestinationPath = NAME_None;
	TSet<FSoftObjectPath> ExistingAssetPaths;
};

} // namespace

}

using namespace UE::lilToon::UnityPackage::Private;

namespace
{
/** The progress window of one import phase and the cancel flag it raises. */
struct FImportProgressScope
{
	FImportProgressScope(float Work, const FString& SourcePackagePath, bool& bInOutCanceled)
		: SlowTask(
			Work,
			FText::Format(
				NSLOCTEXT("lilToonUE", "UnityPackageImportProgress", "Importing \"{0}\" ..."),
				FText::FromString(FPaths::GetBaseFilename(SourcePackagePath))))
		, bCanceled(bInOutCanceled)
	{
		SlowTask.Visibility = ESlowTaskVisibility::ForceVisible;
		SlowTask.MakeDialog(true);
	}

	bool Enter(float Work, const FText& Message)
	{
		// EnterProgressFrame already pumps and throttles the slow-task UI. Avoid
		// synchronous feedback-context refreshes on every imported asset.
		SlowTask.EnterProgressFrame(FMath::Max(Work, 0.0f), Message);
		if (SlowTask.ShouldCancel())
		{
			bCanceled = true;
			return false;
		}
		return true;
	}

	FScopedSlowTask SlowTask;
	bool& bCanceled;
};

// Progress units of the two phases; an import that runs them back to back shows one bar.
constexpr float PrepareProgressWork = 32.0f;
constexpr float ExecuteProgressWork = 68.0f;

void LogPrepareStep(UE::lilToon::UnityPackage::FImportPlan& Plan, const TCHAR* Step)
{
	const double Now = FPlatformTime::Seconds();
	UE_LOG(LoglilToonUnityPackageImporter, Display, TEXT("ImportStep Prepare.%s seconds=%.6f"), Step, Now - Plan.PrepareStepStart);
	Plan.PrepareStepStart = Now;
}
}

/**
 * Reads, stages and parses the package. Creates no asset and reads none of the
 * DeferredImportOptions, so a caller may still change those before ExecuteImportPlan.
 */
static bool PrepareImportPlan(
	UE::lilToon::UnityPackage::FImportPlan& Plan,
	FlilToonImportProgress EnterProgressText,
	bool& bOutOperationCanceled,
	FString& OutError)
{
	const UE::lilToon::UnityPackage::FImportRequest& Request = Plan.Request;
	const FString& SourcePackagePath = Request.SourcePackagePath;
	UObject* ImportParent = Request.ImportParent;
	(void)Request.ImportName;

	Plan.Context = MakeUnique<FlilToonUnityPackageImportContext>();
	FlilToonUnityPackageImportContext& Context = *Plan.Context;

	Context.Options = Request.Options;
	Context.SourcePackagePath = SourcePackagePath;
	if (Context.Options.DestinationRoot.IsEmpty())
	{
		Context.Options.DestinationRoot = ImportParent ? ImportParent->GetPathName() : FString();
	}
	Context.DestinationRoot = FPackageName::IsValidLongPackageName(Context.Options.DestinationRoot) ? Context.Options.DestinationRoot : MakeDefaultDestinationRoot(SourcePackagePath);
	Context.Report = NewObject<UlilToonUnityPackageImportReport>(GetTransientPackage());
	if (const UlilToonRendererSettings* Settings = GetDefault<UlilToonRendererSettings>())
	{
		Context.ProjectRenderPipeline = Settings->RenderPipeline;
		Context.ReferenceIlluminanceLux = Settings->ReferenceIlluminanceLux;
		Context.SourceUnityColorSpace = Settings->UnityPackageFallbackSourceColorSpace;
		Context.bPreferGammaFallbackWhenProjectSettingsMissing = Settings->bUnityPackagePreferGammaFallbackWhenProjectSettingsMissing;
	}

	auto EnterProgress = [&EnterProgressText](float Work, const TCHAR* Message)
	{
		return EnterProgressText(Work, FText::FromString(Message));
	};

	Plan.PrepareStart = FPlatformTime::Seconds();
	Plan.PrepareStepStart = Plan.PrepareStart;
	TArray<uint8> TarBytes;
	FString Error;
	if (!EnterProgress(1.0f, TEXT("Preparing unitypackage import")))
	{
		return false;
	}
	if (!EnterProgress(7.0f, TEXT("Reading unitypackage")))
	{
		return false;
	}
	if (!InflateUnityPackage(SourcePackagePath, TarBytes, Context.PackageHash, Error))
	{
		OutError = Error;
		return false;
	}
	LogPrepareStep(Plan, TEXT("Inflate"));

	Context.WorkRoot = MakeUnityPackageImportTempWorkRoot(Context.PackageHash);
	if (!ParseUnityPackageTar(Context, TarBytes, EnterProgressText, 8.0f))
	{
		OutError = bOutOperationCanceled
			? TEXT("unitypackage import was canceled while parsing the manifest.")
			: TEXT("unitypackage manifest parsing failed.");
		return false;
	}
	// Parsed asset payloads now live in the plan; release the duplicate tar
	// backing store before staging individual files.
	TarBytes.Reset();
	TarBytes.Shrink();
	LogPrepareStep(Plan, TEXT("Tar"));

	Context.UnitySourceRoot = InferUnityPackageSourceRoot(Context);
	Context.DestinationRoot = CombineDestinationRootWithUnitySourceRoot(Context.Options.DestinationRoot, Context.UnitySourceRoot, Context.SourcePackagePath);
	Plan.RequestedDestinationRoot = Context.DestinationRoot;
	Context.RequestedDestinationRoot = Context.DestinationRoot;
	if (!ExtractAssetsToTemp(Context, EnterProgressText, 8.0f))
	{
		OutError = bOutOperationCanceled
			? TEXT("unitypackage import was canceled while staging source files.")
			: TEXT("unitypackage source-file staging failed.");
		return false;
	}
	LogPrepareStep(Plan, TEXT("Extract"));

	if (!ParseUnityYamlSources(Context, EnterProgressText, 8.0f))
	{
		OutError = bOutOperationCanceled
			? TEXT("unitypackage import was canceled while parsing Unity YAML.")
			: TEXT("Unity YAML parsing failed.");
		return false;
	}
	LogPrepareStep(Plan, TEXT("Yaml"));
	return true;
}

/** Validates the prepared plan against the project as it is now, then creates the assets. */
static UObject* ExecuteImportPlan(
	UE::lilToon::UnityPackage::FImportPlan& Plan,
	FlilToonImportProgress EnterProgressText,
	bool& bOutOperationCanceled,
	TArray<UObject*>& OutCreatedAssets,
	FString& OutError,
	UlilToonUnityPackageImportReport*& OutReport,
	bool& bOutMayHaveModifiedExistingAssets,
	TArray<UPackage*>& OutModifiedReferencePackages)
{
	FlilToonUnityPackageImportContext& Context = *Plan.Context;
	auto EnterProgress = [&EnterProgressText](float Work, const TCHAR* Message)
	{
		return EnterProgressText(Work, FText::FromString(Message));
	};

	// Only the stages that create assets read the Animator inventory, and it depends on the
	// package entries alone, so it is built here from the options the import finally runs with.
	if (Context.Options.bImportUnityAnimationClips && Context.Options.bImportUnityAnimatorGraphs)
	{
		if (!EnterProgressText(0, NSLOCTEXT("lilToonUE", "ReadUnityAnimatorSources", "Reading Unity Animator graphs")))
		{
			OutError = TEXT("unitypackage import was canceled while reading Unity Animator graphs.");
			return nullptr;
		}
		Context.UnityAnimatorSources = MakeShared<FUnityAnimatorSourceInventory>(ParseUnityAnimatorSources(Context));
		LogPrepareStep(Plan, TEXT("AnimatorSources"));
	}
	const FString SafeDestinationRoot = ResolveCollisionFreeSafeDestinationRoot(
		Plan.RequestedDestinationRoot,
		Context.SourcePackagePath,
		Context.PackageHash,
		[](const FString& Candidate) { return IsImportDestinationRootOccupied(Candidate); });
	if (SafeDestinationRoot.IsEmpty())
	{
		OutError = TEXT("Safe import could not reserve a collision-free destination root.");
		return nullptr;
	}
	Plan.bUsesIsolatedSafeDestinationRoot = !SafeDestinationRoot.Equals(Plan.RequestedDestinationRoot, ESearchCase::CaseSensitive);
	Context.DestinationRoot = SafeDestinationRoot;
	if (!BuildImportedAssetDestinationPlan(Context, Plan.PlannedImportedAssetDestinations, Plan.ValidationError))
	{
		OutError = Plan.ValidationError;
		return nullptr;
	}
	Context.PlannedImportedAssetDestinations = Plan.PlannedImportedAssetDestinations;
	if (!ValidateImportPlan(Context, Plan.ValidationError))
	{
		OutError = Plan.ValidationError;
		return nullptr;
	}
	TStrongObjectPtr<UMaterial> SharedParent(::lilToon::Editor::LoadUEStandardParentMaterial(OutError));
	if (!SharedParent.IsValid())
	{
		return nullptr;
	}

	// Asset mutation starts here. Everything above is read/parse/resolve/validate
	// work against staged files and a transient report only.
	FCreatedAssetJournal CreatedAssetJournal(Context.DestinationRoot);
	InitializeDataAssets(Context);
	bOutMayHaveModifiedExistingAssets = false;
	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Info,
		TEXT("UnitySourceRootSelected"),
		FString::Printf(
			TEXT("Unity source root '%s' maps to destination root '%s'."),
			Context.UnitySourceRoot.IsEmpty() ? TEXT("<package root>") : *Context.UnitySourceRoot,
			*Context.DestinationRoot));
	{
		const FString SharedReferenceNote = Context.Options.bResolveReferencesAcrossImports
			? FString::Printf(
				TEXT(" Only unedited placeholders under the Unity Reference Root '%s' whose assets this import provides are replaced with redirectors."),
				*Context.Options.UnityReferenceRoot)
			: FString();
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Info,
			TEXT("ExistingAssetsProtected"),
			(Plan.bUsesIsolatedSafeDestinationRoot
				? FString::Printf(
					TEXT("Preflight found existing assets under '%s' and reserved collision-free root '%s'. No asset that existed before this import will be modified."),
					*Plan.RequestedDestinationRoot,
					*Context.DestinationRoot)
				: FString::Printf(
					TEXT("Preflight confirmed destination root '%s' is empty. No asset that existed before this import will be modified."),
					*Context.DestinationRoot)) + SharedReferenceNote);
	}
	{
		TMap<FString, int32> PlannedCountsByRole;
		TArray<const FPlannedAssetDestination*> RenamedDestinations;
		for (const TPair<FString, FPlannedAssetDestination>& Pair : Plan.PlannedImportedAssetDestinations)
		{
			++PlannedCountsByRole.FindOrAdd(Pair.Value.Role);
			if (!Pair.Value.RequestedPackageName.IsEmpty())
			{
				RenamedDestinations.Add(&Pair.Value);
			}
		}
		TArray<FString> RoleCounts;
		for (const TPair<FString, int32>& Pair : PlannedCountsByRole)
		{
			RoleCounts.Add(FString::Printf(TEXT("%s=%d"), *Pair.Key, Pair.Value));
		}
		RoleCounts.Sort();
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Info,
			TEXT("ImportedAssetDestinationPlan"),
			FString::Printf(
				TEXT("Preflight fixed %d AssetImportTask destinations (%s), renamed=%d, collision action=CreateNew. Generated materials/textures/Niagara/Blueprint/report assets use unique destinations."),
				Plan.PlannedImportedAssetDestinations.Num(),
				*FString::Join(RoleCounts, TEXT(", ")),
				RenamedDestinations.Num()));
		RenamedDestinations.Sort([](const FPlannedAssetDestination& A, const FPlannedAssetDestination& B)
		{
			return A.PackageName.Compare(B.PackageName, ESearchCase::IgnoreCase) < 0;
		});
		for (const FPlannedAssetDestination* Destination : RenamedDestinations)
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Info,
				TEXT("ImportedAssetDestinationRenamed"),
				FString::Printf(
					TEXT("'%s' shares the Unreal name '%s' with other files in the package; imported as '%s'."),
					*Destination->UnityPath,
					*Destination->RequestedPackageName,
					*Destination->PackageName),
				Destination->UnityGuid,
				Destination->UnityPath);
		}
	}
	CaptureRendererSettingsSummary(Context);
	auto AbortCommittedImport = [&Context, &CreatedAssetJournal, &OutCreatedAssets, &OutError, &OutReport, &bOutOperationCanceled, &bOutMayHaveModifiedExistingAssets](const FString& Reason) -> UObject*
	{
		const bool bPreserveFailureReport = !bOutOperationCanceled;
		UlilToonUnityPackageImportReport* PreservedReport = bPreserveFailureReport ? Context.Report.Get() : nullptr;
		if (PreservedReport)
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Critical,
				TEXT("ImportRolledBack"),
				Reason);
		}
		for (int32 Index = Context.RollbackActions.Num() - 1; Index >= 0; --Index) { Context.RollbackActions[Index](); }
		Context.RollbackActions.Reset();
		const FCreatedAssetJournal::FRollbackResult RollbackResult = CreatedAssetJournal.Rollback(Context, PreservedReport);
		if (RollbackResult.ResidualAssetPaths.Num() > 0)
		{
			bOutMayHaveModifiedExistingAssets = true;
			const FString ResidualList = FString::Join(RollbackResult.ResidualAssetPaths, TEXT(", "));
			OutError = FString::Printf(TEXT("%s Rollback left assets behind: %s"), *Reason, *ResidualList);
			if (PreservedReport)
			{
				AddDiagnostic(
					Context,
					ElilToonUnityPackageDiagnosticSeverity::Critical,
					TEXT("RollbackIncomplete"),
					OutError);
			}
		}
		UE_LOG(
			LoglilToonUnityPackageImporter,
			Warning,
			TEXT("Unity package import rolled back %d newly-created assets: %s"),
			RollbackResult.DeletedAssetCount,
			*Reason);
		if (OutError.IsEmpty())
		{
			OutError = Reason;
		}
		OutCreatedAssets = Context.CreatedAssets;
		OutReport = PreservedReport;
		return nullptr;
	};
	ApplyUnityPackageColorSpaceFallbackPolicy(Context);
	if (!Context.bSourceUnityColorSpaceDetectedFromProjectSettings)
	{
		AddDiagnosticWithActions(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Info,
			TEXT("UnityProjectColorSpaceFallback"),
			FString::Printf(
				TEXT("Unity ProjectSettings color space was not included in the package; imported materials use fallback source color space: %s."),
				Context.SourceUnityColorSpace == ElilToonSourceUnityColorSpace::Gamma ? TEXT("Gamma") : TEXT("Linear")),
			{
				TEXT("For Unity 2022.3 BRP comparison, check the source project Player > Other Settings > Color Space."),
				TEXT("If the source Unity project uses Gamma, set lilToon Renderer > Importer > Unity Package > UnityPackageFallbackSourceColorSpace to Gamma and reimport."),
				TEXT("If the source Unity project uses Linear, keep Linear.")
			},
			FString(),
			FString());
	}
	if (Context.Session)
	{
		Context.Session->ImportOptionsJson = FString::Printf(
			TEXT("{\"bImportMorphTargets\":%s,\"bTranslateMaterials\":%s,\"bCreatePreviewBlueprint\":%s,\"bCreateHumanoidRetargetAssets\":%s,\"bCreateHumanoidControlRig\":%s,\"bCreateSecondaryMotionControlRig\":%s,\"SecondaryMotionConverter\":\"%s\",\"bImportUnityAnimationClips\":%s,\"bImportUnityAnimatorGraphs\":%s,\"bCreateUnityAnimatorBlueprints\":%s,\"bImportUnityParticleSystems\":%s,\"bCreateQueryCollision\":%s,\"bAssignImportedAnimationToBlueprint\":false,\"SourceUnityColorSpace\":\"%s\",\"bPreferGammaFallbackWhenProjectSettingsMissing\":%s,\"bSourceUnityColorSpaceDetectedFromProjectSettings\":%s}"),
			Context.Options.bImportMorphTargets ? TEXT("true") : TEXT("false"),
			Context.Options.bTranslateMaterials ? TEXT("true") : TEXT("false"),
			Context.Options.bCreatePreviewBlueprint ? TEXT("true") : TEXT("false"),
				Context.Options.bCreateHumanoidRetargetAssets ? TEXT("true") : TEXT("false"),
			Context.Options.bCreateHumanoidControlRig ? TEXT("true") : TEXT("false"),
			Context.Options.bCreateSecondaryMotionControlRig ? TEXT("true") : TEXT("false"),
			GetSecondaryMotionConverterName(Context.Options.SecondaryMotionConverter),
			Context.Options.bImportUnityAnimationClips ? TEXT("true") : TEXT("false"),
			Context.Options.bImportUnityAnimatorGraphs ? TEXT("true") : TEXT("false"),
			Context.Options.bCreateUnityAnimatorBlueprints ? TEXT("true") : TEXT("false"),
			Context.Options.bImportUnityParticleSystems ? TEXT("true") : TEXT("false"),
			Context.Options.bCreateQueryCollision ? TEXT("true") : TEXT("false"),
			Context.SourceUnityColorSpace == ElilToonSourceUnityColorSpace::Gamma ? TEXT("Gamma") : TEXT("Linear"),
			Context.bPreferGammaFallbackWhenProjectSettingsMissing ? TEXT("true") : TEXT("false"),
			Context.bSourceUnityColorSpaceDetectedFromProjectSettings ? TEXT("true") : TEXT("false"));
		TSharedPtr<FJsonObject> ImportJson;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Context.Session->ImportOptionsJson);
		if (FJsonSerializer::Deserialize(Reader, ImportJson) && ImportJson.IsValid())
		{
			ImportJson->SetStringField(TEXT("SourceRenderPipeline"), GetEnumValueName(StaticEnum<ElilToonMaterialRenderPipeline>(), static_cast<int64>(Context.SourceRenderPipeline)));
			ImportJson->SetStringField(TEXT("SourceRenderPipelineAssetGuid"), Context.SourceRenderPipelineAssetGuid);
			ImportJson->SetStringField(TEXT("SourceRenderPipelineDetection"), Context.SourceRenderPipelineDetection);
			ImportJson->SetBoolField(TEXT("bSourceLightsUseLinearIntensity"), Context.bSourceLightsUseLinearIntensity);
			ImportJson->SetBoolField(TEXT("bSourceLightsUseLinearIntensityDetected"), Context.bSourceLightsUseLinearIntensityDetected);
			ImportJson->SetNumberField(TEXT("ReferenceIlluminanceLux"), Context.ReferenceIlluminanceLux);
			ImportJson->SetBoolField(TEXT("bResolveReferencesAcrossImports"), Context.Options.bResolveReferencesAcrossImports);
			ImportJson->SetStringField(TEXT("UnityReferenceRoot"), Context.Options.UnityReferenceRoot);
			Context.Session->ImportOptionsJson.Reset();
			const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Context.Session->ImportOptionsJson);
			FJsonSerializer::Serialize(ImportJson.ToSharedRef(), Writer);
		}
		Context.Session->MarkPackageDirty();
	}

	LogPrepareStep(Plan, TEXT("Plan"));
	UE_LOG(LoglilToonUnityPackageImporter, Display, TEXT("ImportStage Prepare seconds=%.6f"), FPlatformTime::Seconds() - Plan.PrepareStart);
	const auto RunTimedStage = [&](const TCHAR* Stage, TFunctionRef<bool()> Work)
	{
		const double Start = FPlatformTime::Seconds();
		const bool bSucceeded = Work();
		UE_LOG(LoglilToonUnityPackageImporter, Display, TEXT("ImportStage %s seconds=%.6f succeeded=%d animatorGraphs=%d"),
			Stage, FPlatformTime::Seconds() - Start, bSucceeded,
			Context.Options.bImportUnityAnimationClips && Context.Options.bImportUnityAnimatorGraphs);
		if (!bSucceeded && !bOutOperationCanceled)
		{
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Error, TEXT("ImportStageIncomplete"),
				FString::Printf(TEXT("%s did not complete. Completed assets are retained; independent stages will continue."), Stage));
		}
		return !bOutOperationCanceled;
	};
	PrepareUnityShaderConversions(Context);
	if (!RunTimedStage(TEXT("Textures"), [&] { return ImportTextureAssets(Context, EnterProgressText, 20.0f); }))
	{
		return AbortCommittedImport(TEXT("Texture import did not complete."));
	}
	if (!RunTimedStage(TEXT("Niagara"), [&] { return CreateNiagaraAssets(Context, EnterProgressText, 4.0f); }))
	{
		return AbortCommittedImport(TEXT("Niagara asset creation did not complete."));
	}
	if (!RunTimedStage(TEXT("FBX"), [&] { return ImportFbxAssets(Context, EnterProgressText, 18.0f); }))
	{
		return AbortCommittedImport(TEXT("FBX import did not complete."));
	}
	if (!RunTimedStage(TEXT("SerializedMeshes"), [&] { return ImportUnitySerializedMeshes(Context, EnterProgressText, 0.0f); }))
	{
		return AbortCommittedImport(TEXT("Import was canceled while creating serialized meshes."));
	}
	if (!RunTimedStage(TEXT("Retarget"), [&] { return CreateUnityHumanoidRetargetAssets(Context, EnterProgressText, 0.0f); }))
	{
		return AbortCommittedImport(TEXT("Humanoid retarget asset creation did not complete."));
	}
	if (!RunTimedStage(TEXT("ControlRig"), [&] { return CreateUnityHumanoidControlRigAssets(Context, EnterProgressText); }))
	{
		return AbortCommittedImport(TEXT("Humanoid Control Rig creation did not complete."));
	}
	if (!RunTimedStage(TEXT("Materials"), [&] { return CreateMaterialAssets(Context, EnterProgressText, 8.0f); }))
	{
		return AbortCommittedImport(TEXT("Material creation did not complete."));
	}
	if (!RunTimedStage(TEXT("AnimationClips"), [&] { return ImportUnityAnimationClipAssets(Context, EnterProgressText, 7.0f); }))
	{
		return AbortCommittedImport(TEXT("Unity animation import did not complete."));
	}
	if (!RunTimedStage(TEXT("AnimatorGraphs"), [&] { return ImportUnityAnimatorAssets(Context, EnterProgressText, 1.0f); }))
	{
		return AbortCommittedImport(TEXT("Unity Animator graph generation did not complete."));
	}
	if (!RunTimedStage(TEXT("SecondaryMotion"), [&] { return ImportUnitySecondaryMotionAssets(Context, EnterProgressText); }))
	{
		return AbortCommittedImport(TEXT("Secondary motion import did not complete."));
	}
	if (!EnterProgress(2.0f, TEXT("Writing import report")))
	{
		return AbortCommittedImport(TEXT("Import was canceled before writing the report."));
	}
	FinalizeDescriptor(Context);

	PrepareUnityHierarchyMaterialSlots(Context);
	const double PreviewStart = FPlatformTime::Seconds();
	TArray<UBlueprint*> Blueprints = CreatePreviewBlueprints(Context, EnterProgressText, 7.0f, bOutOperationCanceled);
	FinalizeUnityStatePresetBindings(Context, Blueprints);
	TArray<UWorld*> Worlds;
	if (!bOutOperationCanceled) { Worlds = CreateUnitySceneLevels(Context, EnterProgressText, 0.0f, bOutOperationCanceled); }
	UE_LOG(LoglilToonUnityPackageImporter, Display, TEXT("ImportStage PreviewBlueprints seconds=%.6f animatorGraphs=%d"),
		FPlatformTime::Seconds() - PreviewStart,
		Context.Options.bImportUnityAnimationClips && Context.Options.bImportUnityAnimatorGraphs);
	if (bOutOperationCanceled)
	{
		return AbortCommittedImport(TEXT("Import was canceled while creating preview Blueprints or Scene Levels."));
	}

	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Info,
		TEXT("ImportSummary"),
		FString::Printf(
			TEXT("unitypackage import complete: entries=%d, textures=%d, skeletalMeshes=%d, staticMeshGroups=%d, lilToonMaterials=%d, ueStandardMaterials=%d, prefabRenderers=%d, particleSystems=%d, niagaraSystems=%d"),
			Context.Entries.Num(),
			Context.TexturesByGuid.Num(),
			Context.SkeletalMeshesByGuid.Num(),
			Context.StaticMeshesByGuid.Num(),
			Context.MaterialsByGuid.Num(),
			Context.UEStandardMaterialsByGuid.Num(),
			Context.PrefabRenderers.Num(),
			Context.ParticleSystems.Num(),
			Context.NiagaraSystemsByParticleKey.Num()));

	{
		const int32 GuessedSlots = Context.ReportedGuessedMaterialSlots.Num();
		const FString Message = GuessedSlots == 0
			? FString(TEXT("Every material slot was decided by Unity's rules (no MaterialSlotGuessed)."))
			: FString::Printf(
				TEXT("%d material slot(s) were filled by guessing because Unity's rules did not decide them; see the MaterialSlotGuessed entries for each slot and why."),
				GuessedSlots);
		AddDiagnostic(
			Context,
			GuessedSlots == 0 ? ElilToonUnityPackageDiagnosticSeverity::Info : ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("MaterialSlotResolution"),
			Message);
		UE_LOG(LoglilToonUnityPackageImporter, Display, TEXT("MaterialSlotResolution: %s"), *Message);
	}

	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Info,
		TEXT("AnimationImportSummary"),
		FString::Printf(
			TEXT("animation import complete: unityClips=%d, animationAssetGroups=%d"),
			Context.UnityAnimationClips.Num(),
			Context.AnimationSequencesByGuid.Num()));

	if (!EnterProgress(1.0f, TEXT("Finishing import")))
	{
		return AbortCommittedImport(TEXT("Import was canceled while finishing."));
	}
	CreatedAssetJournal.AppendNewRegistryAssets(Context.CreatedAssets);
	OutCreatedAssets = Context.CreatedAssets;
	OutReport = Context.Report.Get();
	const bool bHasContent = Context.CreatedAssets.ContainsByPredicate([&Context](UObject* Asset)
	{
		return IsValid(Asset) && Asset->IsAsset() && Asset != Context.Report &&
			Asset != Context.Session && Asset != Context.AvatarDescriptor && !IsUnityReferenceStub(Asset);
	});
	if (!bHasContent)
	{
		OutError = TEXT("No supported content assets were imported. See the Import Report for individual failures and skipped dependencies.");
		return nullptr;
	}
	// Every stage succeeded, so nothing below needs a rollback.
	FinalizeExternalUnityReferences(Context, OutModifiedReferencePackages);
	// Placeholders are saved with the reference packages, outside AssetTools' selection.
	OutCreatedAssets.RemoveAll([](UObject* Asset) { return IsUnityReferenceStub(Asset); });
	TArray<UObject*> NewAssets;
	CreatedAssetJournal.AppendNewRegistryAssets(NewAssets);
	RegisterUnitySceneSaveDependencies(NewAssets, Context.Report);
	if (!Worlds.IsEmpty()) { return Worlds[0]; }
	return Blueprints.Num() > 0 ? static_cast<UObject*>(Blueprints[0]) : static_cast<UObject*>(Context.Report);
}

static UObject* ImportUnityPackageInternal(
	const UE::lilToon::UnityPackage::FImportRequest& Request,
	bool& bOutOperationCanceled,
	TArray<UObject*>& OutCreatedAssets,
	FString& OutError,
	UlilToonUnityPackageImportReport*& OutReport,
	bool& bOutMayHaveModifiedExistingAssets,
	TArray<UPackage*>& OutModifiedReferencePackages)
{
	bOutOperationCanceled = false;
	OutCreatedAssets.Reset();
	OutError.Reset();
	OutReport = nullptr;
	bOutMayHaveModifiedExistingAssets = false;

	// Declared before the progress window: the staged files are deleted after it closes.
	UE::lilToon::UnityPackage::FImportPlan Plan;
	Plan.Request = Request;
	FImportProgressScope Progress(PrepareProgressWork + ExecuteProgressWork, Request.SourcePackagePath, bOutOperationCanceled);
	auto EnterProgressText = [&Progress](float Work, const FText& Message) { return Progress.Enter(Work, Message); };
	if (!PrepareImportPlan(Plan, EnterProgressText, bOutOperationCanceled, OutError))
	{
		return nullptr;
	}
	return ExecuteImportPlan(
		Plan,
		EnterProgressText,
		bOutOperationCanceled,
		OutCreatedAssets,
		OutError,
		OutReport,
		bOutMayHaveModifiedExistingAssets,
		OutModifiedReferencePackages);
}

/** What the import dialog shows, read from the importer's own parse of the package. */
static void BuildImportPreview(
	const UE::lilToon::UnityPackage::FImportPlan& Plan,
	UE::lilToon::UnityPackage::FImportPreview& OutPreview)
{
	const FlilToonUnityPackageImportContext& Context = *Plan.Context;
	OutPreview = UE::lilToon::UnityPackage::FImportPreview();
	OutPreview.SourceFileName = FPaths::GetCleanFilename(Context.SourcePackagePath);

	// The query ExecuteImportPlan makes. It reserves nothing, so the import repeats it.
	OutPreview.DestinationRoot = ResolveCollisionFreeSafeDestinationRoot(
		Plan.RequestedDestinationRoot,
		Context.SourcePackagePath,
		Context.PackageHash,
		[](const FString& Candidate) { return IsImportDestinationRootOccupied(Candidate); });
	OutPreview.bDestinationIsolated = !OutPreview.DestinationRoot.IsEmpty() &&
		!OutPreview.DestinationRoot.Equals(Plan.RequestedDestinationRoot, ESearchCase::CaseSensitive);

	for (const FUnityPackageFileEntry& Entry : Context.Entries)
	{
		if (!Entry.AssetTempFilename.IsEmpty())
		{
			// The files BuildImportedAssetDestinationPlan gives a destination.
			if (IsTextureExtension(Entry.Extension)) { ++OutPreview.Textures; }
			else if (Entry.Extension == TEXT("fbx")) { ++OutPreview.Models; }
		}
		if (!Entry.bHasAsset) { continue; }
		if (Entry.Extension == TEXT("prefab")) { ++OutPreview.Prefabs; }
		else if (IsUnitySceneEntry(Entry)) { ++OutPreview.Scenes; }
		else if (Entry.Extension == TEXT("controller") || Entry.Extension == TEXT("overridecontroller")) { ++OutPreview.AnimatorControllers; }
	}
	OutPreview.AnimationClips = Context.UnityAnimationClips.Num();

	for (const FUnityMaterialData& Material : Context.UnityMaterials)
	{
		if (Material.bGeneratedByModelImporter) { continue; }
		++OutPreview.Materials;
		// A search directory can only supply a shader asset: not a missing reference, not a built-in shader.
		if (!Material.ShaderGuid.IsEmpty() && !IsUnityBuiltinGuid(Material.ShaderGuid) && IsUnityMaterialShaderMissing(Material))
		{
			++OutPreview.MissingShaderMaterials;
		}
	}

	// The condition the Humanoid Control Rig and retarget builders start from.
	for (const TPair<FString, FUnityModelImportSettings>& Pair : Context.ModelImportSettingsByGuid)
	{
		if (Pair.Value.bHasAnimationType && Pair.Value.AnimationType == 3) { ++OutPreview.HumanoidModels; }
	}

	// The Prefabs and Scenes ImportUnitySecondaryMotionAssets finds components in.
	TSet<FString> SecondaryMotionSources;
	for (const FUnityPrefabObjectAliasData& Alias : Context.PrefabObjectAliases)
	{
		if (Alias.SecondaryMotion.bPresent && !Alias.bRemoved) { SecondaryMotionSources.Add(Alias.AssetGuid.ToLower()); }
	}
	OutPreview.SecondaryMotionSources = SecondaryMotionSources.Num();
}

namespace
{
void FinishImportResult(
	UE::lilToon::UnityPackage::FImportResult& Result,
	double ImportStart,
	bool bOperationCanceled,
	UObject* CandidatePrimaryAsset)
{
	UE_LOG(LoglilToonUnityPackageImporter, Display, TEXT("ImportStage Total seconds=%.6f canceled=%d"),
		FPlatformTime::Seconds() - ImportStart, bOperationCanceled);
	FinalizeImportResultContract(Result, bOperationCanceled, CandidatePrimaryAsset);
	if (!Result.IsSuccess() && Result.bMayHaveModifiedExistingAssets)
	{
		Result.Error += TEXT(" The rollback could not delete every asset this import created.");
	}
}
}

UE::lilToon::UnityPackage::FImportResult FlilToonUnityPackageImporter::ImportUnityPackage(
	const UE::lilToon::UnityPackage::FImportRequest& Request)
{
	UE::lilToon::UnityPackage::FImportResult Result;
	bool bOperationCanceled = false;
	const double ImportStart = FPlatformTime::Seconds();
	UObject* CandidatePrimaryAsset = ImportUnityPackageInternal(
		Request,
		bOperationCanceled,
		Result.CreatedAssets,
		Result.Error,
		Result.Report,
		Result.bMayHaveModifiedExistingAssets,
		Result.ModifiedReferencePackages);
	FinishImportResult(Result, ImportStart, bOperationCanceled, CandidatePrimaryAsset);
	return Result;
}

UE::lilToon::UnityPackage::FPreparedImport::FPreparedImport() = default;
UE::lilToon::UnityPackage::FPreparedImport::~FPreparedImport() = default;
UE::lilToon::UnityPackage::FPreparedImport::FPreparedImport(FPreparedImport&& Other) = default;
UE::lilToon::UnityPackage::FPreparedImport& UE::lilToon::UnityPackage::FPreparedImport::operator=(FPreparedImport&& Other) = default;

UE::lilToon::UnityPackage::FPreparedImport FlilToonUnityPackageImporter::PrepareImport(
	const UE::lilToon::UnityPackage::FImportRequest& Request,
	UE::lilToon::UnityPackage::FImportResult& OutResult)
{
	using namespace UE::lilToon::UnityPackage;
	OutResult = FImportResult();
	const double ImportStart = FPlatformTime::Seconds();
	FPreparedImport Prepared;
	TUniquePtr<FImportPlan> Plan = MakeUnique<FImportPlan>();
	Plan->Request = Request;
	bool bOperationCanceled = false;
	bool bPrepared = false;
	{
		// The progress window closes with this scope, before the caller opens a dialog.
		FImportProgressScope Progress(PrepareProgressWork, Request.SourcePackagePath, bOperationCanceled);
		bPrepared = PrepareImportPlan(
			*Plan,
			[&Progress](float Work, const FText& Message) { return Progress.Enter(Work, Message); },
			bOperationCanceled,
			OutResult.Error);
	}
	if (!bPrepared)
	{
		Plan.Reset();
		FinishImportResult(OutResult, ImportStart, bOperationCanceled, nullptr);
		return Prepared;
	}
	BuildImportPreview(*Plan, Prepared.Preview);
	Plan->PausedAt = FPlatformTime::Seconds();
	Prepared.Plan = MoveTemp(Plan);
	return Prepared;
}

UE::lilToon::UnityPackage::FImportResult FlilToonUnityPackageImporter::ExecuteImport(
	UE::lilToon::UnityPackage::FPreparedImport&& Prepared,
	const FlilToonUnityPackageImportOptions& Options)
{
	using namespace UE::lilToon::UnityPackage;
	FImportResult Result;
	TUniquePtr<FImportPlan> Plan = MoveTemp(Prepared.Plan);
	if (!Plan)
	{
		Result.Error = TEXT("No prepared unitypackage import to execute.");
		return Result;
	}
	for (bool FlilToonUnityPackageImportOptions::* const Option : DeferredImportOptions)
	{
		Plan->Request.Options.*Option = Options.*Option;
		Plan->Context->Options.*Option = Options.*Option;
	}

	// The timing lines measure the importer, not how long the caller's dialog was open.
	const double PausedSeconds = FPlatformTime::Seconds() - Plan->PausedAt;
	Plan->PrepareStart += PausedSeconds;
	Plan->PrepareStepStart += PausedSeconds;
	const double ImportStart = Plan->PrepareStart;

	bool bOperationCanceled = false;
	UObject* CandidatePrimaryAsset = nullptr;
	{
		FImportProgressScope Progress(ExecuteProgressWork, Plan->Request.SourcePackagePath, bOperationCanceled);
		CandidatePrimaryAsset = ExecuteImportPlan(
			*Plan,
			[&Progress](float Work, const FText& Message) { return Progress.Enter(Work, Message); },
			bOperationCanceled,
			Result.CreatedAssets,
			Result.Error,
			Result.Report,
			Result.bMayHaveModifiedExistingAssets,
			Result.ModifiedReferencePackages);
	}
	// As in a single-call import: staged files go after the progress window, before the total is logged.
	Plan.Reset();
	FinishImportResult(Result, ImportStart, bOperationCanceled, CandidatePrimaryAsset);
	return Result;
}
