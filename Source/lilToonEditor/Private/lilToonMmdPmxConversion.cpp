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
constexpr float PmxToUnrealScale = 8.0f;

FVector3d ConvertPmxPositionToUnreal(const FVector3f& Position)
{
	return FVector3d(-Position.X, Position.Z, Position.Y) * PmxToUnrealScale;
}

FVector3d ConvertPmxVectorToUnreal(const FVector3f& Vector)
{
	return FVector3d(-Vector.X, Vector.Z, Vector.Y);
}

FString MakeFbxObjectName(const FString& Name, const FString& Prefix, int32 Index, TSet<FString>& UsedNames)
{
	FString BaseName = MakeSafeObjectName(Name.IsEmpty() ? FString::Printf(TEXT("%s_%d"), *Prefix, Index) : Name);
	if (BaseName.IsEmpty())
	{
		BaseName = FString::Printf(TEXT("%s_%d"), *Prefix, Index);
	}

	FString Candidate = BaseName;
	int32 Suffix = 1;
	while (UsedNames.Contains(Candidate))
	{
		Candidate = FString::Printf(TEXT("%s_%d"), *BaseName, Suffix++);
	}
	UsedNames.Add(Candidate);
	return Candidate;
}

FbxDouble3 ToFbxDouble3(const FVector3d& Value)
{
	return FbxDouble3(Value.X, Value.Y, Value.Z);
}

FbxVector4 ToFbxVector4(const FVector3d& Value)
{
	return FbxVector4(Value.X, Value.Y, Value.Z);
}

bool BuildTriangleMaterialIndices(const FlilToonMmdPmxModel& Model, TArray<int32>& OutTriangleMaterialIndices)
{
	OutTriangleMaterialIndices.Reset();
	OutTriangleMaterialIndices.Reserve(Model.GetTriangleCount());

	for (int32 MaterialIndex = 0; MaterialIndex < Model.Materials.Num(); ++MaterialIndex)
	{
		const int32 TriangleCount = Model.Materials[MaterialIndex].FaceVertexCount / 3;
		for (int32 TriangleIndex = 0; TriangleIndex < TriangleCount; ++TriangleIndex)
		{
			OutTriangleMaterialIndices.Add(MaterialIndex);
		}
	}

	while (OutTriangleMaterialIndices.Num() < Model.GetTriangleCount())
	{
		OutTriangleMaterialIndices.Add(FMath::Max(0, Model.Materials.Num() - 1));
	}
	if (OutTriangleMaterialIndices.Num() > Model.GetTriangleCount())
	{
		OutTriangleMaterialIndices.SetNum(Model.GetTriangleCount());
	}
	return OutTriangleMaterialIndices.Num() == Model.GetTriangleCount();
}

void AddFbxMaterialSlots(
	FbxScene* Scene,
	FbxNode* MeshNode,
	const FlilToonMmdPmxModel& Model)
{
	for (int32 MaterialIndex = 0; MaterialIndex < Model.Materials.Num(); ++MaterialIndex)
	{
		const FlilToonMmdPmxMaterial& PmxMaterial = Model.Materials[MaterialIndex];
		const FString MaterialName = PmxMaterial.Name.IsEmpty()
			? FString::Printf(TEXT("Material_%d"), MaterialIndex)
			: PmxMaterial.Name;
		const FString IndexedMaterialName = FString::Printf(
			TEXT("MMDMat_%02d_%s"),
			MaterialIndex,
			*MakeSafeObjectName(MaterialName));
		FTCHARToUTF8 MaterialNameUtf8(*IndexedMaterialName);
		FbxSurfacePhong* FbxMaterial = FbxSurfacePhong::Create(Scene, MaterialNameUtf8.Get());
		FbxMaterial->Diffuse.Set(FbxDouble3(PmxMaterial.Diffuse.R, PmxMaterial.Diffuse.G, PmxMaterial.Diffuse.B));
		FbxMaterial->DiffuseFactor.Set(1.0);
		FbxMaterial->TransparencyFactor.Set(1.0 - PmxMaterial.Diffuse.A);
		MeshNode->AddMaterial(FbxMaterial);
	}
}

bool WritePmxModelToFbx(
	const FlilToonMmdPmxModel& Model,
	const FString& FbxFilename,
	const TArray<FlilToonMmdPmxResolvedMorph>& ResolvedMorphs,
	TArray<FString>& OutWarnings,
	FString& OutError)
{
	FbxManager* Manager = FbxManager::Create();
	if (!Manager)
	{
		OutError = TEXT("Failed to create FBX manager.");
		return false;
	}

	FbxIOSettings* IOSettings = FbxIOSettings::Create(Manager, IOSROOT);
	Manager->SetIOSettings(IOSettings);

	FbxScene* Scene = FbxScene::Create(Manager, "lilToonMMDScene");
	Scene->GetGlobalSettings().SetSystemUnit(FbxSystemUnit::cm);
	Scene->GetGlobalSettings().SetAxisSystem(FbxAxisSystem::MayaZUp);

	TSet<FString> UsedBoneNames;
	FTCHARToUTF8 RootNameUtf8(TEXT("MMD_Root"));
	FbxSkeleton* RootSkeleton = FbxSkeleton::Create(Scene, RootNameUtf8.Get());
	RootSkeleton->SetSkeletonType(FbxSkeleton::eRoot);
	FbxNode* RootBoneNode = FbxNode::Create(Scene, RootNameUtf8.Get());
	RootBoneNode->SetNodeAttribute(RootSkeleton);
	RootBoneNode->LclTranslation.Set(FbxDouble3(0.0, 0.0, 0.0));
	Scene->GetRootNode()->AddChild(RootBoneNode);

	TArray<FbxNode*> BoneNodes;
	BoneNodes.SetNum(Model.Bones.Num());
	TArray<FVector3d> BoneGlobalPositions;
	BoneGlobalPositions.SetNum(Model.Bones.Num());

	for (int32 BoneIndex = 0; BoneIndex < Model.Bones.Num(); ++BoneIndex)
	{
		BoneGlobalPositions[BoneIndex] = ConvertPmxPositionToUnreal(Model.Bones[BoneIndex].Position);
	}

	for (int32 BoneIndex = 0; BoneIndex < Model.Bones.Num(); ++BoneIndex)
	{
		const FlilToonMmdPmxBone& Bone = Model.Bones[BoneIndex];
		const FString BoneName = MakeFbxObjectName(Bone.Name, TEXT("Bone"), BoneIndex, UsedBoneNames);
		FTCHARToUTF8 BoneNameUtf8(*BoneName);
		FbxSkeleton* SkeletonAttribute = FbxSkeleton::Create(Scene, BoneNameUtf8.Get());
		SkeletonAttribute->SetSkeletonType(FbxSkeleton::eLimbNode);
		SkeletonAttribute->Size.Set(1.0);

		FbxNode* BoneNode = FbxNode::Create(Scene, BoneNameUtf8.Get());
		BoneNode->SetNodeAttribute(SkeletonAttribute);
		BoneNodes[BoneIndex] = BoneNode;
	}

	for (int32 BoneIndex = 0; BoneIndex < Model.Bones.Num(); ++BoneIndex)
	{
		FbxNode* BoneNode = BoneNodes[BoneIndex];
		const int32 ParentIndex = Model.Bones[BoneIndex].ParentIndex;
		FbxNode* ParentNode = BoneNodes.IsValidIndex(ParentIndex) ? BoneNodes[ParentIndex] : RootBoneNode;
		ParentNode->AddChild(BoneNode);

		const FVector3d ParentPosition = BoneNodes.IsValidIndex(ParentIndex) ? BoneGlobalPositions[ParentIndex] : FVector3d::ZeroVector;
		BoneNode->LclTranslation.Set(ToFbxDouble3(BoneGlobalPositions[BoneIndex] - ParentPosition));
	}

	TSet<FString> UsedMeshNames;
	const FString MeshName = MakeFbxObjectName(Model.ModelName, TEXT("PMX_Mesh"), 0, UsedMeshNames);
	FTCHARToUTF8 MeshNameUtf8(*MeshName);
	FbxMesh* Mesh = FbxMesh::Create(Scene, MeshNameUtf8.Get());
	FbxNode* MeshNode = FbxNode::Create(Scene, MeshNameUtf8.Get());
	MeshNode->SetNodeAttribute(Mesh);
	RootBoneNode->AddChild(MeshNode);

	Mesh->InitControlPoints(Model.Vertices.Num());
	for (int32 VertexIndex = 0; VertexIndex < Model.Vertices.Num(); ++VertexIndex)
	{
		Mesh->SetControlPointAt(ToFbxVector4(ConvertPmxPositionToUnreal(Model.Vertices[VertexIndex].Position)), VertexIndex);
	}

	FbxLayer* BaseLayer = Mesh->GetLayer(0);
	if (!BaseLayer)
	{
		Mesh->CreateLayer();
		BaseLayer = Mesh->GetLayer(0);
	}

	FbxLayerElementNormal* NormalLayer = FbxLayerElementNormal::Create(Mesh, "Normals");
	NormalLayer->SetMappingMode(FbxLayerElement::eByControlPoint);
	NormalLayer->SetReferenceMode(FbxLayerElement::eDirect);
	BaseLayer->SetNormals(NormalLayer);

	FbxLayerElementUV* UVLayer = FbxLayerElementUV::Create(Mesh, "UVChannel_1");
	UVLayer->SetMappingMode(FbxLayerElement::eByControlPoint);
	UVLayer->SetReferenceMode(FbxLayerElement::eDirect);
	BaseLayer->SetUVs(UVLayer, FbxLayerElement::eTextureDiffuse);

	for (int32 VertexIndex = 0; VertexIndex < Model.Vertices.Num(); ++VertexIndex)
	{
		const FlilToonMmdPmxVertex& Vertex = Model.Vertices[VertexIndex];
		NormalLayer->GetDirectArray().Add(ToFbxVector4(ConvertPmxVectorToUnreal(Vertex.Normal).GetSafeNormal()));
		UVLayer->GetDirectArray().Add(FbxVector2(Vertex.UV.X, 1.0f - Vertex.UV.Y));
	}

	FbxLayerElementMaterial* MaterialLayer = FbxLayerElementMaterial::Create(Mesh, "Materials");
	MaterialLayer->SetMappingMode(FbxLayerElement::eByPolygon);
	MaterialLayer->SetReferenceMode(FbxLayerElement::eIndexToDirect);
	BaseLayer->SetMaterials(MaterialLayer);

	AddFbxMaterialSlots(Scene, MeshNode, Model);

	TArray<int32> TriangleMaterialIndices;
	BuildTriangleMaterialIndices(Model, TriangleMaterialIndices);
	for (int32 TriangleIndex = 0; TriangleIndex < Model.GetTriangleCount(); ++TriangleIndex)
	{
		const int32 MaterialIndex = TriangleMaterialIndices.IsValidIndex(TriangleIndex) ? TriangleMaterialIndices[TriangleIndex] : 0;
		Mesh->BeginPolygon(MaterialIndex);
		for (int32 CornerIndex = 0; CornerIndex < 3; ++CornerIndex)
		{
			const int32 Index = Model.Indices[TriangleIndex * 3 + CornerIndex];
			if (!Model.Vertices.IsValidIndex(Index))
			{
				OutWarnings.Add(FString::Printf(TEXT("Skipped invalid triangle vertex index %d."), Index));
				Mesh->AddPolygon(0);
				continue;
			}

			Mesh->AddPolygon(Index);
		}
		Mesh->EndPolygon();
	}

	FbxSkin* Skin = FbxSkin::Create(Scene, "Skin");
	TArray<FbxCluster*> BoneClusters;
	BoneClusters.SetNum(Model.Bones.Num());
	for (int32 BoneIndex = 0; BoneIndex < Model.Bones.Num(); ++BoneIndex)
	{
		if (!BoneNodes[BoneIndex])
		{
			continue;
		}
		FTCHARToUTF8 ClusterNameUtf8(*FString::Printf(TEXT("Cluster_%d"), BoneIndex));
		FbxCluster* Cluster = FbxCluster::Create(Scene, ClusterNameUtf8.Get());
		Cluster->SetLink(BoneNodes[BoneIndex]);
		Cluster->SetLinkMode(FbxCluster::eNormalize);
		BoneClusters[BoneIndex] = Cluster;
		Skin->AddCluster(Cluster);
	}

	FbxCluster* RootCluster = FbxCluster::Create(Scene, "Cluster_Root");
	RootCluster->SetLink(RootBoneNode);
	RootCluster->SetLinkMode(FbxCluster::eNormalize);
	Skin->AddCluster(RootCluster);

	for (int32 VertexIndex = 0; VertexIndex < Model.Vertices.Num(); ++VertexIndex)
	{
		const FlilToonMmdPmxVertex& Vertex = Model.Vertices[VertexIndex];
		float WeightSum = 0.0f;
		for (int32 InfluenceIndex = 0; InfluenceIndex < 4; ++InfluenceIndex)
		{
			const int32 BoneIndex = Vertex.BoneIndices[InfluenceIndex];
			const float Weight = Vertex.BoneWeights[InfluenceIndex];
			if (Weight <= SMALL_NUMBER)
			{
				continue;
			}

			if (BoneClusters.IsValidIndex(BoneIndex) && BoneClusters[BoneIndex])
			{
				BoneClusters[BoneIndex]->AddControlPointIndex(VertexIndex, Weight);
				WeightSum += Weight;
			}
		}

		if (WeightSum <= SMALL_NUMBER)
		{
			RootCluster->AddControlPointIndex(VertexIndex, 1.0);
		}
	}

	const FbxAMatrix MeshBindMatrix = MeshNode->EvaluateGlobalTransform();
	for (int32 BoneIndex = 0; BoneIndex < BoneClusters.Num(); ++BoneIndex)
	{
		if (BoneClusters[BoneIndex] && BoneNodes[BoneIndex])
		{
			BoneClusters[BoneIndex]->SetTransformMatrix(MeshBindMatrix);
			BoneClusters[BoneIndex]->SetTransformLinkMatrix(BoneNodes[BoneIndex]->EvaluateGlobalTransform());
		}
	}
	RootCluster->SetTransformMatrix(MeshBindMatrix);
	RootCluster->SetTransformLinkMatrix(RootBoneNode->EvaluateGlobalTransform());
	Mesh->AddDeformer(Skin);

	if (ResolvedMorphs.Num() > 0)
	{
		FbxBlendShape* BlendShape = FbxBlendShape::Create(Scene, "MorphTargets");
		for (const FlilToonMmdPmxResolvedMorph& Morph : ResolvedMorphs)
		{
			FTCHARToUTF8 MorphNameUtf8(*MakeSafeObjectName(Morph.Name));
			FbxBlendShapeChannel* Channel = FbxBlendShapeChannel::Create(Scene, MorphNameUtf8.Get());
			FbxShape* Shape = FbxShape::Create(Scene, MorphNameUtf8.Get());
			Shape->InitControlPoints(Model.Vertices.Num());
			for (int32 VertexIndex = 0; VertexIndex < Model.Vertices.Num(); ++VertexIndex)
			{
				FVector3f Delta = FVector3f::ZeroVector;
				if (const FVector3f* FoundDelta = Morph.VertexOffsets.Find(VertexIndex))
				{
					Delta = *FoundDelta;
				}
				Shape->SetControlPointAt(
					ToFbxVector4(ConvertPmxPositionToUnreal(Model.Vertices[VertexIndex].Position + Delta)),
					VertexIndex);
			}
			Channel->AddTargetShape(Shape, 100.0);
			BlendShape->AddBlendShapeChannel(Channel);
		}
		Mesh->AddDeformer(BlendShape);
	}

	FbxPose* BindPose = FbxPose::Create(Scene, "BindPose");
	BindPose->SetIsBindPose(true);
	BindPose->Add(MeshNode, MeshNode->EvaluateGlobalTransform());
	BindPose->Add(RootBoneNode, RootBoneNode->EvaluateGlobalTransform());
	for (FbxNode* BoneNode : BoneNodes)
	{
		if (BoneNode)
		{
			BindPose->Add(BoneNode, BoneNode->EvaluateGlobalTransform());
		}
	}
	Scene->AddPose(BindPose);

	FbxExporter* Exporter = FbxExporter::Create(Manager, "");
	FTCHARToUTF8 FbxFilenameUtf8(*FbxFilename);
	const bool bInitialized = Exporter->Initialize(FbxFilenameUtf8.Get(), -1, Manager->GetIOSettings());
	if (!bInitialized)
	{
		OutError = UTF8_TO_TCHAR(Exporter->GetStatus().GetErrorString());
		Exporter->Destroy();
		Manager->Destroy();
		return false;
	}

	const bool bExported = Exporter->Export(Scene);
	if (!bExported)
	{
		OutError = UTF8_TO_TCHAR(Exporter->GetStatus().GetErrorString());
	}
	Exporter->Destroy();
	Manager->Destroy();
	return bExported;
}

}
