#pragma once

#include "CoreMinimal.h"

enum class ElilToonMmdPmxSkinningType : uint8
{
	BDEF1 = 0,
	BDEF2 = 1,
	BDEF4 = 2,
	SDEF = 3,
	QDEF = 4
};

enum class ElilToonMmdPmxMorphType : uint8
{
	Group = 0,
	Vertex = 1,
	Bone = 2,
	UV = 3,
	UV1 = 4,
	UV2 = 5,
	UV3 = 6,
	UV4 = 7,
	Material = 8,
	Flip = 9,
	Impulse = 10
};

struct FlilToonMmdPmxHeader
{
	float Version = 0.0f;
	int32 TextEncoding = 0;
	int32 ExtraUvCount = 0;
	int32 VertexIndexSize = 0;
	int32 TextureIndexSize = 0;
	int32 MaterialIndexSize = 0;
	int32 BoneIndexSize = 0;
	int32 MorphIndexSize = 0;
	int32 RigidBodyIndexSize = 0;
};

struct FlilToonMmdPmxVertex
{
	FVector3f Position = FVector3f::ZeroVector;
	FVector3f Normal = FVector3f::UpVector;
	FVector2f UV = FVector2f::ZeroVector;
	int32 BoneIndices[4] = { INDEX_NONE, INDEX_NONE, INDEX_NONE, INDEX_NONE };
	float BoneWeights[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	ElilToonMmdPmxSkinningType SkinningType = ElilToonMmdPmxSkinningType::BDEF1;
};

struct FlilToonMmdPmxMaterial
{
	FString Name;
	FString EnglishName;
	FLinearColor Diffuse = FLinearColor::White;
	FVector3f Specular = FVector3f::ZeroVector;
	uint8 DrawFlags = 0;
	FLinearColor EdgeColor = FLinearColor::Black;
	float EdgeSize = 0.0f;
	int32 TextureIndex = INDEX_NONE;
	int32 SphereTextureIndex = INDEX_NONE;
	uint8 SphereMode = 0;
	int32 ToonTextureIndex = INDEX_NONE;
	int32 FaceVertexCount = 0;
};

struct FlilToonMmdPmxBone
{
	FString Name;
	FString EnglishName;
	FVector3f Position = FVector3f::ZeroVector;
	int32 ParentIndex = INDEX_NONE;
	int32 Layer = 0;
	uint16 Flags = 0;
};

struct FlilToonMmdPmxVertexMorphOffset
{
	int32 VertexIndex = INDEX_NONE;
	FVector3f Offset = FVector3f::ZeroVector;
};

struct FlilToonMmdPmxGroupMorphOffset
{
	int32 MorphIndex = INDEX_NONE;
	float Weight = 0.0f;
};

struct FlilToonMmdPmxMorph
{
	FString Name;
	FString EnglishName;
	uint8 Category = 0;
	ElilToonMmdPmxMorphType Type = ElilToonMmdPmxMorphType::Group;
	TArray<FlilToonMmdPmxVertexMorphOffset> VertexOffsets;
	TArray<FlilToonMmdPmxGroupMorphOffset> GroupOffsets;
};

struct FlilToonMmdPmxResolvedMorph
{
	FString Name;
	FString EnglishName;
	TMap<int32, FVector3f> VertexOffsets;
};

struct FlilToonMmdPmxModel
{
	FlilToonMmdPmxHeader Header;
	FString ModelName;
	FString EnglishModelName;
	FString Comment;
	TArray<FlilToonMmdPmxVertex> Vertices;
	TArray<int32> Indices;
	TArray<FString> Textures;
	TArray<FlilToonMmdPmxMaterial> Materials;
	TArray<FlilToonMmdPmxBone> Bones;
	TArray<FlilToonMmdPmxMorph> Morphs;
	int32 RigidBodyCount = 0;
	int32 JointCount = 0;

	int32 GetTriangleCount() const
	{
		return Indices.Num() / 3;
	}
};

class FlilToonMmdPmxParser
{
public:
	static bool ParseFile(const FString& Filename, FlilToonMmdPmxModel& OutModel, FString& OutError);
	static TArray<FlilToonMmdPmxResolvedMorph> ResolveVertexMorphs(
		const FlilToonMmdPmxModel& Model,
		TArray<FString>* OutWarnings = nullptr);
};
