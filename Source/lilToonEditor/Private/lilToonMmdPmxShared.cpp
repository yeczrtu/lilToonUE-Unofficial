#include "lilToonMmdPmxImporter.h"
#include "MaterialDomain.h"
#include "UnityAssetImportUtilities.h"
#include "UnityPackagePathResolver.h"
#include "lilToonCompiledMaterial.h"
#include "lilToonMaterialDefinition.h"
#include "lilToonMaterialInstance.h"
#include "lilToonMmdImportData.h"
#include "lilToonMmdPmxParser.h"
#include "lilToonUEStandardMaterial.h"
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
#include "Materials/Material.h"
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
FString NormalizePackageRoot(FString Root)
{
	Root.ReplaceInline(TEXT("\\"), TEXT("/"));
	Root.TrimStartAndEndInline();
	Root.RemoveFromEnd(TEXT("/"));
	return FPackageName::IsValidLongPackageName(Root) ? Root : FString(TEXT("/Game"));
}

FString MakeFixedGeneratedPackagePath(const FString& Root, const FString& SubPath, const FString& Prefix, const FString& Name)
{
	FString PackagePath = NormalizePackageRoot(Root);
	if (!SubPath.IsEmpty())
	{
		PackagePath /= SubPath;
	}

	FString PackageName = PackagePath / (Prefix + MakeSafeObjectName(Name));
	PackageName.ReplaceInline(TEXT("//"), TEXT("/"));
	return PackageName;
}

FString MakeAssetObjectPath(const FString& PackageName)
{
	return PackageName + TEXT(".") + GetPackageObjectName(PackageName);
}

void AddDiagnostic(
	UlilToonMmdImportReport* Report,
	ElilToonMmdDiagnosticSeverity Severity,
	const FString& Code,
	const FString& Message,
	const FString& SourcePath,
	UObject* Asset)
{
	if (!Report)
	{
		UE_LOG(LoglilToonMmdPmxImporter, Warning, TEXT("%s: %s"), *Code, *Message);
		return;
	}

	FlilToonMmdDiagnostic& Diagnostic = Report->Diagnostics.AddDefaulted_GetRef();
	Diagnostic.Severity = Severity;
	Diagnostic.Code = Code;
	Diagnostic.Message = Message;
	Diagnostic.SourcePath = SourcePath;
	if (Asset)
	{
		Diagnostic.UEAssetPath = FSoftObjectPath(Asset);
	}
}

void AddUnsupportedFeature(UlilToonMmdImportReport* Report, const FString& Feature)
{
	if (Report)
	{
		Report->UnsupportedFeatures.AddUnique(Feature);
	}
}

void AddGeneratedAsset(
	UlilToonMmdImportReport* Report,
	TArray<UObject*>& CreatedAssets,
	const FString& Role,
	const FString& SourcePath,
	UObject* Asset)
{
	if (!Asset)
	{
		return;
	}

	CreatedAssets.AddUnique(Asset);
	if (!Report)
	{
		return;
	}

	FlilToonMmdGeneratedAsset& GeneratedAsset = Report->GeneratedAssets.AddDefaulted_GetRef();
	GeneratedAsset.Role = Role;
	GeneratedAsset.SourcePath = SourcePath;
	GeneratedAsset.UEAssetPath = FSoftObjectPath(Asset);
}

bool IsDefaultHiddenMmdExpressionMaterial(const FString& MaterialName)
{
	return MaterialName.Contains(TEXT("hyojo"), ESearchCase::IgnoreCase) ||
		MaterialName.Contains(TEXT("face_trans"), ESearchCase::IgnoreCase);
}

bool IsDefaultInvisiblePmxMaterial(const FlilToonMmdPmxMaterial& PmxMaterial)
{
	return PmxMaterial.Diffuse.A <= 0.001f ||
		PmxMaterial.Name.Contains(TEXT("_OFF"), ESearchCase::IgnoreCase) ||
		IsDefaultHiddenMmdExpressionMaterial(PmxMaterial.Name);
}

}
