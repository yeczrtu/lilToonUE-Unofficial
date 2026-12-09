#include "lilToonMmdPmxParser.h"

#include "Misc/FileHelper.h"

namespace
{
class FlilToonMmdPmxReader
{
public:
	explicit FlilToonMmdPmxReader(const TArray<uint8>& InData)
		: Data(InData)
	{
	}

	bool HasError() const
	{
		return !Error.IsEmpty();
	}

	const FString& GetError() const
	{
		return Error;
	}

	int64 Remaining() const
	{
		return Data.Num() - Offset;
	}

	bool ReadBytes(void* OutData, int64 NumBytes)
	{
		if (NumBytes < 0 || Offset + NumBytes > Data.Num())
		{
			SetError(TEXT("Unexpected end of PMX file."));
			return false;
		}

		FMemory::Memcpy(OutData, Data.GetData() + Offset, NumBytes);
		Offset += NumBytes;
		return true;
	}

	bool SkipBytes(int64 NumBytes)
	{
		if (NumBytes < 0 || Offset + NumBytes > Data.Num())
		{
			SetError(TEXT("Unexpected end of PMX file while skipping data."));
			return false;
		}

		Offset += NumBytes;
		return true;
	}

	uint8 ReadU8()
	{
		uint8 Value = 0;
		ReadBytes(&Value, sizeof(Value));
		return Value;
	}

	uint16 ReadU16()
	{
		uint8 Bytes[2] = {};
		ReadBytes(Bytes, sizeof(Bytes));
		return static_cast<uint16>(Bytes[0]) | (static_cast<uint16>(Bytes[1]) << 8);
	}

	int32 ReadI32()
	{
		uint8 Bytes[4] = {};
		ReadBytes(Bytes, sizeof(Bytes));
		return static_cast<int32>(
			static_cast<uint32>(Bytes[0]) |
			(static_cast<uint32>(Bytes[1]) << 8) |
			(static_cast<uint32>(Bytes[2]) << 16) |
			(static_cast<uint32>(Bytes[3]) << 24));
	}

	float ReadFloat()
	{
		uint32 Raw = static_cast<uint32>(ReadI32());
		float Value = 0.0f;
		FMemory::Memcpy(&Value, &Raw, sizeof(Value));
		return Value;
	}

	FVector2f ReadVec2()
	{
		const float X = ReadFloat();
		const float Y = ReadFloat();
		return FVector2f(X, Y);
	}

	FVector3f ReadVec3()
	{
		const float X = ReadFloat();
		const float Y = ReadFloat();
		const float Z = ReadFloat();
		return FVector3f(X, Y, Z);
	}

	FVector4f ReadVec4()
	{
		const float X = ReadFloat();
		const float Y = ReadFloat();
		const float Z = ReadFloat();
		const float W = ReadFloat();
		return FVector4f(X, Y, Z, W);
	}

	bool SkipFloats(int32 Count)
	{
		return SkipBytes(static_cast<int64>(Count) * sizeof(float));
	}

	int32 ReadIndex(int32 Size, bool bVertexIndex = false)
	{
		switch (Size)
		{
		case 1:
		{
			const uint8 Value = ReadU8();
			if (!bVertexIndex && Value == 0xff)
			{
				return INDEX_NONE;
			}
			return Value;
		}
		case 2:
		{
			const uint16 Value = ReadU16();
			if (!bVertexIndex && Value == 0xffff)
			{
				return INDEX_NONE;
			}
			return Value;
		}
		case 4:
			return ReadI32();
		default:
			SetError(FString::Printf(TEXT("Unsupported PMX index size: %d."), Size));
			return INDEX_NONE;
		}
	}

	FString ReadText(int32 Encoding)
	{
		const int32 ByteLength = ReadI32();
		if (ByteLength < 0 || Offset + ByteLength > Data.Num())
		{
			SetError(TEXT("Invalid PMX string length."));
			return FString();
		}

		if (ByteLength == 0)
		{
			return FString();
		}

		const uint8* TextData = Data.GetData() + Offset;
		Offset += ByteLength;

		if (Encoding == 1)
		{
			FUTF8ToTCHAR Converter(reinterpret_cast<const ANSICHAR*>(TextData), ByteLength);
			return FString(Converter.Length(), Converter.Get());
		}

		if ((ByteLength % 2) != 0)
		{
			SetError(TEXT("Invalid UTF-16 PMX string length."));
			return FString();
		}

		const int32 CharCount = ByteLength / 2;
		FString Result;
		Result.GetCharArray().SetNumUninitialized(CharCount + 1);
		for (int32 CharIndex = 0; CharIndex < CharCount; ++CharIndex)
		{
			const uint16 CodeUnit =
				static_cast<uint16>(TextData[CharIndex * 2]) |
				(static_cast<uint16>(TextData[CharIndex * 2 + 1]) << 8);
			Result.GetCharArray()[CharIndex] = static_cast<TCHAR>(CodeUnit);
		}
		Result.GetCharArray()[CharCount] = TEXT('\0');
		return Result;
	}

private:
	void SetError(const FString& InError)
	{
		if (Error.IsEmpty())
		{
			Error = InError;
		}
	}

	const TArray<uint8>& Data;
	int64 Offset = 0;
	FString Error;
};

bool SkipBoneExtraData(FlilToonMmdPmxReader& Reader, const FlilToonMmdPmxHeader& Header, uint16 Flags)
{
	if ((Flags & 0x0001) != 0)
	{
		Reader.ReadIndex(Header.BoneIndexSize);
	}
	else
	{
		Reader.SkipFloats(3);
	}

	if ((Flags & (0x0100 | 0x0200)) != 0)
	{
		Reader.ReadIndex(Header.BoneIndexSize);
		Reader.ReadFloat();
	}

	if ((Flags & 0x0400) != 0)
	{
		Reader.SkipFloats(3);
	}

	if ((Flags & 0x0800) != 0)
	{
		Reader.SkipFloats(6);
	}

	if ((Flags & 0x2000) != 0)
	{
		Reader.ReadI32();
	}

	if ((Flags & 0x0020) != 0)
	{
		Reader.ReadIndex(Header.BoneIndexSize);
		Reader.ReadI32();
		Reader.ReadFloat();
		const int32 LinkCount = Reader.ReadI32();
		for (int32 LinkIndex = 0; LinkIndex < LinkCount; ++LinkIndex)
		{
			Reader.ReadIndex(Header.BoneIndexSize);
			const uint8 bHasLimit = Reader.ReadU8();
			if (bHasLimit != 0)
			{
				Reader.SkipFloats(6);
			}
		}
	}

	return !Reader.HasError();
}

bool SkipDisplayFrames(FlilToonMmdPmxReader& Reader, const FlilToonMmdPmxHeader& Header, int32 Encoding)
{
	const int32 DisplayFrameCount = Reader.ReadI32();
	for (int32 FrameIndex = 0; FrameIndex < DisplayFrameCount; ++FrameIndex)
	{
		Reader.ReadText(Encoding);
		Reader.ReadText(Encoding);
		Reader.ReadU8();
		const int32 ElementCount = Reader.ReadI32();
		for (int32 ElementIndex = 0; ElementIndex < ElementCount; ++ElementIndex)
		{
			const uint8 ElementType = Reader.ReadU8();
			if (ElementType == 0)
			{
				Reader.ReadIndex(Header.BoneIndexSize);
			}
			else
			{
				Reader.ReadIndex(Header.MorphIndexSize);
			}
		}
	}
	return !Reader.HasError();
}

bool SkipRigidBodies(FlilToonMmdPmxReader& Reader, const FlilToonMmdPmxHeader& Header, int32 Encoding, int32& OutRigidBodyCount)
{
	OutRigidBodyCount = Reader.ReadI32();
	for (int32 RigidBodyIndex = 0; RigidBodyIndex < OutRigidBodyCount; ++RigidBodyIndex)
	{
		Reader.ReadText(Encoding);
		Reader.ReadText(Encoding);
		Reader.ReadIndex(Header.BoneIndexSize);
		Reader.SkipBytes(1 + 2 + 1);
		Reader.SkipFloats(14);
		Reader.SkipBytes(1);
	}
	return !Reader.HasError();
}

bool SkipJoints(FlilToonMmdPmxReader& Reader, const FlilToonMmdPmxHeader& Header, int32 Encoding, int32& OutJointCount)
{
	OutJointCount = Reader.ReadI32();
	for (int32 JointIndex = 0; JointIndex < OutJointCount; ++JointIndex)
	{
		Reader.ReadText(Encoding);
		Reader.ReadText(Encoding);
		Reader.ReadU8();
		Reader.ReadIndex(Header.RigidBodyIndexSize);
		Reader.ReadIndex(Header.RigidBodyIndexSize);
		Reader.SkipFloats(24);
	}
	return !Reader.HasError();
}

bool TrySkipSoftBodies(FlilToonMmdPmxReader& Reader, const FlilToonMmdPmxHeader& Header, int32 Encoding)
{
	if (Header.Version < 2.1f || Reader.Remaining() < 4)
	{
		return true;
	}

	const int32 SoftBodyCount = Reader.ReadI32();
	for (int32 SoftBodyIndex = 0; SoftBodyIndex < SoftBodyCount; ++SoftBodyIndex)
	{
		Reader.ReadText(Encoding);
		Reader.ReadText(Encoding);
		Reader.ReadU8();
		Reader.ReadIndex(Header.MaterialIndexSize);
		Reader.ReadU8();
		Reader.ReadI32();
		Reader.ReadU8();
		Reader.SkipBytes(1 + 2 + 1);
		Reader.SkipFloats(3);
		Reader.ReadI32();
		Reader.SkipFloats(12);
		const int32 AnchorCount = Reader.ReadI32();
		for (int32 AnchorIndex = 0; AnchorIndex < AnchorCount; ++AnchorIndex)
		{
			Reader.ReadIndex(Header.RigidBodyIndexSize);
			Reader.ReadIndex(Header.VertexIndexSize, true);
			Reader.ReadU8();
		}
		const int32 PinCount = Reader.ReadI32();
		for (int32 PinIndex = 0; PinIndex < PinCount; ++PinIndex)
		{
			Reader.ReadIndex(Header.VertexIndexSize, true);
		}
	}
	return !Reader.HasError();
}

FString MakeDuplicateSafeMorphName(const FString& Name, int32 MorphIndex, TSet<FString>& UsedNames)
{
	const FString BaseName = Name.IsEmpty() ? FString::Printf(TEXT("Morph_%d"), MorphIndex) : Name;
	FString Candidate = BaseName;
	int32 Suffix = 1;
	while (UsedNames.Contains(Candidate))
	{
		Candidate = FString::Printf(TEXT("%s_%d"), *BaseName, Suffix++);
	}
	UsedNames.Add(Candidate);
	return Candidate;
}

bool AccumulateResolvedMorph(
	const FlilToonMmdPmxModel& Model,
	int32 MorphIndex,
	float Weight,
	TMap<int32, FVector3f>& OutOffsets,
	TSet<int32>& Visiting,
	TArray<FString>* OutWarnings)
{
	if (!Model.Morphs.IsValidIndex(MorphIndex))
	{
		if (OutWarnings)
		{
			OutWarnings->Add(FString::Printf(TEXT("Group morph references missing morph index %d."), MorphIndex));
		}
		return false;
	}

	if (Visiting.Contains(MorphIndex))
	{
		if (OutWarnings)
		{
			OutWarnings->Add(FString::Printf(TEXT("Group morph cycle detected at %s."), *Model.Morphs[MorphIndex].Name));
		}
		return false;
	}

	const FlilToonMmdPmxMorph& Morph = Model.Morphs[MorphIndex];
	if (Morph.Type == ElilToonMmdPmxMorphType::Vertex)
	{
		for (const FlilToonMmdPmxVertexMorphOffset& Offset : Morph.VertexOffsets)
		{
			OutOffsets.FindOrAdd(Offset.VertexIndex) += Offset.Offset * Weight;
		}
		return true;
	}

	if (Morph.Type != ElilToonMmdPmxMorphType::Group)
	{
		if (OutWarnings)
		{
			OutWarnings->Add(FString::Printf(TEXT("Group morph %s references unsupported morph %s."), *Morph.Name, *Model.Morphs[MorphIndex].Name));
		}
		return false;
	}

	Visiting.Add(MorphIndex);
	bool bResolvedAll = true;
	for (const FlilToonMmdPmxGroupMorphOffset& GroupOffset : Morph.GroupOffsets)
	{
		bResolvedAll &= AccumulateResolvedMorph(Model, GroupOffset.MorphIndex, Weight * GroupOffset.Weight, OutOffsets, Visiting, OutWarnings);
	}
	Visiting.Remove(MorphIndex);
	return bResolvedAll;
}
}

bool FlilToonMmdPmxParser::ParseFile(const FString& Filename, FlilToonMmdPmxModel& OutModel, FString& OutError)
{
	TArray<uint8> Data;
	if (!FFileHelper::LoadFileToArray(Data, *Filename))
	{
		OutError = FString::Printf(TEXT("Failed to read PMX file: %s"), *Filename);
		return false;
	}

	FlilToonMmdPmxReader Reader(Data);
	char Magic[4] = {};
	Reader.ReadBytes(Magic, sizeof(Magic));
	if (Reader.HasError() || Magic[0] != 'P' || Magic[1] != 'M' || Magic[2] != 'X' || Magic[3] != ' ')
	{
		OutError = TEXT("File is not a PMX file.");
		return false;
	}

	FlilToonMmdPmxModel Model;
	Model.Header.Version = Reader.ReadFloat();
	if (Model.Header.Version < 2.0f || Model.Header.Version > 2.1f)
	{
		OutError = FString::Printf(TEXT("Unsupported PMX version %.3f."), Model.Header.Version);
		return false;
	}

	const uint8 HeaderDataSize = Reader.ReadU8();
	if (HeaderDataSize < 8)
	{
		OutError = TEXT("Invalid PMX header size.");
		return false;
	}

	Model.Header.TextEncoding = Reader.ReadU8();
	Model.Header.ExtraUvCount = Reader.ReadU8();
	Model.Header.VertexIndexSize = Reader.ReadU8();
	Model.Header.TextureIndexSize = Reader.ReadU8();
	Model.Header.MaterialIndexSize = Reader.ReadU8();
	Model.Header.BoneIndexSize = Reader.ReadU8();
	Model.Header.MorphIndexSize = Reader.ReadU8();
	Model.Header.RigidBodyIndexSize = Reader.ReadU8();
	if (HeaderDataSize > 8)
	{
		Reader.SkipBytes(HeaderDataSize - 8);
	}

	const int32 Encoding = Model.Header.TextEncoding;
	Model.ModelName = Reader.ReadText(Encoding);
	Model.EnglishModelName = Reader.ReadText(Encoding);
	Model.Comment = Reader.ReadText(Encoding);
	Reader.ReadText(Encoding); // English comment: read past, not used.

	const int32 VertexCount = Reader.ReadI32();
	if (VertexCount < 0)
	{
		OutError = TEXT("Invalid PMX vertex count.");
		return false;
	}
	Model.Vertices.SetNum(VertexCount);
	for (FlilToonMmdPmxVertex& Vertex : Model.Vertices)
	{
		Vertex.Position = Reader.ReadVec3();
		Vertex.Normal = Reader.ReadVec3();
		Vertex.UV = Reader.ReadVec2();
		if (Model.Header.ExtraUvCount > 0)
		{
			Reader.SkipFloats(Model.Header.ExtraUvCount * 4);
		}

		const uint8 SkinningType = Reader.ReadU8();
		Vertex.SkinningType = static_cast<ElilToonMmdPmxSkinningType>(SkinningType);
		switch (Vertex.SkinningType)
		{
		case ElilToonMmdPmxSkinningType::BDEF1:
			Vertex.BoneIndices[0] = Reader.ReadIndex(Model.Header.BoneIndexSize);
			Vertex.BoneWeights[0] = 1.0f;
			break;
		case ElilToonMmdPmxSkinningType::BDEF2:
		case ElilToonMmdPmxSkinningType::SDEF:
			Vertex.BoneIndices[0] = Reader.ReadIndex(Model.Header.BoneIndexSize);
			Vertex.BoneIndices[1] = Reader.ReadIndex(Model.Header.BoneIndexSize);
			Vertex.BoneWeights[0] = Reader.ReadFloat();
			Vertex.BoneWeights[1] = 1.0f - Vertex.BoneWeights[0];
			if (Vertex.SkinningType == ElilToonMmdPmxSkinningType::SDEF)
			{
				Reader.SkipFloats(9);
			}
			break;
		case ElilToonMmdPmxSkinningType::BDEF4:
		case ElilToonMmdPmxSkinningType::QDEF:
			for (int32 InfluenceIndex = 0; InfluenceIndex < 4; ++InfluenceIndex)
			{
				Vertex.BoneIndices[InfluenceIndex] = Reader.ReadIndex(Model.Header.BoneIndexSize);
			}
			for (int32 InfluenceIndex = 0; InfluenceIndex < 4; ++InfluenceIndex)
			{
				Vertex.BoneWeights[InfluenceIndex] = Reader.ReadFloat();
			}
			break;
		default:
			OutError = FString::Printf(TEXT("Unsupported PMX skinning type %d."), SkinningType);
			return false;
		}
		Reader.ReadFloat(); // Edge scale: read past, not used.
	}

	const int32 IndexCount = Reader.ReadI32();
	if (IndexCount < 0)
	{
		OutError = TEXT("Invalid PMX index count.");
		return false;
	}
	Model.Indices.SetNum(IndexCount);
	for (int32& Index : Model.Indices)
	{
		Index = Reader.ReadIndex(Model.Header.VertexIndexSize, true);
	}

	const int32 TextureCount = Reader.ReadI32();
	if (TextureCount < 0)
	{
		OutError = TEXT("Invalid PMX texture count.");
		return false;
	}
	Model.Textures.Reserve(TextureCount);
	for (int32 TextureIndex = 0; TextureIndex < TextureCount; ++TextureIndex)
	{
		Model.Textures.Add(Reader.ReadText(Encoding));
	}

	const int32 MaterialCount = Reader.ReadI32();
	if (MaterialCount < 0)
	{
		OutError = TEXT("Invalid PMX material count.");
		return false;
	}
	Model.Materials.SetNum(MaterialCount);
	for (FlilToonMmdPmxMaterial& Material : Model.Materials)
	{
		Material.Name = Reader.ReadText(Encoding);
		Material.EnglishName = Reader.ReadText(Encoding);
		const FVector4f Diffuse = Reader.ReadVec4();
		Material.Diffuse = FLinearColor(Diffuse.X, Diffuse.Y, Diffuse.Z, Diffuse.W);
		Material.Specular = Reader.ReadVec3();
		// Specular power and ambient color: read past, not converted.
		Reader.ReadFloat();
		Reader.ReadVec3();
		Material.DrawFlags = Reader.ReadU8();
		const FVector4f EdgeColor = Reader.ReadVec4();
		Material.EdgeColor = FLinearColor(EdgeColor.X, EdgeColor.Y, EdgeColor.Z, EdgeColor.W);
		Material.EdgeSize = Reader.ReadFloat();
		Material.TextureIndex = Reader.ReadIndex(Model.Header.TextureIndexSize);
		Material.SphereTextureIndex = Reader.ReadIndex(Model.Header.TextureIndexSize);
		Material.SphereMode = Reader.ReadU8();
		const uint8 ToonReference = Reader.ReadU8();
		Material.ToonTextureIndex = ToonReference == 0
			? Reader.ReadIndex(Model.Header.TextureIndexSize)
			: Reader.ReadU8();
		Reader.ReadText(Encoding); // Memo: read past, not used.
		Material.FaceVertexCount = Reader.ReadI32();
	}

	const int32 BoneCount = Reader.ReadI32();
	if (BoneCount < 0)
	{
		OutError = TEXT("Invalid PMX bone count.");
		return false;
	}
	Model.Bones.SetNum(BoneCount);
	for (FlilToonMmdPmxBone& Bone : Model.Bones)
	{
		Bone.Name = Reader.ReadText(Encoding);
		Bone.EnglishName = Reader.ReadText(Encoding);
		Bone.Position = Reader.ReadVec3();
		Bone.ParentIndex = Reader.ReadIndex(Model.Header.BoneIndexSize);
		Bone.Layer = Reader.ReadI32();
		Bone.Flags = Reader.ReadU16();
		if (!SkipBoneExtraData(Reader, Model.Header, Bone.Flags))
		{
			break;
		}
	}

	const int32 MorphCount = Reader.ReadI32();
	if (MorphCount < 0)
	{
		OutError = TEXT("Invalid PMX morph count.");
		return false;
	}
	Model.Morphs.SetNum(MorphCount);
	for (FlilToonMmdPmxMorph& Morph : Model.Morphs)
	{
		Morph.Name = Reader.ReadText(Encoding);
		Morph.EnglishName = Reader.ReadText(Encoding);
		Morph.Category = Reader.ReadU8();
		Morph.Type = static_cast<ElilToonMmdPmxMorphType>(Reader.ReadU8());
		const int32 OffsetCount = Reader.ReadI32();
		switch (Morph.Type)
		{
		case ElilToonMmdPmxMorphType::Group:
		case ElilToonMmdPmxMorphType::Flip:
			Morph.GroupOffsets.Reserve(OffsetCount);
			for (int32 OffsetIndex = 0; OffsetIndex < OffsetCount; ++OffsetIndex)
			{
				FlilToonMmdPmxGroupMorphOffset& Offset = Morph.GroupOffsets.AddDefaulted_GetRef();
				Offset.MorphIndex = Reader.ReadIndex(Model.Header.MorphIndexSize);
				Offset.Weight = Reader.ReadFloat();
			}
			break;
		case ElilToonMmdPmxMorphType::Vertex:
			Morph.VertexOffsets.Reserve(OffsetCount);
			for (int32 OffsetIndex = 0; OffsetIndex < OffsetCount; ++OffsetIndex)
			{
				FlilToonMmdPmxVertexMorphOffset& Offset = Morph.VertexOffsets.AddDefaulted_GetRef();
				Offset.VertexIndex = Reader.ReadIndex(Model.Header.VertexIndexSize, true);
				Offset.Offset = Reader.ReadVec3();
			}
			break;
		case ElilToonMmdPmxMorphType::Bone:
			for (int32 OffsetIndex = 0; OffsetIndex < OffsetCount; ++OffsetIndex)
			{
				Reader.ReadIndex(Model.Header.BoneIndexSize);
				Reader.SkipFloats(7);
			}
			break;
		case ElilToonMmdPmxMorphType::UV:
		case ElilToonMmdPmxMorphType::UV1:
		case ElilToonMmdPmxMorphType::UV2:
		case ElilToonMmdPmxMorphType::UV3:
		case ElilToonMmdPmxMorphType::UV4:
			for (int32 OffsetIndex = 0; OffsetIndex < OffsetCount; ++OffsetIndex)
			{
				Reader.ReadIndex(Model.Header.VertexIndexSize, true);
				Reader.SkipFloats(4);
			}
			break;
		case ElilToonMmdPmxMorphType::Material:
			for (int32 OffsetIndex = 0; OffsetIndex < OffsetCount; ++OffsetIndex)
			{
				Reader.ReadIndex(Model.Header.MaterialIndexSize);
				Reader.ReadU8();
				Reader.SkipFloats(28);
			}
			break;
		case ElilToonMmdPmxMorphType::Impulse:
			for (int32 OffsetIndex = 0; OffsetIndex < OffsetCount; ++OffsetIndex)
			{
				Reader.ReadIndex(Model.Header.RigidBodyIndexSize);
				Reader.ReadU8();
				Reader.SkipFloats(6);
			}
			break;
		default:
			OutError = FString::Printf(TEXT("Unsupported PMX morph type %d."), static_cast<int32>(Morph.Type));
			return false;
		}
	}

	SkipDisplayFrames(Reader, Model.Header, Encoding);
	SkipRigidBodies(Reader, Model.Header, Encoding, Model.RigidBodyCount);
	SkipJoints(Reader, Model.Header, Encoding, Model.JointCount);
	TrySkipSoftBodies(Reader, Model.Header, Encoding);

	if (Reader.HasError())
	{
		OutError = Reader.GetError();
		return false;
	}

	OutModel = MoveTemp(Model);
	return true;
}

TArray<FlilToonMmdPmxResolvedMorph> FlilToonMmdPmxParser::ResolveVertexMorphs(
	const FlilToonMmdPmxModel& Model,
	TArray<FString>* OutWarnings)
{
	TArray<FlilToonMmdPmxResolvedMorph> Result;
	TSet<FString> UsedNames;
	for (int32 MorphIndex = 0; MorphIndex < Model.Morphs.Num(); ++MorphIndex)
	{
		const FlilToonMmdPmxMorph& Morph = Model.Morphs[MorphIndex];
		if (Morph.Type == ElilToonMmdPmxMorphType::Vertex)
		{
			FlilToonMmdPmxResolvedMorph& Resolved = Result.AddDefaulted_GetRef();
			Resolved.Name = MakeDuplicateSafeMorphName(Morph.Name, MorphIndex, UsedNames);
			Resolved.EnglishName = Morph.EnglishName;
			for (const FlilToonMmdPmxVertexMorphOffset& Offset : Morph.VertexOffsets)
			{
				Resolved.VertexOffsets.FindOrAdd(Offset.VertexIndex) += Offset.Offset;
			}
			continue;
		}

		if (Morph.Type == ElilToonMmdPmxMorphType::Group)
		{
			FlilToonMmdPmxResolvedMorph Resolved;
			Resolved.Name = MakeDuplicateSafeMorphName(Morph.Name, MorphIndex, UsedNames);
			Resolved.EnglishName = Morph.EnglishName;
			TSet<int32> Visiting;
			bool bResolvedAll = true;
			Visiting.Add(MorphIndex);
			for (const FlilToonMmdPmxGroupMorphOffset& Offset : Morph.GroupOffsets)
			{
				bResolvedAll &= AccumulateResolvedMorph(Model, Offset.MorphIndex, Offset.Weight, Resolved.VertexOffsets, Visiting, OutWarnings);
			}
			Visiting.Remove(MorphIndex);
			if (bResolvedAll && Resolved.VertexOffsets.Num() > 0)
			{
				Result.Add(MoveTemp(Resolved));
			}
			else if (OutWarnings)
			{
				OutWarnings->Add(FString::Printf(TEXT("Skipped unresolved group morph %s."), *Morph.Name));
			}
		}
	}
	return Result;
}
