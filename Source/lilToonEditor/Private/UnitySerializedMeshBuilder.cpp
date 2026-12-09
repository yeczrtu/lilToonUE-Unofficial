#include "UnitySerializedMesh.h"
#include "UnityAssetImportUtilities.h"
#include "UnitySceneImport.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackagePathResolver.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "MaterialDomain.h"
#include "MeshDescription.h"
#include "ReferenceSkeleton.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "SkeletalMeshAttributes.h"
#include "SkeletalMeshTypes.h"
#include "StaticMeshResources.h"
#include "StaticToSkeletalMeshConverter.h"
#include "ObjectTools.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "lilToonUnityMeshImportData.h"

FString MakeUnitySerializedRendererKey(const FUnityPrefabRendererData& R)
{
	return FString::Printf(TEXT("%s:%lld|%s|%s:%lld"), R.Source ? *R.Source->UnityGuid : TEXT(""), R.UnityFileId,
		*R.PrefabInstanceIdentity, *R.Mesh.Guid, R.Mesh.FileId);
}

// Vertices of a mesh built here use the scene basis (z, x, y); lilToon reads Unity object-space
// inputs through it (UlilToonUnityMeshImportData).
template <typename MeshType>
void AddUnityMeshObjectBasis(MeshType& Mesh)
{
	UlilToonUnityMeshImportData* ImportData = NewObject<UlilToonUnityMeshImportData>(&Mesh);
	ImportData->UnrealAxisOfUnityX = 2;
	ImportData->UnrealAxisOfUnityY = 3;
	ImportData->UnrealAxisOfUnityZ = 1;
	Mesh.AddAssetUserData(ImportData);
}

USkeletalMesh* FindUnitySerializedSkeletalMesh(const FlilToonUnityPackageImportContext& Context, const FUnityPrefabRendererData& Renderer)
{
	return Context.SerializedMeshesByRenderer.FindRef(MakeUnitySerializedRendererKey(Renderer));
}

namespace
{
FVector3f Direction(const FVector3f& V) { return FVector3f(V.Z, V.X, V.Y); }
FMatrix ConvertMatrix(const FMatrix& Unity)
{
	FMatrix Basis = FMatrix::Identity;
	Basis.M[0][0] = 0; Basis.M[0][1] = 100;
	Basis.M[1][1] = 0; Basis.M[1][2] = 100;
	Basis.M[2][2] = 0; Basis.M[2][0] = 100;
	return Basis.Inverse() * Unity * Basis;
}

struct FBinding
{
	FReferenceSkeleton Skeleton;
	TArray<int32> BoneIndices;
	TMap<FName, FTransform> InitialPose;
	TMap<int64, FName> BoneNames;
};

bool BuildBinding(const FlilToonUnityPackageImportContext& Context, const FUnityPrefabRendererData& R,
	const FUnitySerializedMesh& Mesh, FBinding& Out, FString& Error)
{
	auto Fail = [&Error](const TCHAR* Message) { Error = Message; return false; };
	if (!R.Source || R.Bones.Num() != Mesh.BindPoses.Num() || R.Bones.IsEmpty() || R.Bones.Num() >= MAX_uint16) { return Fail(TEXT("Renderer bone array does not match Mesh bind poses.")); }
	TMap<int64, const FUnityPrefabObjectAliasData*> Transforms;
	for (const auto& A : Context.PrefabObjectAliases)
	{
		if (A.AssetGuid == R.Source->UnityGuid && A.Kind == EUnityPrefabObjectKind::Transform && !A.bAmbiguous && !A.bRemoved)
		{
			if (Transforms.Contains(A.LocalFileId)) { return Fail(TEXT("Ambiguous serialized bone Transform.")); }
			Transforms.Add(A.LocalFileId, &A);
		}
	}
	TMap<int64, int32> SkinIndex;
	for (int32 I = 0; I < R.Bones.Num(); ++I)
	{
		const auto& B = R.Bones[I];
		if ((!B.Guid.IsEmpty() && B.Guid != R.Source->UnityGuid) || !Transforms.Contains(B.FileId) || SkinIndex.Contains(B.FileId)) { return Fail(TEXT("Missing or ambiguous skin bone identity.")); }
		if (FMath::Abs(Mesh.BindPoses[I].Determinant()) < SMALL_NUMBER) { return Fail(TEXT("Singular bind pose.")); }
		SkinIndex.Add(B.FileId, I);
	}
	// Keep ancestors, even if they carry no weights. Never identify bones by name.
	TSet<int64> Required;
	for (const auto& B : R.Bones)
	{
		TSet<int64> Chain; int64 Id = B.FileId;
		while (Id)
		{
			if (Chain.Contains(Id)) { return Fail(TEXT("Cyclic bone hierarchy.")); }
			Chain.Add(Id); Required.Add(Id);
			const auto* const* A = Transforms.Find(Id);
			if (!A || !(*A)->bHasSourceLocalTransform) { return Fail(TEXT("Bone ancestry has an unresolved Transform.")); }
			Id = (*A)->PlacementParentTransformFileId ? (*A)->PlacementParentTransformFileId : (*A)->SerializedParentTransformFileId;
		}
	}
	TMap<int64, FMatrix> SourceWorld;
	TSet<int64> Resolving;
	TFunction<bool(int64)> ResolveWorld = [&](int64 Id)
	{
		if (!Id || SourceWorld.Contains(Id)) { return true; }
		if (Resolving.Contains(Id) || Resolving.Num() >= 512) { return false; }
		Resolving.Add(Id);
		ON_SCOPE_EXIT { Resolving.Remove(Id); };
		const auto* const* Found = Transforms.Find(Id); if (!Found || !(*Found)->bHasSourceLocalTransform || !(*Found)->bHasSerializedParentTransform) { return false; }
		const auto& A = **Found;
		const int64 Parent = A.PlacementParentTransformFileId ? A.PlacementParentTransformFileId : A.SerializedParentTransformFileId;
		if (!ResolveWorld(Parent)) { return false; }
		FVector P = A.SourceLocalPosition, S = A.SourceLocalScale; FVector4 Q = A.SourceLocalRotation;
		for (int32 I = 0; I < 3; ++I)
		{
			if (A.TransformOverride.LocalPositionMask & (1 << I)) { P[I] = A.TransformOverride.LocalPosition[I]; }
			if (A.TransformOverride.LocalScaleMask & (1 << I)) { S[I] = A.TransformOverride.LocalScale[I]; }
		}
		for (int32 I = 0; I < 4; ++I) { if (A.TransformOverride.LocalRotationMask & (1 << I)) { Q[I] = A.TransformOverride.LocalRotation[I]; } }
		const FQuat Rotation(Q.X, Q.Y, Q.Z, Q.W);
		if (P.ContainsNaN() || S.ContainsNaN() || Rotation.ContainsNaN() || Rotation.SizeSquared() < SMALL_NUMBER) { return false; }
		const FMatrix Local = FTransform(Rotation.GetNormalized(), P, S).ToMatrixWithScale();
		SourceWorld.Add(Id, Local * (Parent ? SourceWorld[Parent] : FMatrix::Identity)); return true;
	};
	for (int64 Id : Required) { if (!ResolveWorld(Id)) { return Fail(TEXT("Cannot resolve bone placement.")); } }
	if (!R.TransformFileId || !ResolveWorld(R.TransformFileId)) { return Fail(TEXT("Cannot resolve mesh placement.")); }
	if (Required.Num() >= MAX_uint16 || FMath::Abs(SourceWorld.FindChecked(R.TransformFileId).Determinant()) < SMALL_NUMBER) { return Fail(TEXT("Skeleton is too large or renderer transform is singular.")); }
	const FMatrix RendererInverse = SourceWorld.FindChecked(R.TransformFileId).Inverse();
	TMap<int64, FMatrix> ReferenceWorld;
	for (int64 Id : Required)
	{
		const int32* Skin = SkinIndex.Find(Id);
		ReferenceWorld.Add(Id, ConvertMatrix(Skin ? Mesh.BindPoses[*Skin].Inverse() : SourceWorld[Id] * RendererInverse));
	}
	TArray<int64> Pending = Required.Array(); Pending.Sort();
	TMap<int64, int32> Indices;
	FReferenceSkeletonModifier Modifier(Out.Skeleton, nullptr);
	// One explicit root also handles disconnected skin roots without guessing.
	Modifier.Add(FMeshBoneInfo(TEXT("UnityMeshRoot"), TEXT("UnityMeshRoot"), INDEX_NONE), FTransform::Identity);
	while (!Pending.IsEmpty())
	{
		bool bAdded = false;
		for (int32 I = 0; I < Pending.Num();)
		{
			const int64 Id = Pending[I]; const auto& A = *Transforms[Id];
			const int64 Parent = A.PlacementParentTransformFileId ? A.PlacementParentTransformFileId : A.SerializedParentTransformFileId;
			if (Parent && !Indices.Contains(Parent)) { ++I; continue; }
			const int32 ParentIndex = Parent ? Indices[Parent] : 0;
			FString Name = MakeSafeObjectName(A.Name.IsEmpty() ? FString::Printf(TEXT("Bone_%lld"), Id) : A.Name);
			if (Out.Skeleton.FindRawBoneIndex(FName(*Name)) != INDEX_NONE) { Name += FString::Printf(TEXT("_%lld"), Id); }
			const FMatrix Local = ReferenceWorld[Id] * (Parent ? ReferenceWorld[Parent].Inverse() : FMatrix::Identity);
			const FTransform Ref(Local);
			if (Ref.ContainsNaN() || !Ref.ToMatrixWithScale().Equals(Local, 0.001)) { return Fail(TEXT("Bind transform contains unsupported shear or invalid values.")); }
			Indices.Add(Id, Out.Skeleton.GetRawBoneNum());
			Modifier.Add(FMeshBoneInfo(FName(*Name), Name, ParentIndex), Ref);
			Out.BoneNames.Add(Id, FName(*Name));
			const FMatrix Current = ConvertMatrix(SourceWorld[Id] * RendererInverse);
			const FMatrix CurrentParent = Parent ? ConvertMatrix(SourceWorld[Parent] * RendererInverse) : FMatrix::Identity;
			const FTransform Initial(Current * CurrentParent.Inverse());
			if (!Initial.Equals(Ref, 0.0001)) { Out.InitialPose.Add(FName(*Name), Initial); }
			Pending.RemoveAt(I); bAdded = true;
		}
		if (!bAdded) { return Fail(TEXT("Cannot order skeleton parents before children.")); }
	}
	for (const auto& B : R.Bones) { Out.BoneIndices.Add(Indices[B.FileId]); }
	return true;
}

void BuildDescription(const FUnitySerializedMesh& Source, const FBinding* Binding, bool bMorphs,
	FMeshDescription& Mesh, TArray<FUnityFbxMorphTargetInfo::FChannel>& MorphChannels)
{
	FSkeletalMeshAttributes A(Mesh); A.Register(); A.RegisterImportPointIndexAttribute();
	int32 UVCount = 1; for (int32 I = 0; I < 8; ++I) { if (!Source.UVs[I].IsEmpty()) { UVCount = I + 1; } }
	A.GetVertexInstanceUVs().SetNumChannels(UVCount);
	for (int32 I = 0; I < Source.Positions.Num(); ++I)
	{
		const FVertexID V = Mesh.CreateVertex(); A.GetVertexPositions()[V] = Direction(Source.Positions[I]) * 100.f;
		Mesh.VertexAttributes().GetAttributesRef<int32>(MeshAttribute::Vertex::ImportPointIndex)[V] = I;
		if (Binding)
		{
			TArray<UE::AnimationCore::FBoneWeight> Weights;
			for (int32 J = 0; J < 4; ++J) { if (Source.Skin[I].Weights[J] > 0) { Weights.Add(UE::AnimationCore::FBoneWeight(Binding->BoneIndices[Source.Skin[I].Bones[J]], Source.Skin[I].Weights[J])); } }
			A.GetVertexSkinWeights().Set(V, MakeArrayView(Weights));
		}
	}
	TArray<TArray<FVertexInstanceID>> Instances; Instances.SetNum(Source.Positions.Num());
	for (int32 S = 0; S < Source.Sections.Num(); ++S)
	{
		const auto& Section = Source.Sections[S]; const auto Group = Mesh.CreatePolygonGroup();
		A.GetPolygonGroupMaterialSlotNames()[Group] = FName(*FString::Printf(TEXT("Material_%d"), S));
		for (int32 I = 0; I < Section.IndexCount; I += 3)
		{
			FVertexInstanceID Triangle[3];
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 Index = static_cast<int32>(Source.Indices[Section.FirstByte + I + Corner]) + Section.BaseVertex;
				const auto V = Mesh.CreateVertexInstance(FVertexID(Index)); Triangle[Corner] = V; Instances[Index].Add(V);
				A.GetVertexInstanceNormals()[V] = Direction(Source.Normals[Index]);
				const auto& T = Source.Tangents[Index]; A.GetVertexInstanceTangents()[V] = Direction(FVector3f(T.X, T.Y, T.Z));
				A.GetVertexInstanceBinormalSigns()[V] = -T.W; // V is flipped for Unreal texture coordinates.
				A.GetVertexInstanceColors()[V] = Source.Colors[Index];
				for (int32 U = 0; U < UVCount; ++U) { const FVector2f UV = Source.UVs[U].IsEmpty() ? FVector2f::ZeroVector : Source.UVs[U][Index]; A.GetVertexInstanceUVs().Set(V, U, FVector2f(UV.X, 1.f - UV.Y)); }
			}
			// The cyclic Unity-to-Unreal axis permutation preserves handedness,
			// but Unity and MeshDescription use opposite front-face winding.
			// Keep the imported normals and vertex attributes; reverse indices only.
			Swap(Triangle[1], Triangle[2]);
			Mesh.CreateTriangle(Group, MakeArrayView(Triangle));
		}
	}
	if (!bMorphs || !Binding) { return; }
	TSet<FName> UsedNames;
	for (const auto& Morph : Source.Morphs)
	{
		auto& Channel = MorphChannels.AddDefaulted_GetRef(); Channel.ChannelName = Morph.Name;
		for (int32 F = 0; F < Morph.Count; ++F)
		{
			const auto& Frame = Source.Frames[Morph.First + F];
			FString Name = MakeSafeObjectName(Morph.Name) + (Morph.Count > 1 ? FString::Printf(TEXT("_Frame%d"), F) : FString());
			if (UsedNames.Contains(FName(*Name))) { Name += FString::Printf(TEXT("_%d_%d"), Morph.First, F); }
			const FName MorphName(*Name); UsedNames.Add(MorphName);
			Channel.ImportedTargetNames.Add(Name); Channel.FullWeights.Add(Frame.Weight);
			A.RegisterMorphTargetAttribute(MorphName, true);
			auto Positions = A.GetVertexMorphPositionDelta(MorphName); auto Normals = A.GetVertexInstanceMorphNormalDelta(MorphName);
			for (int32 D = Frame.First; D < Frame.First + Frame.Count; ++D)
			{
				const auto& Delta = Source.Deltas[D]; Positions[FVertexID(Delta.Vertex)] = Direction(Delta.Position) * 100.f;
				for (auto V : Instances[Delta.Vertex]) { Normals[V] = Direction(Delta.Normal); }
			}
		}
	}
}
}

bool ImportUnitySerializedMeshes(FlilToonUnityPackageImportContext& Context, FlilToonImportProgress Progress, float Budget)
{
	int32 Count = 0; for (const auto& Entry : Context.Entries) { if (GetUnitySerializedAssetClass(Entry) == 43) { ++Count; Context.SerializedMeshGuids.Add(Entry.UnityGuid); } }
	for (auto& Entry : Context.Entries)
	{
		if (!Context.SerializedMeshGuids.Contains(Entry.UnityGuid)) { continue; }
		if (!Progress(Budget / FMath::Max(1, Count), FText::FromString(TEXT("Importing serialized Mesh: ") + Entry.UnityPath))) { return false; }
		ON_SCOPE_EXIT { Entry.AssetBytes.Reset(); Entry.AssetBytes.Shrink(); };
		FUnitySerializedMesh Source; FString Error;
		if (!DecodeUnitySerializedMesh(Entry.AssetBytes, Source, Error))
		{
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Error, TEXT("SerializedMeshDecodeFailed"), Error, Entry.UnityGuid, Entry.UnityPath); continue;
		}
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("SerializedMeshDecoded"),
			FString::Printf(TEXT("vertices=%d submeshes=%d bones=%d morphChannels=%d"), Source.Positions.Num(), Source.Sections.Num(), Source.BindPoses.Num(), Source.Morphs.Num()), Entry.UnityGuid, Entry.UnityPath);
		TArray<const FUnityPrefabRendererData*> Renderers;
		for (const auto& R : Context.PrefabRenderers) { if (R.Mesh.Guid == Entry.UnityGuid && R.Mesh.FileId == Source.FileId && R.bSkinned) { Renderers.Add(&R); } }
		if (!Source.Skin.IsEmpty() && Renderers.IsEmpty())
		{
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("SerializedMeshBindingMissing"), TEXT("Mesh decoded but no SkinnedMeshRenderer supplies its bone identities. Skipped without guessing a skeleton."), Entry.UnityGuid, Entry.UnityPath); continue;
		}
		if (Source.Skin.IsEmpty()) { Renderers.Add(nullptr); }
		for (const auto* R : Renderers)
		{
			if (!Progress(0, FText::FromString(Entry.UnityPath))) { return false; }
			FBinding Binding;
			if (R && !BuildBinding(Context, *R, Source, Binding, Error))
			{
				AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Error, TEXT("SerializedMeshBindingFailed"), Error, Entry.UnityGuid, Entry.UnityPath); continue;
			}
			FMeshDescription Description; TArray<FUnityFbxMorphTargetInfo::FChannel> Channels;
			BuildDescription(Source, R ? &Binding : nullptr, Context.Options.bImportMorphTargets, Description, Channels);
			const FString Folder = MakeUnitySourceSubPath(Context, Entry, TEXT("Meshes"));
			const FString Path = MakeUniqueGeneratedPackagePath(Context.DestinationRoot, Folder, R ? TEXT("SK_") : TEXT("SM_"), Source.Name);
			UObject* Product = nullptr;
			if (R)
			{
				auto* Mesh = NewObject<USkeletalMesh>(CreatePackage(*Path), *GetPackageObjectName(Path), RF_Public | RF_Standalone | RF_Transactional);
				AddUnityMeshObjectBasis(*Mesh);
				TArray<FSkeletalMaterial> Materials;
				for (int32 I = 0; I < Source.Sections.Num(); ++I) { const FName Slot(*FString::Printf(TEXT("Material_%d"), I)); Materials.Add(FSkeletalMaterial(UMaterial::GetDefaultMaterial(MD_Surface), true, false, Slot, Slot)); }
				TArray<const FMeshDescription*> Descriptions{&Description};
				FStaticToSkeletalMeshConverter::FInitializationParams Params; Params.Materials = Materials; Params.bRecomputeTangents = false;
				bool bInitialized = false;
				{
					// Defer the converter's build to this scope so the mesh builds once, with Unity's
					// vertex precision. A precision rebuild after it (ApplyUnityMeshVertexPrecision)
					// could miss the DDC right after a hit; see DetachDiscardedMorphTargets.
					FScopedSkeletalMeshPostEditChange ScopedPostEditChange(Mesh);
					bInitialized = FStaticToSkeletalMeshConverter::InitializeSkeletalMeshFromMeshDescriptions(Mesh, Descriptions, Binding.Skeleton, Params);
					for (int32 Lod = 0; bInitialized && Lod < Mesh->GetLODNum(); ++Lod)
					{
						FSkeletalMeshLODInfo* Info = Mesh->GetLODInfo(Lod);
						Info->BuildSettings.bUseHighPrecisionTangentBasis = true;
						Info->BuildSettings.bUseFullPrecisionUVs = true;
					}
				}
				if (!bInitialized)
				{
					ObjectTools::DeleteObjectsUnchecked({Mesh});
					AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Error, TEXT("SerializedMeshBuildFailed"), TEXT("Unreal rejected the decoded skeletal mesh."), Entry.UnityGuid, Entry.UnityPath); continue;
				}
				DetachDiscardedMorphTargets(Context, Mesh, Entry.UnityGuid, Entry.UnityPath);
				// The converter pads Materials to the render section count. Bone chunking
				// can split one source submesh into many sections; it does not add slots.
				FUnitySerializedMeshMaterialLayout Layout;
				Layout.SubMeshCount = Source.Sections.Num();
				const FSkeletalMeshRenderData* RenderData = Mesh->GetResourceForRendering();
				bool bValidLayout = RenderData && !RenderData->LODRenderData.IsEmpty();
				if (RenderData)
				{
					for (int32 Lod = 0; Lod < RenderData->LODRenderData.Num(); ++Lod)
					{
						auto& SectionSlots = Layout.SubMeshBySectionByLod.AddDefaulted_GetRef();
						const auto* Info = Mesh->GetLODInfo(Lod);
						for (int32 Section = 0; Section < RenderData->LODRenderData[Lod].RenderSections.Num(); ++Section)
						{
							int32 Slot = RenderData->LODRenderData[Lod].RenderSections[Section].MaterialIndex;
							if (Info && Info->LODMaterialMap.IsValidIndex(Section) && Info->LODMaterialMap[Section] != INDEX_NONE)
							{
								Slot = Info->LODMaterialMap[Section];
							}
							bValidLayout &= Materials.IsValidIndex(Slot);
							SectionSlots.Add(Slot);
						}
					}
				}
				if (!bValidLayout)
				{
					ObjectTools::DeleteObjectsUnchecked({Mesh});
					AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Error, TEXT("SerializedMeshMaterialLayoutInvalid"),
						TEXT("Generated sections do not map to source submeshes."), Entry.UnityGuid, Entry.UnityPath);
					continue;
				}
				// Preserve the builder's UV channel data and source slot properties;
				// only discard its trailing dummy entries.
				TArray<FSkeletalMaterial> SourceMaterials = Mesh->GetMaterials();
				SourceMaterials.SetNum(Source.Sections.Num());
				Mesh->SetMaterials(SourceMaterials);
				Context.SerializedMeshMaterialLayouts.Add(Mesh, MoveTemp(Layout));
				const FString SkeletonPath = MakeUniqueGeneratedPackagePath(Context.DestinationRoot, Folder, TEXT("SKEL_"), Mesh->GetName());
				auto* Skeleton = NewObject<USkeleton>(CreatePackage(*SkeletonPath), *GetPackageObjectName(SkeletonPath), RF_Public | RF_Standalone | RF_Transactional);
				Mesh->SetSkeleton(Skeleton); Skeleton->MergeAllBonesToBoneTree(Mesh); Skeleton->SetPreviewMesh(Mesh);
				RegisterImportedMorphTargetCurves(Mesh);
				FAssetRegistryModule::AssetCreated(Skeleton); Skeleton->MarkPackageDirty(); AddGeneratedAsset(Context, TEXT("SerializedMeshSkeleton"), Entry.UnityGuid, Entry.UnityPath, Skeleton);
				Context.SerializedMeshesByRenderer.Add(MakeUnitySerializedRendererKey(*R), Mesh);
				Context.SerializedMeshBones.Add(Mesh, {R->Source->UnityGuid, Binding.BoneNames});
				for (const auto& Scene : Context.Scenes)
				{
					if (Scene->Source == R->Source) { Scene->SerializedBoneNames.Add(Mesh, MoveTemp(Binding.BoneNames)); break; }
				}
				Context.SerializedMeshMorphChannels.Add(Mesh, MoveTemp(Channels)); Context.SerializedMeshInitialPoses.Add(Mesh, MoveTemp(Binding.InitialPose));
				Context.SkeletalMeshesByGuid.FindOrAdd(Entry.UnityGuid).Add(Mesh); Product = Mesh;
			}
			else
			{
				auto* Mesh = NewObject<UStaticMesh>(CreatePackage(*Path), *GetPackageObjectName(Path), RF_Public | RF_Standalone | RF_Transactional);
				AddUnityMeshObjectBasis(*Mesh);
				for (int32 I = 0; I < Source.Sections.Num(); ++I) { const FName Slot(*FString::Printf(TEXT("Material_%d"), I)); Mesh->GetStaticMaterials().Add(FStaticMaterial(UMaterial::GetDefaultMaterial(MD_Surface), Slot, Slot)); }
				FStaticMeshSourceModel& SourceModel = Mesh->AddSourceModel();
				// Keep Unity's normals and tangents like the skeletal path; only missing ones are computed.
				SourceModel.BuildSettings.bRecomputeNormals = false;
				SourceModel.BuildSettings.bRecomputeTangents = false;
				// Same vertex precision as ApplyUnityMeshVertexPrecision, set before the only build.
				SourceModel.BuildSettings.bUseHighPrecisionTangentBasis = true;
				SourceModel.BuildSettings.bUseFullPrecisionUVs = true;
				Mesh->CreateMeshDescription(0, MoveTemp(Description)); Mesh->CommitMeshDescription(0);
				TArray<FText> BuildErrors; Mesh->Build(false, &BuildErrors);
				if (!Mesh->GetRenderData() || Mesh->GetRenderData()->LODResources.IsEmpty() || Mesh->GetRenderData()->LODResources[0].GetNumVertices() == 0)
				{
					Context.DiscardIncompleteAsset(Mesh);
					AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Error, TEXT("SerializedMeshBuildFailed"), TEXT("Unreal could not build static mesh render data."), Entry.UnityGuid, Entry.UnityPath); continue;
				}
				Context.SerializedStaticMeshesByReference.Add(Entry.UnityGuid + TEXT(":") + LexToString(Source.FileId), Mesh);
				FUnitySerializedMeshMaterialLayout Layout;
				Layout.SubMeshCount = Source.Sections.Num();
				for (const auto& Lod : Mesh->GetRenderData()->LODResources)
				{
					auto& SectionSlots = Layout.SubMeshBySectionByLod.AddDefaulted_GetRef();
					for (const auto& Section : Lod.Sections) { SectionSlots.Add(Section.MaterialIndex); }
				}
				Context.SerializedMeshMaterialLayouts.Add(Mesh, MoveTemp(Layout));
				Context.StaticMeshesByGuid.FindOrAdd(Entry.UnityGuid).Add(Mesh); Product = Mesh;
			}
			FAssetRegistryModule::AssetCreated(Product); Product->MarkPackageDirty();
			AddGeneratedAsset(Context, R ? TEXT("SerializedSkeletalMesh") : TEXT("SerializedStaticMesh"), Entry.UnityGuid, Entry.UnityPath, Product);
			AddGuidMapping(Context, Entry.UnityGuid, Entry.UnityPath, Entry.AssetHash, Product);
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("SerializedMeshCreated"), TEXT("Created mesh from Unity serialized geometry and exact renderer binding."), Entry.UnityGuid, Entry.UnityPath, Product);
		}
	}
	return true;
}
