#include "UnityAssetImportUtilities.h"

#include "UnityPackageDiagnostics.h"
#include "UnityPackageImportContext.h"
#include "UnityPackageImporterLog.h"
#include "UnityPackagePathResolver.h"

#include "AssetImportTask.h"
#include "Animation/AnimSequence.h"
#include "Animation/MorphTarget.h"
#include "Animation/Skeleton.h"
#include "EditorFramework/AssetImportData.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "InterchangeAssetImportData.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "SkeletalMeshTypes.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"

void RegisterImportedMorphTargetCurves(USkeletalMesh* SkeletalMesh)
{
	USkeleton* Skeleton = SkeletalMesh ? SkeletalMesh->GetSkeleton() : nullptr;
	if (!Skeleton)
	{
		return;
	}

	for (const TObjectPtr<UMorphTarget>& MorphTarget : SkeletalMesh->GetMorphTargets())
	{
		if (MorphTarget && !Skeleton->GetCurveMetaDataMorphTarget(MorphTarget->GetFName()))
		{
			// Mesh import must expose every morph even when no animation uses it.
			// Accumulation preserves material flags, linked bones and LOD settings.
			Skeleton->AccumulateCurveMetaData(MorphTarget->GetFName(), false, true);
		}
	}
}

void ApplyUnityMeshVertexPrecision(USkeletalMesh* SkeletalMesh)
{
	if (!SkeletalMesh)
	{
		return;
	}

	bool bChanged = false;
	for (int32 LODIndex = 0; LODIndex < SkeletalMesh->GetLODNum(); ++LODIndex)
	{
		const FSkeletalMeshLODInfo* Info = SkeletalMesh->GetLODInfo(LODIndex);
		bChanged |= Info && (!Info->BuildSettings.bUseHighPrecisionTangentBasis || !Info->BuildSettings.bUseFullPrecisionUVs);
	}
	if (!bChanged)
	{
		return;
	}

	// Rebuilds render data from the imported model when the scope ends.
	FUnityImportStepTimer Timer(TEXT("Mesh.PrecisionRebuild"));
	FScopedSkeletalMeshPostEditChange ScopedPostEditChange(SkeletalMesh);
	SkeletalMesh->PreEditChange(nullptr);
	for (int32 LODIndex = 0; LODIndex < SkeletalMesh->GetLODNum(); ++LODIndex)
	{
		if (FSkeletalMeshLODInfo* Info = SkeletalMesh->GetLODInfo(LODIndex))
		{
			Info->BuildSettings.bUseHighPrecisionTangentBasis = true;
			Info->BuildSettings.bUseFullPrecisionUVs = true;
		}
	}
}

void ApplyUnityMeshVertexPrecision(UStaticMesh* StaticMesh)
{
	if (!StaticMesh)
	{
		return;
	}

	bool bChanged = false;
	for (int32 LODIndex = 0; LODIndex < StaticMesh->GetNumSourceModels(); ++LODIndex)
	{
		FStaticMeshSourceModel& SourceModel = StaticMesh->GetSourceModel(LODIndex);
		bChanged |= !SourceModel.BuildSettings.bUseHighPrecisionTangentBasis || !SourceModel.BuildSettings.bUseFullPrecisionUVs;
		SourceModel.BuildSettings.bUseHighPrecisionTangentBasis = true;
		SourceModel.BuildSettings.bUseFullPrecisionUVs = true;
	}
	if (bChanged)
	{
		FUnityImportStepTimer Timer(TEXT("Mesh.PrecisionRebuild"));
		StaticMesh->Build(false);
		StaticMesh->MarkPackageDirty();
	}
}

void DetachDiscardedMorphTargets(
	FlilToonUnityPackageImportContext& Context,
	USkeletalMesh* SkeletalMesh,
	const FString& UnityGuid,
	const FString& UnityPath)
{
	if (!SkeletalMesh)
	{
		return;
	}

	// FFinishBuildMorphTargetData::ApplyEditorData (UE 5.8) keeps only the morphs in the cached
	// data and calls MarkAsGarbage on the rest without renaming them. BuildMorphTargets looks
	// missing names up with StaticFindObjectFastInternal and asserts that what it finds is valid.
	TArray<UObject*> SubObjects;
	GetObjectsWithOuter(SkeletalMesh, SubObjects, EGetObjectsFlags::None);
	TArray<FString> DetachedNames;
	for (UObject* SubObject : SubObjects)
	{
		UMorphTarget* MorphTarget = Cast<UMorphTarget>(SubObject);
		if (MorphTarget && !IsValid(MorphTarget))
		{
			DetachedNames.Add(MorphTarget->GetName());
			// As USkeletalMesh::RemoveMorphTargets does; a later build creates a new object.
			MorphTarget->Rename(
				nullptr,
				GetTransientPackage(),
				REN_DontCreateRedirectors | REN_DoNotDirty | REN_NonTransactional);
		}
	}
	if (!DetachedNames.IsEmpty())
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Info,
			TEXT("SkeletalMeshDiscardedMorphTargetsDetached"),
			FString::Printf(
				TEXT("%s: Unreal's derived data cache dropped morph targets without deltas (%s) and left them on the mesh as garbage, which fails check(IsValid(MorphTarget)) in the next mesh build. Moved them off the mesh."),
				*SkeletalMesh->GetName(),
				*FString::Join(DetachedNames, TEXT(", "))),
			UnityGuid,
			UnityPath,
			SkeletalMesh);
	}
}

void ClearStandaloneFlagsInOwnedObjectTree(UObject* Root)
{
	if (!Root)
	{
		return;
	}

	TArray<UObject*> OwnedObjects;
	GetObjectsWithOuter(
		Root,
		OwnedObjects,
		EGetObjectsFlags::IncludeNestedObjects);
	for (UObject* Object : OwnedObjects)
	{
		Object->ClearFlags(RF_Standalone);
	}
	Root->ClearFlags(RF_Standalone);
}

void ClearInterchangeAssetImportStandaloneObjects(UObject* Asset)
{
	UInterchangeAssetImportData* ImportData =
		UInterchangeAssetImportData::GetFromObject(Asset);
	if (!ImportData)
	{
		return;
	}

	const UInterchangeTranslatorSettings* TranslatorSettings =
		ImportData->GetTranslatorSettings();
	ClearStandaloneFlagsInOwnedObjectTree(
		const_cast<UInterchangeTranslatorSettings*>(TranslatorSettings));
	ClearStandaloneFlagsInOwnedObjectTree(ImportData);
}

void ClearGeneratedAssetImportSourceFiles(UObject* Asset)
{
#if WITH_EDITORONLY_DATA
	if (!Asset)
	{
		return;
	}

	UAssetImportData* ImportData = nullptr;
	if (UTexture* Texture = Cast<UTexture>(Asset))
	{
		ImportData = Texture->AssetImportData;
	}
	else if (USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(Asset))
	{
		ImportData = SkeletalMesh->GetAssetImportData();
	}
	else if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(Asset))
	{
		ImportData = StaticMesh->GetAssetImportData();
	}
	else if (UAnimSequence* AnimSequence = Cast<UAnimSequence>(Asset))
	{
		ImportData = AnimSequence->AssetImportData;
	}

	if (!ImportData || ImportData->SourceData.SourceFiles.Num() == 0)
	{
		return;
	}

	TArray<FAssetImportInfo::FSourceFile> EmptySourceFiles;
	ImportData->SetSourceFiles(MoveTemp(EmptySourceFiles));
	ImportData->MarkPackageDirty();
	Asset->MarkPackageDirty();
#endif
}

bool ConfigureUnityAssetImportTaskDestination(
	const FlilToonUnityPackageImportContext& Context,
	UAssetImportTask* Task,
	const FString& BaseDestinationName)
{
	if (!Task)
	{
		return false;
	}

	const FString SafeDestinationName = MakeSafeObjectName(BaseDestinationName);
	if (const FUnityPackageFileEntry* SourceEntry = FindSourceEntryForImportTask(Context, Task))
	{
		const FString PlanKey = MakePlannedAssetDestinationKey(SourceEntry->UnityGuid, SafeDestinationName);
		if (const FPlannedAssetDestination* PlannedDestination = Context.PlannedImportedAssetDestinations.Find(PlanKey))
		{
			Task->DestinationPath = FPackageName::GetLongPackagePath(PlannedDestination->PackageName);
			Task->DestinationName = PlannedDestination->ObjectName;
			Task->bReplaceExisting = false;
			Task->bReplaceExistingSettings = false;
			return true;
		}
	}

	// The unitypackage pipeline must always consume its preflight plan and never
	// choose a unique destination during commit.
	return false;
}

const FUnityPackageFileEntry* FindSourceEntryForImportTask(
	const FlilToonUnityPackageImportContext& Context,
	const UAssetImportTask* Task)
{
	if (!Task)
	{
		return nullptr;
	}

	for (const FUnityPackageFileEntry& Entry : Context.Entries)
	{
		if (FPaths::IsSamePath(Entry.AssetTempFilename, Task->Filename))
		{
			return &Entry;
		}
	}
	return nullptr;
}
