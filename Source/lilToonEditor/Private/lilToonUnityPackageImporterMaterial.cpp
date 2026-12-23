#include "lilToonUnityPackageImporterInternal.h"

#include "UnityPackageDiagnostics.h"
#include "UnityPackageImporterLog.h"
#include "UnityPackagePathResolver.h"
#include "UnityToLilToonMaterialTranslator.h"
#include "UnityYamlPrimitives.h"
#include "Misc/PackageName.h"
#include "UnityShaderConversion.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "HAL/FileManager.h"
#include "Engine/Texture2D.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "lilToonColor.h"
#include "lilToonHostMaterialWriter.h"
#include "lilToonMaterialDefinition.h"
#include "Materials/MaterialInstanceConstant.h"
#include "lilToonImportReport.h"

namespace UE::lilToon::UnityPackage::Private
{
namespace
{

template <typename MaterialType>
void AddMaterialNameLookup(TMap<FString, MaterialType*>& MaterialsByName, const FString& Name, MaterialType* Material)
{
	if (!Material)
	{
		return;
	}

	const FString Key = NormalizeMaterialLookupKey(Name);
	if (Key.IsEmpty())
	{
		return;
	}

	MaterialsByName.Add(Key, Material);
	if (Key.StartsWith(TEXT("mat_")))
	{
		MaterialsByName.Add(Key.RightChop(4), Material);
	}
}

} // namespace

namespace
{
void AddMaterialSummary(
	FlilToonUnityPackageImportContext& Context,
	const FUnityMaterialData& UnityMaterial,
	const TArray<FString>& DroppedFeatures,
	const UMaterialInterface* Material)
{
	FlilToonUnityPackageMaterialSummary& Summary = Context.Report->Materials.AddDefaulted_GetRef();
	Summary.UnityMaterialName = UnityMaterial.Name;
	Summary.UnityShaderPath = UnityMaterial.ShaderPath;
	Summary.AssetPath = FSoftObjectPath(Material);
	Summary.DroppedFeatures = DroppedFeatures;
	if (!DroppedFeatures.IsEmpty())
	{
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("MaterialFeaturesNotDrawn"),
			FString::Printf(TEXT("%s uses features this plugin does not draw: %s."), *UnityMaterial.Name, *FString::Join(DroppedFeatures, TEXT(", "))),
			UnityMaterial.Source->UnityGuid, UnityMaterial.Source->UnityPath);
	}
}

struct FUnityGradientColorKey
{
	float Time = 0.0f;
	FLinearColor Color = FLinearColor::White;
};

struct FUnityGradientAlphaKey
{
	float Time = 0.0f;
	float Alpha = 1.0f;
};

} // namespace

bool CreateMaterialAssets(
	FlilToonUnityPackageImportContext& Context,
	FlilToonImportProgress EnterProgress,
	float WorkBudget)
{
	if (!Context.Options.bTranslateMaterials)
	{
		return EnterProgress(WorkBudget, NSLOCTEXT("lilToonUE", "UnityPackageImportSkipMaterials", "Skipping lilToon material conversion"));
	}

	TArray<FUnityMaterialData*> SourceMaterials;
	for (FUnityMaterialData& UnityMaterial : Context.UnityMaterials)
	{
		if (UnityMaterial.Source)
		{
			SourceMaterials.Add(&UnityMaterial);
		}
	}

	if (SourceMaterials.Num() == 0)
	{
		return EnterProgress(WorkBudget, NSLOCTEXT("lilToonUE", "UnityPackageImportNoMaterials", "No Unity materials to convert"));
	}

	const float WorkPerMaterial = WorkBudget / static_cast<float>(SourceMaterials.Num());
	FUnityImportStepTotal ApplyTotal(TEXT("Materials.Apply"));
	for (int32 MaterialIndex = 0; MaterialIndex < SourceMaterials.Num(); ++MaterialIndex)
	{
		FUnityMaterialData& UnityMaterial = *SourceMaterials[MaterialIndex];
		if (!EnterProgress(
			WorkPerMaterial,
			FText::Format(
				NSLOCTEXT("lilToonUE", "UnityPackageImportMaterialItem", "Creating lilToon material {0}/{1}: {2}"),
				FText::AsNumber(MaterialIndex + 1),
				FText::AsNumber(SourceMaterials.Num()),
				FText::FromString(UnityMaterial.Name))))
		{
			return false;
		}

		const FString MaterialSubPath = MakeUnitySourceSubPath(Context, *UnityMaterial.Source, TEXT("Materials"));
		const FString PackageName = MakeLongPackagePath(Context.DestinationRoot, MaterialSubPath, TEXT("MI_"), UnityMaterial.Name);
		UPackage* Package = CreatePackage(*PackageName);
		const FString AssetName = GetPackageObjectName(PackageName);
		UMaterialInstanceConstant* MaterialInstance = NewObject<UMaterialInstanceConstant>(Package, *AssetName, RF_Public | RF_Standalone | RF_Transactional);
		TArray<FString> DroppedFeatures;
		{
			const FlilToonMaterialDefinition Definition = BuildUnityMaterialDefinition(Context, UnityMaterial);
			FUnityImportStepTotal::FScope Scope(ApplyTotal);
			::lilToon::Host::WriteMaterialInstance(Definition, *MaterialInstance, &DroppedFeatures);
		}
		FAssetRegistryModule::AssetCreated(MaterialInstance);
		Package->MarkPackageDirty();

		Context.MaterialsByObjectKey.Add(
			MakeUnityObjectKey(UnityMaterial.Source->UnityGuid, UnityMaterial.UnityFileId),
			MaterialInstance);
		if (UnityMaterial.bGeneratedByModelImporter)
		{
			Context.ModelGeneratedMaterialsByGuid
				.FindOrAdd(UnityMaterial.Source->UnityGuid.ToLower())
				.Emplace(UnityMaterial.Name, MaterialInstance);
		}
		// 2100000 (Material class 21 x 100000) is a .mat file's main object
		// (measured on files Unity 2022.3 writes).
		else if (UnityMaterial.UnityFileId == 2100000 ||
			!Context.MaterialsByGuid.Contains(UnityMaterial.Source->UnityGuid))
		{
			Context.MaterialsByGuid.Add(UnityMaterial.Source->UnityGuid, MaterialInstance);
		}
		if (!UnityMaterial.bGeneratedByModelImporter)
		{
			AddMaterialNameLookup(Context.MaterialsByName, UnityMaterial.Name, MaterialInstance);
			AddMaterialNameLookup(Context.MaterialsByName, FPaths::GetBaseFilename(UnityMaterial.Source->UnityPath), MaterialInstance);
		}
		AddGeneratedAsset(Context, TEXT("MaterialInstance"), UnityMaterial.Source->UnityGuid, UnityMaterial.Source->UnityPath, MaterialInstance);
		AddMaterialSummary(Context, UnityMaterial, DroppedFeatures, MaterialInstance);
	}

	return true;
}

}
