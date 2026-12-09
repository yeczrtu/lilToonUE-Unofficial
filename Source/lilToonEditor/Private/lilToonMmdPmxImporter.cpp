#include "lilToonMmdPmxImporter.h"
#include "lilToonUEStandardMaterial.h"
#include "Materials/Material.h"
#include "UObject/StrongObjectPtr.h"
#include "MaterialDomain.h"
#include "UnityAssetImportUtilities.h"
#include "UnityPackagePathResolver.h"
#include "lilToonCompiledMaterial.h"
#include "lilToonMaterialDefinition.h"
#include "lilToonMaterialInstance.h"
#include "lilToonMmdImportData.h"
#include "lilToonMmdPmxParser.h"
#include "lilToonSkeletalMeshActor.h"
#include "lilToonSkeletalMeshComponent.h"
#include "AssetImportTask.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "Engine/Blueprint.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture2D.h"
#include "Factories/FbxAssetImportData.h"
#include "Factories/FbxImportUI.h"
#include "Factories/FbxSkeletalMeshImportData.h"
#include "FbxImporter.h"
#include "HAL/FileManager.h"
#include "IAssetTools.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "UObject/Package.h"

#include "lilToonMmdPmxImporterInternal.h"

using namespace lilToon::MmdImport::Private;

namespace lilToon::MmdImport::Private
{
FString MakeMmdDestinationRoot(const FString& ImportParentPath, const FString& ImportName, const FString& Filename)
{
	const FString Root = NormalizePackageRoot(ImportParentPath);
	const FString BaseName = MakeSafeObjectName(ImportName.IsEmpty() ? FPaths::GetBaseFilename(Filename) : ImportName);
	return Root / BaseName;
}

}

UObject* FlilToonMmdPmxImporter::ImportPmx(
	const FString& Filename,
	UObject* InParent,
	FName InName,
	bool& bOutOperationCanceled,
	TArray<UObject*>& OutCreatedAssets,
	const FlilToonMmdPmxImportOptions& Options)
{
	const FString ImportParentPath = InParent ? InParent->GetPathName() : FString(TEXT("/Game"));
	FlilToonMmdPmxImportResult Result = ImportPmxToDestination(Filename, ImportParentPath, InName.ToString(), Options);
	bOutOperationCanceled = false;
	OutCreatedAssets.Append(Result.CreatedAssets);
	return Result.PrimaryAsset;
}

FlilToonMmdPmxImportResult FlilToonMmdPmxImporter::ImportPmxToDestination(
	const FString& Filename,
	const FString& ImportParentPath,
	const FString& ImportName,
	const FlilToonMmdPmxImportOptions& Options)
{
	FlilToonMmdPmxImportResult Result;
	FString SourceFilename = Filename;
	FPaths::NormalizeFilename(SourceFilename);

	FlilToonMmdPmxModel Model;
	FString ParseError;
	if (!FlilToonMmdPmxParser::ParseFile(SourceFilename, Model, ParseError))
	{
		UE_LOG(LoglilToonMmdPmxImporter, Error, TEXT("PMX parse failed: %s"), *ParseError);
		return Result;
	}

	TStrongObjectPtr<UMaterial> SharedParent;
	TStrongObjectPtr<UMaterial> DefaultLitParent;
	if (Options.bTranslateMaterials)
	{
		FString ParentError;
		SharedParent.Reset(lilToon::Editor::LoadUEStandardParentMaterial(ParentError));
		if (!SharedParent.IsValid())
		{
			UE_LOG(LoglilToonMmdPmxImporter, Error, TEXT("%s"), *ParentError);
			return Result;
		}
		DefaultLitParent.Reset(lilToon::Editor::LoadDefaultLitParentMaterial(ParentError));
		if (!DefaultLitParent.IsValid())
		{
			UE_LOG(LoglilToonMmdPmxImporter, Error, TEXT("%s"), *ParentError);
			return Result;
		}
	}

	const FString AssetBaseName = MakeSafeObjectName(ImportName.IsEmpty() ? FPaths::GetBaseFilename(SourceFilename) : ImportName);
	const FString DestinationRoot = MakeMmdDestinationRoot(ImportParentPath, AssetBaseName, SourceFilename);
	Result.Report = CreateImportReportAsset(DestinationRoot, SourceFilename, Model, Result.CreatedAssets);
	AddModelUnsupportedFeatureDiagnostics(Model, Result.Report);

	TArray<FString> MorphWarnings;
	const TArray<FlilToonMmdPmxResolvedMorph> ResolvedMorphs =
		Options.bImportMorphTargets
			? FlilToonMmdPmxParser::ResolveVertexMorphs(Model, &MorphWarnings)
			: TArray<FlilToonMmdPmxResolvedMorph>();
	for (const FString& Warning : MorphWarnings)
	{
		AddDiagnostic(Result.Report, ElilToonMmdDiagnosticSeverity::Warning, TEXT("GroupMorphResolution"), Warning, SourceFilename);
	}

	const TMap<int32, FlilToonMmdImportedTexture> ImportedTextures =
		ImportPmxTextures(Model, SourceFilename, DestinationRoot, Result.Report, Result.CreatedAssets);

	FString TemporaryFbxPath = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("lilToonMmd_"), TEXT(".fbx"));
	TArray<FString> FbxWarnings;
	FString FbxError;
	if (!WritePmxModelToFbx(Model, TemporaryFbxPath, ResolvedMorphs, FbxWarnings, FbxError))
	{
		AddDiagnostic(
			Result.Report,
			ElilToonMmdDiagnosticSeverity::Critical,
			TEXT("FbxWriteFailed"),
			FString::Printf(TEXT("Failed to write temporary FBX: %s"), *FbxError),
			TemporaryFbxPath);
		IFileManager::Get().Delete(*TemporaryFbxPath);
		return Result;
	}
	for (const FString& Warning : FbxWarnings)
	{
		AddDiagnostic(Result.Report, ElilToonMmdDiagnosticSeverity::Warning, TEXT("FbxWriteWarning"), Warning, TemporaryFbxPath);
	}

	USkeletalMesh* SkeletalMesh = ImportTemporaryFbxAsSkeletalMesh(
		TemporaryFbxPath,
		SourceFilename,
		DestinationRoot,
		AssetBaseName,
		Options,
		Result.Report,
		Result.CreatedAssets);
	IFileManager::Get().Delete(*TemporaryFbxPath);
	if (!SkeletalMesh)
	{
		Result.PrimaryAsset = Result.Report;
		return Result;
	}

	TArray<FlilToonMmdMaterialAssets> MaterialAssets;
	if (Options.bTranslateMaterials)
	{
		MaterialAssets = CreatePmxMaterials(Model, ImportedTextures, DestinationRoot, Result.Report, Result.CreatedAssets);
		AssignMaterialsToSkeletalMesh(SkeletalMesh, Model, MaterialAssets);
	}

	if (Options.bCreatePreviewBlueprint)
	{
		Result.PrimaryAsset = CreatePreviewBlueprint(
			SourceFilename,
			DestinationRoot,
			AssetBaseName,
			SkeletalMesh,
			Model,
			MaterialAssets,
			Result.Report,
			Result.CreatedAssets);
	}

	if (!Result.PrimaryAsset)
	{
		Result.PrimaryAsset = SkeletalMesh ? static_cast<UObject*>(SkeletalMesh) : static_cast<UObject*>(Result.Report);
	}
	return Result;
}

DEFINE_LOG_CATEGORY(LoglilToonMmdPmxImporter);
