#include "UnitySerializedMesh.h"
#include "UnityPackageArchiveReader.h"
#include "UnityYamlPrimitives.h"

int32 GetUnitySerializedAssetClass(const FUnityPackageFileEntry& Entry)
{
	if (Entry.Extension != TEXT("asset") && Entry.Extension != TEXT("mesh")) { return 0; }
	const int32 Size = FMath::Min(Entry.AssetBytes.Num(), 512);
	if (!Size) { return 0; }
	FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Entry.AssetBytes.GetData()), Size);
	const FString Header(Converted.Length(), Converted.Get());
	const int32 Start = Header.Find(TEXT("--- !u!"));
	return Start == INDEX_NONE ? 0 : FCString::Atoi(*Header.Mid(Start + 7));
}

namespace
{
bool HexBytes(FStringView Text, TArray<uint8>& Out)
{
	Out.Reset();
	if (Text.Len() % 2) { return false; }
	Out.Reserve(Text.Len() / 2);
	for (int32 I = 0; I < Text.Len(); I += 2)
	{
		if (!FChar::IsHexDigit(Text[I]) || !FChar::IsHexDigit(Text[I + 1])) { return false; }
		Out.Add(static_cast<uint8>((FParse::HexDigit(Text[I]) << 4) | FParse::HexDigit(Text[I + 1])));
	}
	return true;
}
int64 Integer(const FString& Value) { int64 V = -1; return LexTryParseString(V, *Value) && V >= 0 && V <= MAX_int32 ? V : -1; }
struct FChannel { int32 Stream = 0, Offset = 0, Format = 0, Dimension = 0; };
}

bool DecodeUnitySerializedMesh(const TArray<uint8>& Bytes, FUnitySerializedMesh& Out, FString& Error)
{
	Out = {}; Error.Reset();
	auto Fail = [&Error](const TCHAR* Why) { Error = Why; return false; };
	// Bound text expansion independently from the archive's total payload budget.
	if (Bytes.IsEmpty() || Bytes.Num() > 64 * 1024 * 1024) { return Fail(TEXT("Mesh YAML is empty or exceeds 64 MiB.")); }
	const FString Text = BytesToString(Bytes);
	if (!Text.StartsWith(TEXT("%YAML")) || !Text.Contains(TEXT("--- !u!43 &"))) { return Fail(TEXT("Only text-serialized Unity Mesh objects are supported.")); }
	TArray<FChannel> Channels;
	TArray<uint8> VertexBytes, IndexBytes;
	TArray<float> FullWeights;
	TArray<uint16> BindFields;
	int32 Version = -1, Compression = -1, VertexCount = 0, DataSize = -1, IndexFormat = -1;
	FString Section, ShapeSection;
	const TCHAR* Cursor = *Text;
	while (*Cursor)
	{
		const TCHAR* End = FCString::Strchr(Cursor, TEXT('\n'));
		if (!End) { End = Cursor + FCString::Strlen(Cursor); }
		FString Line(static_cast<int32>(End - Cursor), Cursor);
		Cursor = *End ? End + 1 : End;
		Line.TrimEndInline();
		if (Line.StartsWith(TEXT("--- ")))
		{
			if (Out.FileId) { return Fail(TEXT("Multiple serialized objects in a Mesh asset are not supported.")); }
			Out.FileId = ParseUnityBlockFileId(Line);
		}
		if (Line.StartsWith(TEXT("  m_"))) { Section = Line.Mid(2, Line.Find(TEXT(":")) - 2); ShapeSection.Reset(); }
		FString Value = Line.TrimStart();
		bool bList = Value.RemoveFromStart(TEXT("- "));
		FString Key, Scalar;
		if (!Value.Split(TEXT(":"), &Key, &Scalar))
		{
			if (Section == TEXT("m_Shapes") && ShapeSection == TEXT("fullWeights") && bList)
			{
				float W; if (!TryParseUnityFloat(Value, W) || !FMath::IsFinite(W) || W <= 0) { return Fail(TEXT("Invalid blend shape frame weight.")); }
				FullWeights.Add(W);
			}
			continue;
		}
		Scalar.TrimStartAndEndInline();
		if (Line.StartsWith(TEXT("  serializedVersion:"))) { Version = static_cast<int32>(Integer(Scalar)); }
		if (Key == TEXT("m_Name")) { Out.Name = StripUnityYamlScalar(Scalar); }
		if (Key == TEXT("m_MeshCompression")) { Compression = static_cast<int32>(Integer(Scalar)); }
		if (Key == TEXT("m_IndexFormat")) { IndexFormat = static_cast<int32>(Integer(Scalar)); }
		if (Key == TEXT("m_IndexBuffer") && !HexBytes(Scalar, IndexBytes)) { return Fail(TEXT("Invalid hexadecimal index buffer.")); }
		if (Section == TEXT("m_SubMeshes"))
		{
			if (bList && Key == TEXT("serializedVersion")) { Out.Sections.AddDefaulted(); }
			if (!Out.Sections.IsEmpty())
			{
				auto& S = Out.Sections.Last();
				if (Key == TEXT("firstByte")) { S.FirstByte = Integer(Scalar); }
				if (Key == TEXT("indexCount")) { S.IndexCount = static_cast<int32>(Integer(Scalar)); }
				if (Key == TEXT("baseVertex")) { S.BaseVertex = static_cast<int32>(Integer(Scalar)); }
				if (Key == TEXT("topology")) { S.Topology = static_cast<int32>(Integer(Scalar)); }
			}
		}
		else if (Section == TEXT("m_VertexData"))
		{
			if (Key == TEXT("m_VertexCount")) { VertexCount = static_cast<int32>(Integer(Scalar)); }
			if (Key == TEXT("m_DataSize")) { DataSize = static_cast<int32>(Integer(Scalar)); }
			if (Key == TEXT("_typelessdata") && !HexBytes(Scalar, VertexBytes)) { return Fail(TEXT("Invalid hexadecimal vertex buffer.")); }
			if (Key == TEXT("stream") && bList) { Channels.AddDefaulted_GetRef().Stream = static_cast<int32>(Integer(Scalar)); }
			if (!Channels.IsEmpty())
			{
				auto& C = Channels.Last();
				if (Key == TEXT("offset")) { C.Offset = static_cast<int32>(Integer(Scalar)); }
				if (Key == TEXT("format")) { C.Format = static_cast<int32>(Integer(Scalar)); }
				if (Key == TEXT("dimension")) { C.Dimension = static_cast<int32>(Integer(Scalar)); }
			}
		}
		else if (Section == TEXT("m_StreamData") && ((Key == TEXT("size") && Integer(Scalar) != 0) || (Key == TEXT("path") && !Scalar.IsEmpty() && Scalar != TEXT("\"\"")))) { return Fail(TEXT("External mesh streams are not supported.")); }
		else if (Section == TEXT("m_BindPose"))
		{
			if (bList && Key == TEXT("e00")) { Out.BindPoses.Add(FMatrix::Identity); BindFields.Add(0); }
			if (Key.Len() == 3 && Key[0] == 'e' && Key[1] >= '0' && Key[1] <= '3' && Key[2] >= '0' && Key[2] <= '3' && !Out.BindPoses.IsEmpty())
			{
				double V; if (!LexTryParseString(V, *Scalar) || !FMath::IsFinite(V)) { return Fail(TEXT("Invalid bind matrix.")); }
				BindFields.Last() |= 1u << ((Key[1] - '0') * 4 + Key[2] - '0');
				// Unity uses column vectors; UE matrices use row vectors.
				Out.BindPoses.Last().M[Key[2] - '0'][Key[1] - '0'] = V;
			}
		}
		else if (Section == TEXT("m_Shapes"))
		{
			if (Line.StartsWith(TEXT("    ")) && !Line.StartsWith(TEXT("     ")) && !bList) { ShapeSection = Key; }
			if (ShapeSection == TEXT("vertices"))
			{
				if (bList && Key == TEXT("vertex")) { Out.Deltas.AddDefaulted_GetRef().Position = FVector3f(ParseUnityVector3(Scalar, FVector::ZeroVector)); }
				if (!Out.Deltas.IsEmpty())
				{
					if (Key == TEXT("normal")) { Out.Deltas.Last().Normal = FVector3f(ParseUnityVector3(Scalar, FVector::ZeroVector)); }
					if (Key == TEXT("index")) { Out.Deltas.Last().Vertex = static_cast<int32>(Integer(Scalar)); }
				}
			}
			else if (ShapeSection == TEXT("shapes"))
			{
				if (bList && Key == TEXT("firstVertex")) { Out.Frames.AddDefaulted_GetRef().First = static_cast<int32>(Integer(Scalar)); }
				if (Key == TEXT("vertexCount") && !Out.Frames.IsEmpty()) { Out.Frames.Last().Count = static_cast<int32>(Integer(Scalar)); }
			}
			else if (ShapeSection == TEXT("channels"))
			{
				if (bList && Key == TEXT("name")) { Out.Morphs.AddDefaulted_GetRef().Name = StripUnityYamlScalar(Scalar); }
				if (!Out.Morphs.IsEmpty())
				{
					if (Key == TEXT("frameIndex")) { Out.Morphs.Last().First = static_cast<int32>(Integer(Scalar)); }
					if (Key == TEXT("frameCount")) { Out.Morphs.Last().Count = static_cast<int32>(Integer(Scalar)); }
				}
			}
		}
	}
	for (uint16 Fields : BindFields) { if (Fields != 0xffff) { return Fail(TEXT("Incomplete bind matrix.")); } }
	if (Version != 11 || Compression != 0) { return Fail(TEXT("Only uncompressed serializedVersion 11 Mesh data is supported.")); }
	if (VertexCount <= 0 || VertexCount > 2000000 || VertexBytes.Num() != DataSize || Channels.Num() != 14 || (IndexFormat != 0 && IndexFormat != 1)) { return Fail(TEXT("Invalid Mesh vertex/index metadata.")); }
	int64 Strides[4] = {}, Starts[4] = {};
	for (int32 I = 0; I < Channels.Num(); ++I)
	{
		const auto& C = Channels[I];
		if (!C.Dimension) { continue; }
		if (C.Dimension < 0 || C.Dimension > 4 || C.Stream < 0 || C.Stream >= 4 || C.Offset < 0 || C.Offset > 256 || (C.Format != 0 && C.Format != 8 && C.Format != 10)) { return Fail(TEXT("Unsupported vertex channel layout.")); }
		if ((I == 13 && C.Format == 0) || (I != 13 && C.Format != 0)) { return Fail(TEXT("Unsupported vertex attribute format.")); }
		Strides[C.Stream] = FMath::Max(Strides[C.Stream], static_cast<int64>(C.Offset + C.Dimension * (C.Format == 8 ? 2 : 4)));
	}
	// Each used stream starts on a 16-byte boundary; the last one is not padded.
	// Measured on Unity-written text meshes.
	int64 End = 0;
	for (int32 I = 0; I < 4; ++I) { Starts[I] = Align(End, 16ll); if (Strides[I]) { End = Starts[I] + Strides[I] * VertexCount; } }
	if (End > VertexBytes.Num() || Channels[0].Dimension != 3 || Channels[1].Dimension != 3 || Channels[2].Dimension != 4) { return Fail(TEXT("Vertex streams are truncated or required attributes are missing.")); }
	if (Channels[12].Dimension != Channels[13].Dimension || (Out.BindPoses.IsEmpty() != (Channels[12].Dimension == 0))) { return Fail(TEXT("Skin weights and bind poses disagree.")); }
	Out.Positions.SetNum(VertexCount); Out.Normals.SetNum(VertexCount); Out.Tangents.SetNum(VertexCount); Out.Colors.Init(FVector4f(1, 1, 1, 1), VertexCount);
	if (!Out.BindPoses.IsEmpty()) { Out.Skin.SetNum(VertexCount); }
	for (int32 I = 0; I < 8; ++I) { if (Channels[I + 4].Dimension) { Out.UVs[I].SetNum(VertexCount); } }
	for (int32 V = 0; V < VertexCount; ++V)
	{
		for (int32 A = 0; A < 14; ++A)
		{
			const auto& C = Channels[A]; if (!C.Dimension) { continue; }
			const uint8* P = VertexBytes.GetData() + Starts[C.Stream] + V * Strides[C.Stream] + C.Offset;
			float Values[4] = {};
			for (int32 D = 0; D < C.Dimension; ++D)
			{
				if (A == 13)
				{
					uint32 B = 0; FMemory::Memcpy(&B, P + D * (C.Format == 8 ? 2 : 4), C.Format == 8 ? 2 : 4);
					if (B >= static_cast<uint32>(Out.BindPoses.Num())) { return Fail(TEXT("Skin bone index is outside the bind pose array.")); }
					Out.Skin[V].Bones[D] = static_cast<int32>(B);
				}
				else { FMemory::Memcpy(&Values[D], P + D * 4, 4); if (!FMath::IsFinite(Values[D])) { return Fail(TEXT("Non-finite vertex data.")); } }
			}
			switch (A)
			{
			case 0: Out.Positions[V] = FVector3f(Values[0], Values[1], Values[2]); break;
			case 1: Out.Normals[V] = FVector3f(Values[0], Values[1], Values[2]); break;
			case 2: Out.Tangents[V] = FVector4f(Values[0], Values[1], Values[2], Values[3]); break;
			case 3: Out.Colors[V] = FVector4f(Values[0], Values[1], Values[2], Values[3]); break;
			case 4: case 5: case 6: case 7: case 8: case 9: case 10: case 11: Out.UVs[A - 4][V] = FVector2f(Values[0], Values[1]); break;
			case 12: for (int32 D = 0; D < 4; ++D) { Out.Skin[V].Weights[D] = Values[D]; if (Values[D] < 0 || Values[D] > 1.0001f) { return Fail(TEXT("Skin weight is outside [0, 1].")); } } break;
			}
		}
		if ((Out.Positions[V] * 100.f).ContainsNaN()) { return Fail(TEXT("Vertex position overflows centimeter conversion.")); }
		if (!Out.Skin.IsEmpty()) { const auto& S = Out.Skin[V]; if (S.Weights[0] + S.Weights[1] + S.Weights[2] + S.Weights[3] <= SMALL_NUMBER) { return Fail(TEXT("Vertex has no skin influence.")); } }
	}
	const int32 IndexSize = IndexFormat ? 4 : 2;
	if (IndexBytes.IsEmpty() || IndexBytes.Num() % IndexSize || Out.Sections.IsEmpty()) { return Fail(TEXT("Invalid index buffer or missing submeshes.")); }
	Out.Indices.SetNumZeroed(IndexBytes.Num() / IndexSize);
	for (int32 I = 0; I < Out.Indices.Num(); ++I) { FMemory::Memcpy(&Out.Indices[I], IndexBytes.GetData() + I * IndexSize, IndexSize); }
	for (auto& S : Out.Sections)
	{
		if (S.Topology != 0 || S.FirstByte < 0 || S.FirstByte % IndexSize || S.IndexCount < 0 || S.IndexCount % 3 || S.BaseVertex < 0 || S.FirstByte / IndexSize + S.IndexCount > Out.Indices.Num()) { return Fail(TEXT("Invalid or non-triangle submesh.")); }
		S.FirstByte /= IndexSize;
		for (int32 I = 0; I < S.IndexCount; ++I) { if (static_cast<uint64>(Out.Indices[S.FirstByte + I]) + S.BaseVertex >= static_cast<uint64>(VertexCount)) { return Fail(TEXT("Triangle references a missing vertex.")); } }
	}
	if (FullWeights.Num() != Out.Frames.Num()) { return Fail(TEXT("Blend shape frame weights are incomplete.")); }
	for (int32 I = 0; I < Out.Frames.Num(); ++I) { auto& F = Out.Frames[I]; F.Weight = FullWeights[I]; if (F.First < 0 || F.Count < 0 || static_cast<int64>(F.First) + F.Count > Out.Deltas.Num()) { return Fail(TEXT("Invalid blend shape frame range.")); } }
	for (const auto& M : Out.Morphs) { if (M.Name.IsEmpty() || M.First < 0 || M.Count <= 0 || static_cast<int64>(M.First) + M.Count > Out.Frames.Num()) { return Fail(TEXT("Invalid blend shape channel.")); } }
	for (const auto& D : Out.Deltas) { if (D.Vertex < 0 || D.Vertex >= VertexCount || (D.Position * 100.f).ContainsNaN() || D.Normal.ContainsNaN()) { return Fail(TEXT("Invalid blend shape vertex.")); } }
	return true;
}
