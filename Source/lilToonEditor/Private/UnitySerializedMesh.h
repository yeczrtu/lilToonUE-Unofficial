#pragma once

#include "CoreMinimal.h"
#include "UnityPackageImportContext.h"

/** Decoded Unity Mesh data, independent of UObject creation and FBX identities. */
struct FUnitySerializedMesh
{
	struct FSection { int64 FirstByte = 0; int32 IndexCount = 0; int32 BaseVertex = 0; int32 Topology = 0; };
	struct FSkin { float Weights[4] = {}; int32 Bones[4] = {}; };
	struct FDelta { FVector3f Position = FVector3f::ZeroVector; FVector3f Normal = FVector3f::ZeroVector; int32 Vertex = INDEX_NONE; };
	struct FFrame { int32 First = 0; int32 Count = 0; float Weight = 100.f; };
	struct FMorph { FString Name; int32 First = 0; int32 Count = 0; };
	FString Name;
	int64 FileId = 0;
	TArray<FVector3f> Positions, Normals;
	TArray<FVector4f> Tangents, Colors;
	TArray<FVector2f> UVs[8];
	TArray<FSkin> Skin;
	TArray<uint32> Indices;
	TArray<FSection> Sections;
	TArray<FMatrix> BindPoses;
	TArray<FDelta> Deltas;
	TArray<FFrame> Frames;
	TArray<FMorph> Morphs;
};

int32 GetUnitySerializedAssetClass(const FUnityPackageFileEntry& Entry);
bool DecodeUnitySerializedMesh(const TArray<uint8>& Bytes, FUnitySerializedMesh& Out, FString& Error);
bool ImportUnitySerializedMeshes(FlilToonUnityPackageImportContext& Context, FlilToonImportProgress Progress, float Budget);

/** Exact renderer binding; a mesh asset can be used with different bone arrays. */
FString MakeUnitySerializedRendererKey(const FUnityPrefabRendererData& Renderer);
USkeletalMesh* FindUnitySerializedSkeletalMesh(const FlilToonUnityPackageImportContext& Context, const FUnityPrefabRendererData& Renderer);
