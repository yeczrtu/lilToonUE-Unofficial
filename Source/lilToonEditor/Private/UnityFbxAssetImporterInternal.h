#pragma once

#include "CoreMinimal.h"
#include "Factories/FbxMeshImportData.h"
#include "UnityPackageImportContext.h"
#include "UnityRawFbxMetadataReader.h"

EFBXNormalImportMethod ResolveFbxNormalImportMethodFromUnity(
	const FUnityModelImportSettings* Settings);

bool ShouldComputeWeightedNormalsFromUnity(
	const FUnityModelImportSettings* Settings);

void AddRawFbxModelImporterObjectNames(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	const FUnityRawFbxMetadata& RawMetadata);

FString MakeFbxMorphTargetImportName(
	const FString& BlendShapeName,
	FString ChannelName,
	const FString& TargetShapeName,
	int32 TargetShapeCount);

void AddRawFbxMorphTargetInfo(
	FUnityFbxMorphTargetMap& MorphTargetMap,
	const FUnityRawFbxMorphTargetMesh& RawMesh);
