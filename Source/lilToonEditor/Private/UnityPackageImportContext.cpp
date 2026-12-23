#include "UnityPackageImportContext.h"
#include "UnityPackageArchiveReader.h"
#include "UObject/SoftObjectPath.h"

#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureCube.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceConstant.h"
#include "lilToonImportReport.h"
#include "UObject/UObjectGlobals.h"
#include "ObjectTools.h"

namespace
{
template <typename TObjectType>
void AddImportReference(FReferenceCollector& Collector, TObjectType* Object)
{
	TObjectPtr<TObjectType> ObjectReference = Object;
	Collector.AddReferencedObject(ObjectReference);
}
}

UE::lilToon::UnityPackage::FImportPlan::~FImportPlan()
{
	if (Context)
	{
		DeleteUnityPackageImportTempWorkRoot(Context->WorkRoot);
	}
}

void FlilToonUnityPackageImportContext::AddReferencedObjects(FReferenceCollector& Collector)
{
	AddImportReference(Collector, Report.Get());
	AddImportReference(Collector, InvisibleMaterial.Get());
	AddImportReference(Collector, UnityDefaultMaterial.Get());

	for (const TPair<FString, UObject*>& Pair : ImportedAssetsByGuid)
	{
		AddImportReference(Collector, Pair.Value);
	}
	for (const TPair<FString, UTexture2D*>& Pair : TexturesByGuid)
	{
		AddImportReference(Collector, Pair.Value);
	}
	for (const TPair<FString, UTextureCube*>& Pair : TextureCubesByGuid)
	{
		AddImportReference(Collector, Pair.Value);
	}
	for (const TPair<FString, TArray<USkeletalMesh*>>& Pair : SkeletalMeshesByGuid)
	{
		for (USkeletalMesh* Object : Pair.Value)
		{
			AddImportReference(Collector, Object);
		}
	}
	for (const TPair<FString, TArray<UStaticMesh*>>& Pair : StaticMeshesByGuid)
	{
		for (UStaticMesh* Object : Pair.Value)
		{
			AddImportReference(Collector, Object);
		}
	}
	for (const TPair<FString, UMaterialInstanceConstant*>& Pair : MaterialsByGuid)
	{
		AddImportReference(Collector, Pair.Value);
	}
	for (const TPair<FString, UMaterialInstanceConstant*>& Pair : MaterialsByName)
	{
		AddImportReference(Collector, Pair.Value);
	}
	for (const TPair<FString, UMaterialInstanceConstant*>& Pair : MaterialsByObjectKey)
	{
		AddImportReference(Collector, Pair.Value);
	}
	for (const TPair<FString, TArray<TPair<FString, UMaterialInstanceConstant*>>>& ModelPair : ModelGeneratedMaterialsByGuid)
	{
		for (const TPair<FString, UMaterialInstanceConstant*>& Pair : ModelPair.Value)
		{
			AddImportReference(Collector, Pair.Value);
		}
	}
	for (const TPair<USkeletalMesh*, TArray<UMaterialInterface*>>& Pair : CanonicalSkeletalMeshAssetMaterials)
	{
		AddImportReference(Collector, Pair.Key);
		for (UMaterialInterface* Object : Pair.Value)
		{
			AddImportReference(Collector, Object);
		}
	}
	for (const TPair<USkeletalMesh*, FUnityImportedSkeletalMeshSourceGraph>& Pair :
		 ImportedSkeletalMeshSourceGraphsBySkeletalMesh)
	{
		AddImportReference(Collector, Pair.Key);
	}
	for (const TPair<UStaticMesh*, FUnityImportedStaticMeshSourceGraph>& Pair :
		 ImportedStaticMeshSourceGraphsByStaticMesh)
	{
		AddImportReference(Collector, Pair.Key);
	}
	for (const auto& Pair : NormalizedFbxRawMaterialBySection) { AddImportReference(Collector, Pair.Key); }
	for (const TPair<USkeletalMesh*, TArray<int32>>& Pair :
		 ExactFbxOriginalSlotBySkeletalSlot)
	{
		AddImportReference(Collector, Pair.Key);
	}
	for (const TPair<USkeletalMesh*, TArray<UMaterialInterface*>>& Pair : AssignedSkeletalMeshAssetMaterials)
	{
		AddImportReference(Collector, Pair.Key);
		for (UMaterialInterface* Object : Pair.Value)
		{
			AddImportReference(Collector, Object);
		}
	}
	for (const TPair<UStaticMesh*, TArray<UMaterialInterface*>>& Pair : AssignedStaticMeshAssetMaterials)
	{
		AddImportReference(Collector, Pair.Key);
		for (UMaterialInterface* Object : Pair.Value)
		{
			AddImportReference(Collector, Object);
		}
	}
	for (UObject* Object : CreatedAssets)
	{
		AddImportReference(Collector, Object);
	}
}

void FlilToonUnityPackageImportContext::TrackCreatedAsset(UObject* Asset)
{
	if (Asset)
	{
		CreatedAssets.AddUnique(Asset);
	}
}

void FlilToonUnityPackageImportContext::RecordGeneratedAsset(
	const FString& Role, const FString& UnityGuid, const FString& UnityPath, UObject* Asset)
{
	if (!Report || !Asset)
	{
		return;
	}

	FlilToonUnityPackageGeneratedAsset& Generated = Report->GeneratedAssets.AddDefaulted_GetRef();
	Generated.Role = Role;
	Generated.UnityPath = UnityPath;
	Generated.AssetPath = FSoftObjectPath(Asset);
	TrackCreatedAsset(Asset);
}

void FlilToonUnityPackageImportContext::ResetCreatedAssets(UObject* PreservedAsset)
{
	CreatedAssets.Reset();
	TrackCreatedAsset(PreservedAsset);
}

void FlilToonUnityPackageImportContext::DiscardIncompleteAsset(UObject* Asset)
{
	if (!IsValid(Asset)) { return; }
	CreatedAssets.Remove(Asset);
	// This API is only used before publishing the product in any lookup table.
	ObjectTools::DeleteObjectsUnchecked({Asset});
}
