#include "UnityRawFbxMetadataReader.h"

#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformFileManager.h"
#include "IO/IoHash.h"
#include "InterchangeHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"

// This intentionally includes only the small opaque bridge. Both ufbx.h and
// ufbx.c live outside Source/ and are compiled into a pinned prebuilt library,
// keeping the large vendor implementation out of normal Editor unity builds.
THIRD_PARTY_INCLUDES_START
#include "lilToonUfbxBridge.h"
THIRD_PARTY_INCLUDES_END

namespace
{
constexpr int32 MaxCachedFbxSources = 64;
constexpr int64 MaxCachedFbxMetadataBytes = 512ll * 1024ll * 1024ll;
constexpr int64 MaxCacheableFbxMetadataBytes = 256ll * 1024ll * 1024ll;
constexpr int64 MaxRawFbxSourceBytes = 768ll * 1024ll * 1024ll;
constexpr int64 MaxExtractedMetadataElements = 1000000;
constexpr int64 MaxMetadataTraversalSteps = 16000000;
constexpr int64 MaxIndividualMetadataStringUtf8Bytes = 1ll * 1024ll * 1024ll;
constexpr int64 MaxTotalMetadataStringResidentBytes = 128ll * 1024ll * 1024ll;
constexpr int32 MaxPendingTextureGraphNodes = 262144;
constexpr const TCHAR* LegacyRootNodeName = TEXT("RootNode");

bool IsExactSignedPermutation(
	const FVector& ColumnX,
	const FVector& ColumnY,
	const FVector& ColumnZ)
{
	const FVector Columns[] = {ColumnX, ColumnY, ColumnZ};
	bool UsedRows[3] = {};
	for (int32 ColumnIndex = 0; ColumnIndex < 3; ++ColumnIndex)
	{
		int32 SelectedRow = INDEX_NONE;
		for (int32 RowIndex = 0; RowIndex < 3; ++RowIndex)
		{
			const double Value = Columns[ColumnIndex][RowIndex];
			if (!FMath::IsFinite(Value))
			{
				return false;
			}
			if (FMath::Abs(Value) > 0.5)
			{
				if (SelectedRow != INDEX_NONE ||
					!FMath::IsNearlyEqual(FMath::Abs(Value), 1.0, 1.0e-9))
				{
					return false;
				}
				SelectedRow = RowIndex;
			}
			else if (!FMath::IsNearlyZero(Value, 1.0e-9))
			{
				return false;
			}
		}
		if (SelectedRow == INDEX_NONE || UsedRows[SelectedRow])
		{
			return false;
		}
		UsedRows[SelectedRow] = true;
	}
	return true;
}

bool TryReadLocalTransformMapping(
	const ltu_node* Node,
	bool bBakeAxisConversion,
	FUnityToUnrealLocalTransformMapping& OutMapping)
{
	OutMapping = FUnityToUnrealLocalTransformMapping{};
	ltu_local_transform_mapping RawMapping = {};
	if (ltu_node_unreal_from_unity_local_mapping(
		Node,
		bBakeAxisConversion ? 1 : 0,
		&RawMapping) == 0 ||
		RawMapping.valid == 0)
	{
		return false;
	}

	const FVector ColumnX(
		RawMapping.position_from_unity_x.x,
		RawMapping.position_from_unity_x.y,
		RawMapping.position_from_unity_x.z);
	const FVector ColumnY(
		RawMapping.position_from_unity_y.x,
		RawMapping.position_from_unity_y.y,
		RawMapping.position_from_unity_y.z);
	const FVector ColumnZ(
		RawMapping.position_from_unity_z.x,
		RawMapping.position_from_unity_z.y,
		RawMapping.position_from_unity_z.z);
	FQuat RotationBasis(
		RawMapping.rotation_basis.x,
		RawMapping.rotation_basis.y,
		RawMapping.rotation_basis.z,
		RawMapping.rotation_basis.w);
	const FIntVector ScalePermutation(
		RawMapping.scale_component_from_unity[0],
		RawMapping.scale_component_from_unity[1],
		RawMapping.scale_component_from_unity[2]);
	const bool bScalePermutationValid =
		ScalePermutation.X >= 0 && ScalePermutation.X < 3 &&
		ScalePermutation.Y >= 0 && ScalePermutation.Y < 3 &&
		ScalePermutation.Z >= 0 && ScalePermutation.Z < 3 &&
		ScalePermutation.X != ScalePermutation.Y &&
		ScalePermutation.X != ScalePermutation.Z &&
		ScalePermutation.Y != ScalePermutation.Z;
	if (!IsExactSignedPermutation(ColumnX, ColumnY, ColumnZ) ||
		RotationBasis.ContainsNaN() ||
		RotationBasis.SizeSquared() <= UE_SMALL_NUMBER ||
		!bScalePermutationValid)
	{
		return false;
	}

	RotationBasis.Normalize();
	OutMapping.PositionFromUnityX = ColumnX;
	OutMapping.PositionFromUnityY = ColumnY;
	OutMapping.PositionFromUnityZ = ColumnZ;
	OutMapping.RotationBasis = RotationBasis;
	OutMapping.ScaleComponentFromUnity = ScalePermutation;
	OutMapping.bValid = true;
	return true;
}

bool TryReadLocalTransform(
	const ltu_node* Node,
	bool bBakeAxisConversion,
	FVector& OutPosition,
	FQuat& OutRotation,
	FVector& OutScale)
{
	const ltu_transform Transform = bBakeAxisConversion
		? ltu_node_baked_local_transform(Node)
		: ltu_node_local_transform(Node);
	OutPosition = FVector(
		Transform.translation.x,
		Transform.translation.y,
		Transform.translation.z);
	OutRotation = FQuat(
		Transform.rotation.x,
		Transform.rotation.y,
		Transform.rotation.z,
		Transform.rotation.w);
	OutScale = FVector(
		Transform.scale.x,
		Transform.scale.y,
		Transform.scale.z);
	if (OutPosition.ContainsNaN() || OutRotation.ContainsNaN() ||
		OutScale.ContainsNaN() || OutRotation.SizeSquared() <= UE_SMALL_NUMBER)
	{
		return false;
	}
	OutRotation.Normalize();
	return true;
}

uint32 GetRawFbxMetadataLoadFlags()
{
	// The metadata consumers need derived mesh parts, skin clusters and morph
	// channels. The bridge still disables external files and applies explicit
	// allocator/allocation/depth limits.
	return 0;
}

struct FMetadataExtractionBudget
{
	explicit FMetadataExtractionBudget(
		int64 InMaxElements = MaxExtractedMetadataElements,
		int64 InMaxTraversalSteps = MaxMetadataTraversalSteps,
		int64 InMaxIndividualStringUtf8Bytes = MaxIndividualMetadataStringUtf8Bytes,
		int64 InMaxTotalStringResidentBytes = MaxTotalMetadataStringResidentBytes)
		: MaxElements(InMaxElements)
		, MaxTraversalSteps(InMaxTraversalSteps)
		, MaxIndividualStringUtf8Bytes(InMaxIndividualStringUtf8Bytes)
		, MaxTotalStringResidentBytes(InMaxTotalStringResidentBytes)
	{
	}

	bool TryConsumeElement(const TCHAR* Context, FString& OutError)
	{
		if (Elements >= MaxElements)
		{
			return Fail(
				FString::Printf(TEXT("FBX metadata element budget exceeded while extracting %s (limit: %lld)."), Context, MaxElements),
				OutError);
		}
		++Elements;
		return true;
	}

	bool TryConsumeTraversalStep(const TCHAR* Context, FString& OutError)
	{
		if (TraversalSteps >= MaxTraversalSteps)
		{
			return Fail(
				FString::Printf(TEXT("FBX metadata traversal budget exceeded while extracting %s (limit: %lld)."), Context, MaxTraversalSteps),
				OutError);
		}
		++TraversalSteps;
		return true;
	}

	bool TryConsumeDecodedString(
		size_t Utf8Bytes,
		const FString& Decoded,
		const TCHAR* Context,
		FString& OutError)
	{
		if (Utf8Bytes > static_cast<size_t>(MaxIndividualStringUtf8Bytes) || Utf8Bytes > static_cast<size_t>(MAX_int32))
		{
			return Fail(
				FString::Printf(TEXT("FBX metadata string is too large while extracting %s (limit: %lld UTF-8 bytes)."), Context, MaxIndividualStringUtf8Bytes),
				OutError);
		}
		return TryConsumeString(Decoded, Context, OutError);
	}

	bool TryConsumeString(const FString& Value, const TCHAR* Context, FString& OutError)
	{
		const int64 ResidentBytes = Value.IsEmpty()
			? 0
			: (static_cast<int64>(Value.Len()) + 1) * static_cast<int64>(sizeof(TCHAR));
		const int64 IndividualResidentLimit = MaxIndividualStringUtf8Bytes * static_cast<int64>(sizeof(TCHAR));
		if (ResidentBytes > IndividualResidentLimit)
		{
			return Fail(
				FString::Printf(TEXT("FBX metadata string is too large while extracting %s (resident limit: %lld bytes)."), Context, IndividualResidentLimit),
				OutError);
		}
		if (ResidentBytes > MaxTotalStringResidentBytes - StringResidentBytes)
		{
			return Fail(
				FString::Printf(TEXT("FBX metadata string budget exceeded while extracting %s (limit: %lld bytes)."), Context, MaxTotalStringResidentBytes),
				OutError);
		}
		StringResidentBytes += ResidentBytes;
		return true;
	}

private:
	bool Fail(FString&& Message, FString& OutError) const
	{
		if (OutError.IsEmpty())
		{
			OutError = MoveTemp(Message);
		}
		return false;
	}

	int64 MaxElements = 0;
	int64 MaxTraversalSteps = 0;
	int64 MaxIndividualStringUtf8Bytes = 0;
	int64 MaxTotalStringResidentBytes = 0;
	int64 Elements = 0;
	int64 TraversalSteps = 0;
	int64 StringResidentBytes = 0;
};

struct FCachedRawFbxMetadata
{
	TSharedPtr<const FUnityRawFbxMetadata, ESPMode::ThreadSafe> Metadata;
	FString Error;
	int64 EstimatedResidentBytes = 0;
};

FCriticalSection GRawFbxMetadataCacheMutex;
TMap<FString, FCachedRawFbxMetadata> GRawFbxMetadataCache;
TArray<FString> GRawFbxMetadataCacheInsertionOrder;
int64 GRawFbxMetadataCachedResidentBytes = 0;

bool DecodeUfbxString(
	const ltu_string& Value,
	const TCHAR* Context,
	FMetadataExtractionBudget& Budget,
	FString& OutValue,
	FString& OutError)
{
	if (!Value.data || Value.length == 0)
	{
		OutValue.Reset();
		return true;
	}

	if (Value.length > static_cast<size_t>(MAX_int32) ||
		Value.length > static_cast<size_t>(MaxIndividualMetadataStringUtf8Bytes))
	{
		FString Ignored;
		return Budget.TryConsumeDecodedString(Value.length, Ignored, Context, OutError);
	}

	const int32 Length = static_cast<int32>(Value.length);
	const FUTF8ToTCHAR Converted(Value.data, Length);
	FString Decoded(Converted.Length(), Converted.Get());
	if (!Budget.TryConsumeDecodedString(Value.length, Decoded, Context, OutError))
	{
		return false;
	}
	OutValue = MoveTemp(Decoded);
	return true;
}

FString MakeNodePath(const FString& ParentPath, const FString& NodeName)
{
	if (ParentPath.IsEmpty())
	{
		return NodeName;
	}
	if (NodeName.IsEmpty())
	{
		return ParentPath;
	}
	return ParentPath + TEXT("/") + NodeName;
}

/** ModelImporter GameObject name per uFBX node; unset when it is not proven. */
using FUnityModelImporterNodeNameMap = TMap<const ltu_node*, TOptional<FString>>;

bool BuildUnityModelImporterNodeNames(
	const ltu_scene* Scene,
	EUnityNodeNameCollisionStrategy Strategy,
	FUnityModelImporterNodeNameMap& OutNames,
	FMetadataExtractionBudget& Budget,
	FString& OutError)
{
	OutNames.Reset();
	const ltu_node* SceneRoot = ltu_scene_root_node(Scene);
	TMap<const ltu_node*, int32> IndicesByNode;
	TArray<const ltu_node*> SourceNodes;
	TArray<FUnityModelImporterNameNode> NameNodes;
	for (size_t NodeIndex = 0; NodeIndex < ltu_scene_node_count(Scene); ++NodeIndex)
	{
		if (!Budget.TryConsumeTraversalStep(TEXT("ModelImporter node names"), OutError))
		{
			return false;
		}
		const ltu_node* Node = ltu_scene_node_at(Scene, NodeIndex);
		if (!Node || IndicesByNode.Contains(Node))
		{
			continue;
		}
		FUnityModelImporterNameNode& NameNode = NameNodes.AddDefaulted_GetRef();
		if (Node != SceneRoot &&
			!DecodeUfbxString(ltu_node_name(Node), TEXT("ModelImporter node name"), Budget, NameNode.Name, OutError))
		{
			return false;
		}
		IndicesByNode.Add(Node, SourceNodes.Add(Node));
	}

	// The FBX SDK enumerates children in Connections order, which uFBX's own
	// child order (by element id) need not match.
	TArray<const ltu_node*> ConnectionChildren;
	for (int32 Index = 0; Index < SourceNodes.Num(); ++Index)
	{
		const ltu_node* Node = SourceNodes[Index];
		const size_t ChildCount = ltu_node_child_count(Node);
		if (ChildCount > static_cast<size_t>(MAX_int32))
		{
			OutError = TEXT("FBX node has more children than the metadata reader can index.");
			return false;
		}
		ConnectionChildren.SetNumZeroed(static_cast<int32>(ChildCount));
		const size_t ConnectionCount = ltu_node_connection_children(Node, ConnectionChildren.GetData(), ChildCount);
		TSet<const ltu_node*> Seen;
		bool bProven = ConnectionCount == ChildCount;
		for (int32 ChildIndex = 0; bProven && ChildIndex < ConnectionChildren.Num(); ++ChildIndex)
		{
			bool bAlreadySeen = false;
			Seen.Add(ConnectionChildren[ChildIndex], &bAlreadySeen);
			bProven = !bAlreadySeen && IndicesByNode.Contains(ConnectionChildren[ChildIndex]);
		}
		FUnityModelImporterNameNode& NameNode = NameNodes[Index];
		NameNode.bChildOrderProven = bProven;
		for (size_t ChildIndex = 0; ChildIndex < ChildCount; ++ChildIndex)
		{
			if (!Budget.TryConsumeTraversalStep(TEXT("ModelImporter node children"), OutError))
			{
				return false;
			}
			const ltu_node* Child = bProven ? ConnectionChildren[static_cast<int32>(ChildIndex)] : ltu_node_child_at(Node, ChildIndex);
			if (const int32* ChildNameIndex = IndicesByNode.Find(Child))
			{
				NameNode.Children.Add(*ChildNameIndex);
			}
		}
	}

	const int32* RootIndex = IndicesByNode.Find(SceneRoot);
	const TArray<TOptional<FString>> Names = MakeUnityModelImporterNodeNames(
		NameNodes,
		RootIndex ? *RootIndex : INDEX_NONE,
		Strategy);
	OutNames.Reserve(SourceNodes.Num());
	for (int32 Index = 0; Index < SourceNodes.Num(); ++Index)
	{
		const bool bGenerated = Names[Index].IsSet() &&
			!Names[Index].GetValue().Equals(NameNodes[Index].Name, ESearchCase::CaseSensitive);
		if (bGenerated &&
			!Budget.TryConsumeString(Names[Index].GetValue(), TEXT("ModelImporter generated node name"), OutError))
		{
			return false;
		}
		OutNames.Add(SourceNodes[Index], Names[Index]);
	}
	return true;
}

FString MakeImportedNodeUid(
	const FString& ParentUid,
	const FString& NodeUidSegment)
{
	if (ParentUid.IsEmpty())
	{
		return NodeUidSegment;
	}
	if (NodeUidSegment.IsEmpty())
	{
		return FString();
	}
	return ParentUid + TEXT(".") + NodeUidSegment;
}

FString MakeUfbxImportedElementName(
	const FString& RawName,
	const FString& DefaultName,
	TSet<FString>& NamesUsed,
	TMap<FString, int32>* NextCollisionIndexByBase = nullptr,
	bool bKeepFbxNamespace = false)
{
	// Predicts element names for compatibility with UE 5.8's imported names. FBX
	// names can carry "namespace:" prefixes: with "keep namespaces" every ':'
	// becomes '_', otherwise only the part after the last ':' remains.
	FString ImportedName = RawName.IsEmpty() ? DefaultName : RawName;
	int32 LastColon = INDEX_NONE;
	if (bKeepFbxNamespace)
	{
		ImportedName.ReplaceCharInline(TEXT(':'), TEXT('_'));
	}
	else if (ImportedName.FindLastChar(TEXT(':'), LastColon))
	{
		ImportedName.MidInline(LastColon + 1, MAX_int32, EAllowShrinking::No);
	}
	UE::Interchange::SanitizeName(ImportedName);

	const FString BaseName = ImportedName;
	int32 CollisionIndex = 1;
	if (NextCollisionIndexByBase)
	{
		CollisionIndex = NextCollisionIndexByBase->FindOrAdd(BaseName, 1);
	}
	while (NamesUsed.Contains(ImportedName))
	{
		ImportedName = BaseName + TEXT("_ncl_") + LexToString(CollisionIndex);
		++CollisionIndex;
	}
	if (NextCollisionIndexByBase)
	{
		NextCollisionIndexByBase->FindOrAdd(BaseName) = CollisionIndex;
	}
	NamesUsed.Add(ImportedName);
	return ImportedName;
}

TOptional<FString> FindImportedElementName(const TMap<uint32, FString>& NamesByElementId, uint32 ElementId)
{
	if (const FString* Name = NamesByElementId.Find(ElementId))
	{
		return *Name;
	}
	return TOptional<FString>();
}

bool UfbxChannelUsesImportedShapeElementNames(size_t KeyframeCount)
{
	// UE 5.8 UfbxMesh uses the channel name for a single-key channel and never
	// calls GetElementName() for that shape. Only in-between channels allocate
	// shape element names and consume the shared ElementNames collision set.
	return KeyframeCount > 1;
}

bool BuildUfbxImportedMaterialNames(
	const ltu_scene* Scene,
	TMap<uint32, FString>& OutNamesByElementId,
	TMap<uint32, FString>& OutNamesWithNamespaceByElementId,
	FMetadataExtractionBudget& Budget,
	FString& OutError)
{
	TSet<FString> NamesUsed;
	TSet<FString> NamesWithNamespaceUsed;
	TMap<FString, int32> NextCollisionIndexByBase;
	TMap<FString, int32> NextCollisionWithNamespaceIndexByBase;
	for (size_t MaterialIndex = 0; MaterialIndex < ltu_scene_material_count(Scene); ++MaterialIndex)
	{
		if (!Budget.TryConsumeTraversalStep(TEXT("imported material names"), OutError))
		{
			return false;
		}
		const ltu_material* Material = ltu_scene_material_at(Scene, MaterialIndex);
		if (!Material)
		{
			continue;
		}
		if (!Budget.TryConsumeElement(TEXT("imported material name"), OutError))
		{
			return false;
		}
		FString RawName;
		if (!DecodeUfbxString(ltu_material_name(Material), TEXT("material name"), Budget, RawName, OutError))
		{
			return false;
		}
		const uint32 ElementId = ltu_material_element_id(Material);
		FString ImportedName = MakeUfbxImportedElementName(
			RawName,
			TEXT("Material"),
			NamesUsed,
			&NextCollisionIndexByBase);
		FString ImportedNameWithNamespace = MakeUfbxImportedElementName(
			RawName,
			TEXT("Material"),
			NamesWithNamespaceUsed,
			&NextCollisionWithNamespaceIndexByBase,
			true);
		if (!Budget.TryConsumeString(ImportedName, TEXT("imported material name"), OutError) ||
			!Budget.TryConsumeString(
				ImportedNameWithNamespace,
				TEXT("imported namespaced material name"),
				OutError))
		{
			return false;
		}
		OutNamesByElementId.FindOrAdd(ElementId) = MoveTemp(ImportedName);
		OutNamesWithNamespaceByElementId.FindOrAdd(ElementId) =
			MoveTemp(ImportedNameWithNamespace);
	}
	return true;
}

bool BuildUfbxMeshUids(
	const ltu_scene* Scene,
	TMap<uint32, FString>& OutUidsByElementId,
	TMap<uint32, FString>& OutSourceNamesByElementId,
	FMetadataExtractionBudget& Budget,
	FString& OutError)
{
	// FUfbxMesh owns a mesh-local collision set and allocates payload UIDs in
	// Scene->meshes order. Reproduce that identity directly; an asset name is not
	// a substitute for the translated payload UID.
	TSet<FString> NamesUsed;
	TMap<FString, int32> NextCollisionIndexByBase;
	for (size_t MeshIndex = 0;
		 MeshIndex < ltu_scene_mesh_count(Scene);
		 ++MeshIndex)
	{
		if (!Budget.TryConsumeTraversalStep(TEXT("imported mesh UIDs"), OutError))
		{
			return false;
		}
		const ltu_mesh* Mesh = ltu_scene_mesh_at(Scene, MeshIndex);
		if (!Mesh)
		{
			continue;
		}
		if (!Budget.TryConsumeElement(TEXT("imported mesh UID"), OutError))
		{
			return false;
		}

		FString RawName;
		if (!DecodeUfbxString(
				ltu_mesh_name(Mesh),
				TEXT("mesh name"),
				Budget,
				RawName,
				OutError))
		{
			return false;
		}
		FString MeshUid = MakeUfbxImportedElementName(
			RawName,
			TEXT("Mesh"),
			NamesUsed,
			&NextCollisionIndexByBase);
		if (!Budget.TryConsumeString(MeshUid, TEXT("mesh UID"), OutError))
		{
			return false;
		}
		const uint32 ElementId = ltu_mesh_element_id(Mesh);
		OutUidsByElementId.FindOrAdd(ElementId) = MoveTemp(MeshUid);
		OutSourceNamesByElementId.FindOrAdd(ElementId) = MoveTemp(RawName);
	}
	return true;
}

bool GatherUfbxMeshMaterialLayouts(
	const ltu_scene* Scene,
	const TMap<uint32, FString>& MeshUidsByElementId,
	const TMap<uint32, FString>& ImportedMaterialNames,
	const TMap<uint32, FString>& ImportedMaterialNamesWithNamespace,
	TArray<FUnityRawFbxMeshMaterialLayout>& OutLayouts,
	FMetadataExtractionBudget& Budget,
	FString& OutError)
{
	// UfbxMesh.cpp builds payload polygon groups by walking material_parts in
	// index order and dropping only empty parts. This is deliberately separate
	// from MeshNode slot dependencies: those are stored in a TMap and collapse
	// repeated uses of the same material name.
	for (size_t MeshIndex = 0;
		 MeshIndex < ltu_scene_mesh_count(Scene);
		 ++MeshIndex)
	{
		if (!Budget.TryConsumeTraversalStep(
				TEXT("mesh payload material layouts"),
				OutError))
		{
			return false;
		}
		const ltu_mesh* Mesh = ltu_scene_mesh_at(Scene, MeshIndex);
		if (!Mesh)
		{
			continue;
		}
		if (!Budget.TryConsumeElement(TEXT("mesh payload material layout"), OutError))
		{
			return false;
		}

		FUnityRawFbxMeshMaterialLayout& Layout = OutLayouts.AddDefaulted_GetRef();
		const FString* MeshUid = MeshUidsByElementId.Find(
			ltu_mesh_element_id(Mesh));
		if (!MeshUid || MeshUid->IsEmpty())
		{
			OutLayouts.Pop(EAllowShrinking::No);
			continue;
		}
		if (!Budget.TryConsumeString(
				*MeshUid,
				TEXT("mesh payload material layout UID"),
				OutError))
		{
			return false;
		}
		Layout.MeshUid = *MeshUid;

		const size_t PartCount = ltu_mesh_material_part_count(Mesh);
		if (PartCount > static_cast<size_t>(MAX_int32) ||
			PartCount > static_cast<size_t>(MaxMetadataTraversalSteps))
		{
			// Keep the remaining metadata usable. This mesh is simply ineligible
			// for exact section overrides and will preserve its imported baseline.
			continue;
		}

		Layout.bComplete = true;
		const size_t MaterialCount = ltu_mesh_material_count(Mesh);
		for (size_t PartIndex = 0; PartIndex < PartCount; ++PartIndex)
		{
			if (!Budget.TryConsumeTraversalStep(
					TEXT("mesh payload material parts"),
					OutError))
			{
				return false;
			}
			if (ltu_mesh_material_part_face_count(Mesh, PartIndex) == 0)
			{
				continue;
			}
			if (!Budget.TryConsumeElement(
					TEXT("mesh payload polygon group"),
					OutError))
			{
				return false;
			}

			FUnityRawFbxMeshMaterialPart& Part =
				Layout.PolygonGroups.AddDefaulted_GetRef();
			Part.RawMaterialIndex = static_cast<int32>(PartIndex);
			const ltu_material* Material = PartIndex < MaterialCount
				? ltu_mesh_material_at(Mesh, PartIndex)
				: nullptr;
			if (!Material)
			{
				// UE emits NAME_None for a material-less polygon group.
				continue;
			}

			const uint32 MaterialElementId =
				ltu_material_element_id(Material);
			const TOptional<FString> ImportedName = FindImportedElementName(
				ImportedMaterialNames,
				MaterialElementId);
			const TOptional<FString> ImportedNameWithNamespace =
				FindImportedElementName(
					ImportedMaterialNamesWithNamespace,
					MaterialElementId);
			if (!ImportedName.IsSet() || !ImportedNameWithNamespace.IsSet())
			{
				// UE still emits this group; only its name is unknown. Slot
				// provenance follows group order and needs no name.
				continue;
			}
			if (!Budget.TryConsumeString(
					ImportedName.GetValue(),
					TEXT("mesh payload material name"),
					OutError) ||
				!Budget.TryConsumeString(
					ImportedNameWithNamespace.GetValue(),
					TEXT("mesh payload namespaced material name"),
					OutError))
			{
				return false;
			}
			Part.ImportedMaterialName = ImportedName.GetValue();
			Part.ImportedMaterialNameWithNamespace =
				ImportedNameWithNamespace.GetValue();
		}
	}
	return true;
}

bool BuildUfbxImportedMorphElementNames(
	const ltu_scene* Scene,
	TMap<uint32, FString>& OutNamesByElementId,
	FMetadataExtractionBudget& Budget,
	FString& OutError)
{
	TSet<FString> NamesUsed;
	TMap<FString, int32> NextCollisionIndexByBase;
	auto AddElementName = [&OutNamesByElementId, &NamesUsed, &NextCollisionIndexByBase, &Budget, &OutError](
		uint32 ElementId,
		const ltu_string& RawValue,
		const TCHAR* Context)
	{
		if (!OutNamesByElementId.Contains(ElementId))
		{
			if (!Budget.TryConsumeElement(TEXT("imported morph element name"), OutError))
			{
				return false;
			}
			FString RawName;
			if (!DecodeUfbxString(RawValue, Context, Budget, RawName, OutError))
			{
				return false;
			}
			FString ImportedName = MakeUfbxImportedElementName(
				RawName,
				FString(),
				NamesUsed,
				&NextCollisionIndexByBase);
			if (!Budget.TryConsumeString(ImportedName, TEXT("imported morph element name"), OutError))
			{
				return false;
			}
			OutNamesByElementId.Add(ElementId, MoveTemp(ImportedName));
		}
		return true;
	};

	// Match FUfbxMesh::AddAllMeshes(): ElementNames are allocated in scene mesh,
	// deformer, channel, keyframe order and shared across those element types.
	for (size_t MeshIndex = 0; MeshIndex < ltu_scene_mesh_count(Scene); ++MeshIndex)
	{
		if (!Budget.TryConsumeTraversalStep(TEXT("morph meshes"), OutError))
		{
			return false;
		}
		const ltu_mesh* Mesh = ltu_scene_mesh_at(Scene, MeshIndex);
		if (!Mesh)
		{
			continue;
		}
		for (size_t DeformerIndex = 0; DeformerIndex < ltu_mesh_blend_deformer_count(Mesh); ++DeformerIndex)
		{
			if (!Budget.TryConsumeTraversalStep(TEXT("morph deformers"), OutError))
			{
				return false;
			}
			const ltu_blend_deformer* Deformer = ltu_mesh_blend_deformer_at(Mesh, DeformerIndex);
			if (!Deformer)
			{
				continue;
			}
			if (!AddElementName(
				ltu_blend_deformer_element_id(Deformer),
				ltu_blend_deformer_name(Deformer),
				TEXT("blend deformer name")))
			{
				return false;
			}
			for (size_t ChannelIndex = 0; ChannelIndex < ltu_blend_deformer_channel_count(Deformer); ++ChannelIndex)
			{
				if (!Budget.TryConsumeTraversalStep(TEXT("morph channels"), OutError))
				{
					return false;
				}
				const ltu_blend_channel* Channel = ltu_blend_deformer_channel_at(Deformer, ChannelIndex);
				if (!Channel)
				{
					continue;
				}
				if (!AddElementName(
					ltu_blend_channel_element_id(Channel),
					ltu_blend_channel_name(Channel),
					TEXT("blend channel name")))
				{
					return false;
				}
				const size_t KeyframeCount = ltu_blend_channel_keyframe_count(Channel);
				if (!UfbxChannelUsesImportedShapeElementNames(KeyframeCount))
				{
					continue;
				}
				for (size_t FrameIndex = 0; FrameIndex < KeyframeCount; ++FrameIndex)
				{
					if (!Budget.TryConsumeTraversalStep(TEXT("morph keyframes"), OutError))
					{
						return false;
					}
					const ltu_blend_shape* Shape = ltu_blend_channel_keyframe_shape_at(Channel, FrameIndex);
					if (Shape)
					{
						if (!AddElementName(
							ltu_blend_shape_element_id(Shape),
							ltu_blend_shape_name(Shape),
							TEXT("blend shape name")))
						{
							return false;
						}
					}
				}
			}
		}
	}
	return true;
}

int64 EstimateSharedTextureReferencesResidentBytes(const TArray<FUnityRawFbxMaterialSlot>& MaterialSlots);


bool GatherUe58CommonJointRoots(
	const ltu_scene* Scene,
	TSet<const ltu_node*>& OutRoots,
	FMetadataExtractionBudget& Budget,
	FString& OutError)
{
	OutRoots.Reset();
	TSet<const ltu_node*> SeedNodes;
	for (size_t NodeIndex = 0; NodeIndex < ltu_scene_node_count(Scene); ++NodeIndex)
	{
		if (!Budget.TryConsumeTraversalStep(TEXT("UE 5.8 skeleton seed nodes"), OutError))
		{
			return false;
		}
		const ltu_node* Node = ltu_scene_node_at(Scene, NodeIndex);
		if (Node && ltu_node_is_bone(Node) != 0)
		{
			SeedNodes.Add(Node);
		}
	}

	// UE also treats cluster-referenced nodes as skeleton seeds when the FBX
	// node itself has no bone attribute. Deliberately inspect only deformers
	// attached to scene meshes, matching FUfbxScene rather than admitting an
	// orphan scene-wide deformer that the engine importer ignores.
	for (size_t MeshIndex = 0; MeshIndex < ltu_scene_mesh_count(Scene); ++MeshIndex)
	{
		if (!Budget.TryConsumeTraversalStep(TEXT("UE 5.8 skinned meshes"), OutError))
		{
			return false;
		}
		const ltu_mesh* Mesh = ltu_scene_mesh_at(Scene, MeshIndex);
		if (!Mesh)
		{
			continue;
		}
		for (size_t DeformerIndex = 0;
			 DeformerIndex < ltu_mesh_skin_deformer_count(Mesh);
			 ++DeformerIndex)
		{
			if (!Budget.TryConsumeTraversalStep(TEXT("UE 5.8 mesh skin deformers"), OutError))
			{
				return false;
			}
			const ltu_skin_deformer* Deformer =
				ltu_mesh_skin_deformer_at(Mesh, DeformerIndex);
			if (!Deformer)
			{
				continue;
			}
			for (size_t ClusterIndex = 0;
				 ClusterIndex < ltu_skin_deformer_cluster_count(Deformer);
				 ++ClusterIndex)
			{
				if (!Budget.TryConsumeTraversalStep(TEXT("UE 5.8 skin clusters"), OutError))
				{
					return false;
				}
				const ltu_skin_cluster* Cluster =
					ltu_skin_deformer_cluster_at(Deformer, ClusterIndex);
				if (Cluster)
				{
					if (const ltu_node* BoneNode = ltu_skin_cluster_bone_node(Cluster))
					{
						SeedNodes.Add(BoneNode);
					}
				}
			}
		}
	}

	for (const ltu_node* SeedNode : SeedNodes)
	{
		const ltu_node* SkeletonRoot =
			ltu_find_unreal_skeleton_root(Scene, SeedNode);
		if (SkeletonRoot)
		{
			OutRoots.Add(SkeletonRoot);
		}
	}
	return true;
}

bool GatherUe58HierarchyRoots(
	const ltu_scene* Scene,
	TArray<const ltu_node*>& OutRoots,
	FMetadataExtractionBudget& Budget,
	FString& OutError)
{
	OutRoots.Reset();
	if (!Scene)
	{
		return false;
	}

	const ltu_node* SceneRoot = ltu_scene_root_node(Scene);
	if (SceneRoot)
	{
		OutRoots.Add(SceneRoot);
	}

	// FUfbxScene::InitHierarchy() translates the declared scene root first, then
	// every additional node whose uFBX parent is null in scene-array order. The
	// bridge deliberately exposes no parent pointer, so derive the same set from
	// the complete child relation instead of assuming every node is reachable from
	// the declared root.
	TSet<const ltu_node*> ChildNodes;
	for (size_t NodeIndex = 0; NodeIndex < ltu_scene_node_count(Scene); ++NodeIndex)
	{
		if (!Budget.TryConsumeTraversalStep(
				TEXT("UE 5.8 hierarchy roots"),
				OutError))
		{
			return false;
		}
		const ltu_node* Node = ltu_scene_node_at(Scene, NodeIndex);
		if (!Node)
		{
			continue;
		}
		for (size_t ChildIndex = 0;
			 ChildIndex < ltu_node_child_count(Node);
			 ++ChildIndex)
		{
			if (!Budget.TryConsumeTraversalStep(
					TEXT("UE 5.8 hierarchy children"),
					OutError))
			{
				return false;
			}
			if (const ltu_node* Child = ltu_node_child_at(Node, ChildIndex))
			{
				ChildNodes.Add(Child);
			}
		}
	}
	for (size_t NodeIndex = 0; NodeIndex < ltu_scene_node_count(Scene); ++NodeIndex)
	{
		if (!Budget.TryConsumeTraversalStep(
				TEXT("UE 5.8 disconnected hierarchy roots"),
				OutError))
		{
			return false;
		}
		const ltu_node* Node = ltu_scene_node_at(Scene, NodeIndex);
		if (Node && Node != SceneRoot && !ChildNodes.Contains(Node))
		{
			OutRoots.AddUnique(Node);
		}
	}
	return !OutRoots.IsEmpty();
}

struct FUe58ImportedNodeIdentity
{
	FString UidSegment;
};

bool BuildImportedNodeIdentities(
	const ltu_scene* Scene,
	TMap<const ltu_node*, FUe58ImportedNodeIdentity>& OutNodeIdentities,
	FMetadataExtractionBudget& Budget,
	FString& OutError)
{
	OutNodeIdentities.Reset();
	TSet<FString> NodeNamesUsed;
	TMap<FString, int32> LastNamedNodeNumberBySanitizedName;
	TMap<FString, int32> LastUnnamedNodeNumberBySanitizedName;
	const ltu_node* SceneRoot = ltu_scene_root_node(Scene);
	for (size_t NodeIndex = 0; NodeIndex < ltu_scene_node_count(Scene); ++NodeIndex)
	{
		if (!Budget.TryConsumeTraversalStep(TEXT("imported node identities"), OutError))
		{
			return false;
		}
		const ltu_node* Node = ltu_scene_node_at(Scene, NodeIndex);
		if (!Node)
		{
			continue;
		}

		FString RawName;
		if (Node == SceneRoot)
		{
			RawName = LegacyRootNodeName;
		}
		else if (!DecodeUfbxString(
				ltu_node_name(Node),
				TEXT("node name"),
				Budget,
				RawName,
				OutError))
		{
			return false;
		}

		// The node names UE 5.8's uFBX import gives (observed behavior): an unnamed node
		// is called "Node"; a name whose sanitized form is taken gets the first free
		// number, after "_ncl_" for unnamed nodes and directly otherwise.
		const bool bUnnamed = RawName.IsEmpty();
		const FString SourceName = bUnnamed ? FString(TEXT("Node")) : RawName;
		const TCHAR* const NumberSeparator = bUnnamed ? TEXT("_ncl_") : TEXT("");
		FString SanitizedSourceName = SourceName;
		UE::Interchange::SanitizeName(SanitizedSourceName);
		// Numbers already handed out for this sanitized name are never free again, so the
		// search resumes after the last one.
		int32& LastNumber = (bUnnamed
			? LastUnnamedNodeNumberBySanitizedName
			: LastNamedNodeNumberBySanitizedName).FindOrAdd(SanitizedSourceName, 0);
		FString NumberSuffix;
		while (NodeNamesUsed.Contains(SanitizedSourceName + NumberSuffix))
		{
			NumberSuffix = NumberSeparator + LexToString(++LastNumber);
		}
		NodeNamesUsed.Add(SanitizedSourceName + NumberSuffix);

		FUe58ImportedNodeIdentity& Identity = OutNodeIdentities.Add(Node);
		Identity.UidSegment = SourceName + NumberSuffix;
		UE::Interchange::SanitizeName(Identity.UidSegment);
		if (!Budget.TryConsumeElement(TEXT("imported node identity"), OutError) ||
			!Budget.TryConsumeString(
				Identity.UidSegment,
				TEXT("imported node UID segment"),
				OutError))
		{
			return false;
		}
	}
	return true;
}

bool GatherObjectNodeAndDescendants(
	const ltu_node* Node,
	const FString& ParentRelativePath,
	bool bIsTopLevel,
	bool bParentRelativePathIsKnown,
	const FString& ParentImportedNodeUid,
	bool bParentImportedNodeUidIsKnown,
	bool bTranslatedIntoInterchange,
	const TSet<const ltu_node*>& CommonJointRoots,
	const TMap<const ltu_node*, FUe58ImportedNodeIdentity>& ImportedNodeIdentities,
	const TMap<uint32, FString>& MeshUidsByElementId,
	const TMap<uint32, FString>& MeshSourceNamesByElementId,
	const FUnityModelImporterNodeNameMap& UnityNodeNames,
	bool bParentIsInSkeleton,
	TMap<const ltu_node*, int32>& OutNodeIndicesBySource,
	TArray<FUnityRawFbxObjectNode>& OutNodes,
	FMetadataExtractionBudget& Budget,
	FString& OutError)
{
	if (!Node)
	{
		return true;
	}

	FString NodeName;
	if (!DecodeUfbxString(
			ltu_node_name(Node),
			TEXT("object node name"),
			Budget,
			NodeName,
			OutError))
	{
		return false;
	}
	// Preserve the legacy ModelImporter ID traversal: unnamed nodes and their
	// subtrees are not registered as Unity object-name aliases.
	if (NodeName.IsEmpty())
	{
		return true;
	}
	if (!Budget.TryConsumeElement(TEXT("object node"), OutError))
	{
		return false;
	}

	// ModelImporter uniques duplicate names before it registers paths and
	// fileIDs; an unproven name leaves this path and every path below unknown.
	const TOptional<FString>* UnityNodeName = UnityNodeNames.Find(Node);
	const bool bHasUnityNodeName = UnityNodeName && UnityNodeName->IsSet();
	const bool bRelativePathIsKnown = bParentRelativePathIsKnown && bHasUnityNodeName;
	FString RelativePath = bRelativePathIsKnown
		? MakeNodePath(ParentRelativePath, UnityNodeName->GetValue())
		: FString();
	const FUe58ImportedNodeIdentity* NodeIdentity =
		ImportedNodeIdentities.Find(Node);
	const bool bImportedNodeUidIsKnown =
		bTranslatedIntoInterchange &&
		bParentImportedNodeUidIsKnown &&
		NodeIdentity != nullptr;
	const FString ImportedNodeUid = bImportedNodeUidIsKnown
		? MakeImportedNodeUid(
			ParentImportedNodeUid,
			NodeIdentity->UidSegment)
		: FString();
	const FString UnityName = bHasUnityNodeName ? UnityNodeName->GetValue() : FString();
	if (!Budget.TryConsumeString(UnityName, TEXT("object node ModelImporter name"), OutError) ||
		!Budget.TryConsumeString(RelativePath, TEXT("object node path"), OutError) ||
		!Budget.TryConsumeString(
			ImportedNodeUid,
			TEXT("imported object node UID"),
			OutError))
	{
		return false;
	}
	const int32 RawNodeIndex = OutNodes.AddDefaulted();
	FUnityRawFbxObjectNode& RawNode = OutNodes[RawNodeIndex];
	RawNode.SourceElementId = ltu_node_element_id(Node);
	OutNodeIndicesBySource.Add(Node, RawNodeIndex);
	RawNode.SourceName = MoveTemp(NodeName);
	RawNode.Name = UnityName;
	RawNode.RelativePath = RelativePath;
	RawNode.ImportedNodeUid = ImportedNodeUid;
	RawNode.bIsTopLevel = bIsTopLevel;
	const ltu_mesh* NodeMesh = ltu_node_mesh(Node);
	RawNode.bHasMesh = NodeMesh != nullptr;
	if (NodeMesh)
	{
		const uint32 MeshElementId = ltu_mesh_element_id(NodeMesh);
		RawNode.MeshUid = MeshUidsByElementId.FindRef(MeshElementId);
		RawNode.SourceMeshName =
			MeshSourceNamesByElementId.FindRef(MeshElementId);
	}
	RawNode.bUsesSkinnedMeshRenderer = NodeMesh &&
		(ltu_mesh_skin_deformer_count(NodeMesh) > 0 ||
		 ltu_mesh_blend_deformer_count(NodeMesh) > 0);
	const bool bNodeIsInSkeleton =
		bParentIsInSkeleton || CommonJointRoots.Contains(Node);
	RawNode.bIsImportedJoint =
		ltu_node_is_bone(Node) != 0 || bNodeIsInSkeleton;
	if (RawNode.bIsImportedJoint || RawNode.bIsTopLevel)
	{
		// Imported joints consume reference-pose overrides. Top-level nodes also
		// establish the independently imported model component basis used when a
		// SkeletalMesh prefab is attached below a bone from another FBX.
		RawNode.bHasFiniteUnbakedLocalTransform = TryReadLocalTransform(
			Node,
			false,
			RawNode.UnbakedLocalPosition,
			RawNode.UnbakedLocalRotation,
			RawNode.UnbakedLocalScale);
		TryReadLocalTransformMapping(
			Node,
			false,
			RawNode.UnbakedToUnrealLocalMapping);
		RawNode.bHasFiniteBakedLocalTransform = TryReadLocalTransform(
			Node,
			true,
			RawNode.BakedLocalPosition,
			RawNode.BakedLocalRotation,
			RawNode.BakedLocalScale);
		TryReadLocalTransformMapping(
			Node,
			true,
			RawNode.BakedToUnrealLocalMapping);
	}

	// UE 5.8 creates the LOD-group scene node itself, but deliberately does not
	// translate any of its children into the Interchange node container. Keep
	// gathering their raw ModelImporter identities, while leaving their imported
	// node UIDs unresolved so no consumer can target a non-existent scene node.
	const bool bChildrenTranslatedIntoInterchange =
		bTranslatedIntoInterchange && ltu_node_is_lod_group(Node) == 0;
	for (size_t ChildIndex = 0; ChildIndex < ltu_node_child_count(Node); ++ChildIndex)
	{
		if (!Budget.TryConsumeTraversalStep(TEXT("object nodes"), OutError))
		{
			return false;
		}
		if (!GatherObjectNodeAndDescendants(
				ltu_node_child_at(Node, ChildIndex),
				RelativePath,
				false,
				bRelativePathIsKnown,
				ImportedNodeUid,
				bImportedNodeUidIsKnown,
				bChildrenTranslatedIntoInterchange,
				CommonJointRoots,
				ImportedNodeIdentities,
				MeshUidsByElementId,
				MeshSourceNamesByElementId,
				UnityNodeNames,
				bNodeIsInSkeleton,
				OutNodeIndicesBySource,
				OutNodes,
				Budget,
				OutError))
		{
			return false;
		}
	}
	return true;
}

bool GatherObjectNodes(
	const ltu_node* Parent,
	const FString& ParentRelativePath,
	const TSet<const ltu_node*>& CommonJointRoots,
	const TMap<const ltu_node*, FUe58ImportedNodeIdentity>& ImportedNodeIdentities,
	const TMap<uint32, FString>& MeshUidsByElementId,
	const TMap<uint32, FString>& MeshSourceNamesByElementId,
	const FUnityModelImporterNodeNameMap& UnityNodeNames,
	bool bParentIsInSkeleton,
	TMap<const ltu_node*, int32>& OutNodeIndicesBySource,
	TArray<FUnityRawFbxObjectNode>& OutNodes,
	FMetadataExtractionBudget& Budget,
	FString& OutError)
{
	if (!Parent)
	{
		return true;
	}
	const FUe58ImportedNodeIdentity* ParentIdentity =
		ImportedNodeIdentities.Find(Parent);
	const bool bParentImportedNodeUidIsKnown = ParentIdentity != nullptr;
	const FString ParentImportedNodeUid = ParentIdentity
		? MakeImportedNodeUid(FString(), ParentIdentity->UidSegment)
		: FString();
	const bool bChildrenTranslatedIntoInterchange =
		ltu_node_is_lod_group(Parent) == 0;
	for (size_t ChildIndex = 0; ChildIndex < ltu_node_child_count(Parent); ++ChildIndex)
	{
		if (!Budget.TryConsumeTraversalStep(TEXT("object nodes"), OutError) ||
			!GatherObjectNodeAndDescendants(
				ltu_node_child_at(Parent, ChildIndex),
				ParentRelativePath,
				true,
				true,
				ParentImportedNodeUid,
				bParentImportedNodeUidIsKnown,
				bChildrenTranslatedIntoInterchange,
				CommonJointRoots,
				ImportedNodeIdentities,
				MeshUidsByElementId,
				MeshSourceNamesByElementId,
				UnityNodeNames,
				bParentIsInSkeleton,
				OutNodeIndicesBySource,
				OutNodes,
				Budget,
				OutError))
		{
			return false;
		}
	}
	return true;
}

bool GatherMaterialTextureReferences(
	const ltu_material* Material,
	FMetadataExtractionBudget& Budget,
	TSharedPtr<const TArray<FUnityRawFbxTextureReference>, ESPMode::ThreadSafe>& OutTextures,
	FString& OutError)
{
	TSharedPtr<TArray<FUnityRawFbxTextureReference>, ESPMode::ThreadSafe> MutableTextures =
		MakeShared<TArray<FUnityRawFbxTextureReference>, ESPMode::ThreadSafe>();
	OutTextures = MutableTextures;
	if (!Material)
	{
		return true;
	}

	TArray<const ltu_texture*> PendingTextures;
	auto PushTexture = [&PendingTextures, &Budget, &OutError](const ltu_texture* Texture)
	{
		if (!Budget.TryConsumeTraversalStep(TEXT("material texture graph"), OutError))
		{
			return false;
		}
		if (!Texture)
		{
			return true;
		}
		if (PendingTextures.Num() >= MaxPendingTextureGraphNodes)
		{
			OutError = FString::Printf(
				TEXT("FBX material texture graph pending-node budget exceeded (limit: %d)."),
				MaxPendingTextureGraphNodes);
			return false;
		}
		PendingTextures.Add(Texture);
		return true;
	};

	// Reverse-push each root so the iterative DFS retains the recursive uFBX
	// order: material textures, layers, file textures, then shader main texture.
	const size_t MaterialTextureCount = ltu_material_texture_count(Material);
	for (size_t TextureIndex = MaterialTextureCount; TextureIndex > 0; --TextureIndex)
	{
		if (!PushTexture(ltu_material_texture_at(Material, TextureIndex - 1)))
		{
			return false;
		}
	}

	TSet<uint32> VisitedTextureIds;
	while (!PendingTextures.IsEmpty())
	{
		const ltu_texture* Texture = PendingTextures.Pop(EAllowShrinking::No);
		const uint32 TextureId = ltu_texture_element_id(Texture);
		if (VisitedTextureIds.Contains(TextureId))
		{
			continue;
		}
		VisitedTextureIds.Add(TextureId);
		if (!Budget.TryConsumeElement(TEXT("material texture reference"), OutError))
		{
			return false;
		}

		FUnityRawFbxTextureReference& Reference = MutableTextures->AddDefaulted_GetRef();
		if (!DecodeUfbxString(ltu_texture_name(Texture), TEXT("texture name"), Budget, Reference.Name, OutError) ||
			!DecodeUfbxString(ltu_texture_absolute_filename(Texture), TEXT("texture absolute filename"), Budget, Reference.AbsoluteFilename, OutError) ||
			!DecodeUfbxString(ltu_texture_relative_filename(Texture), TEXT("texture relative filename"), Budget, Reference.RelativeFilename, OutError))
		{
			return false;
		}

		if (!PushTexture(ltu_texture_shader_main_texture(Texture)))
		{
			return false;
		}
		const size_t FileTextureCount = ltu_texture_file_texture_count(Texture);
		for (size_t FileTextureIndex = FileTextureCount; FileTextureIndex > 0; --FileTextureIndex)
		{
			if (!PushTexture(ltu_texture_file_texture_at(Texture, FileTextureIndex - 1)))
			{
				return false;
			}
		}
		const size_t LayerCount = ltu_texture_layer_count(Texture);
		for (size_t LayerIndex = LayerCount; LayerIndex > 0; --LayerIndex)
		{
			if (!PushTexture(ltu_texture_layer_at(Texture, LayerIndex - 1)))
			{
				return false;
			}
		}
	}
	return true;
}

bool GatherMaterialBaseColorTextureName(
	const ltu_material* Material,
	FMetadataExtractionBudget& Budget,
	FString& OutName,
	FString& OutError)
{
	OutName.Reset();
	const ltu_texture* Texture = ltu_material_base_color_texture(Material);
	if (!Texture)
	{
		return true;
	}

	auto TryTextureIdentity = [&Budget, &OutName, &OutError](
		ltu_string Value,
		const TCHAR* Label)
	{
		FString Decoded;
		if (!DecodeUfbxString(Value, Label, Budget, Decoded, OutError))
		{
			return false;
		}
		Decoded.ReplaceInline(TEXT("\\"), TEXT("/"));
		Decoded = FPaths::GetBaseFilename(Decoded);
		Decoded.TrimStartAndEndInline();
		if (!Decoded.IsEmpty())
		{
			OutName = MoveTemp(Decoded);
		}
		return true;
	};

	// Unity's BasedOnTextureName rule uses the diffuse texture asset name. The
	// authored relative filename is the closest stable representation of that
	// identity; absolute filename and FBX texture name are deterministic fallbacks.
	if (!TryTextureIdentity(
			ltu_texture_relative_filename(Texture),
			TEXT("base-color texture relative filename")))
	{
		return false;
	}
	if (!OutName.IsEmpty())
	{
		return true;
	}
	if (!TryTextureIdentity(
			ltu_texture_absolute_filename(Texture),
			TEXT("base-color texture absolute filename")))
	{
		return false;
	}
	if (!OutName.IsEmpty())
	{
		return true;
	}
	return TryTextureIdentity(
		ltu_texture_name(Texture),
		TEXT("base-color texture name"));
}

bool GatherUnitySubMeshLayout(
	const ltu_mesh* Mesh,
	int32 NodeMaterialCount,
	TArray<int32>& OutRawMaterialIndices,
	bool& bOutAuthoritative,
	FMetadataExtractionBudget& Budget,
	FString& OutError)
{
	OutRawMaterialIndices.Reset();
	bOutAuthoritative = false;
	if (!Mesh)
	{
		return true;
	}

	const size_t FaceCount = ltu_mesh_face_count(Mesh);
	if (FaceCount == 0)
	{
		// Unity 2022.3 gives a face-less FBX mesh one empty submesh and a single
		// Default-Material entry, so nothing is drawn; no slot is recorded here.
		bOutAuthoritative = true;
		return true;
	}
	if (FaceCount > static_cast<size_t>(MAX_int32) ||
		FaceCount > static_cast<size_t>(MaxMetadataTraversalSteps))
	{
		return true;
	}

	const size_t PartCount = ltu_mesh_material_part_count(Mesh);
	const size_t UsageOrderCount =
		ltu_mesh_material_part_usage_order_count(Mesh);
	if (PartCount == 0 || UsageOrderCount != PartCount)
	{
		return true;
	}

	TSet<uint32> SeenParts;
	uint64 CoveredFaceCount = 0;
	for (size_t UsageIndex = 0; UsageIndex < UsageOrderCount; ++UsageIndex)
	{
		if (!Budget.TryConsumeTraversalStep(
				TEXT("Unity submesh material-part usage order"),
				OutError))
		{
			return false;
		}
		const uint32 PartIndex =
			ltu_mesh_material_part_usage_order_at(Mesh, UsageIndex);
		if (PartIndex >= PartCount || SeenParts.Contains(PartIndex))
		{
			OutRawMaterialIndices.Reset();
			return true;
		}
		SeenParts.Add(PartIndex);

		const size_t PartFaceCount =
			ltu_mesh_material_part_face_count(Mesh, PartIndex);
		if (PartFaceCount > FaceCount)
		{
			OutRawMaterialIndices.Reset();
			return true;
		}
		CoveredFaceCount += static_cast<uint64>(PartFaceCount);
		if (PartFaceCount == 0)
		{
			// Unity compacts unused FBX material parts out of both submeshes and
			// Renderer.sharedMaterials; the rest follow first face use
			// (measured in Unity 2022.3).
			continue;
		}

		int32 RawMaterialIndex = INDEX_NONE;
		if (PartIndex < static_cast<uint32>(FMath::Max(NodeMaterialCount, 0)))
		{
			RawMaterialIndex = static_cast<int32>(PartIndex);
		}
		else if (!(NodeMaterialCount == 0 && PartCount == 1 &&
				   PartIndex == 0))
		{
			OutRawMaterialIndices.Reset();
			return true;
		}
		if (!Budget.TryConsumeElement(TEXT("Unity submesh layout"), OutError))
		{
			return false;
		}
		OutRawMaterialIndices.Add(RawMaterialIndex);
	}

	if (SeenParts.Num() != static_cast<int32>(PartCount) ||
		CoveredFaceCount != static_cast<uint64>(FaceCount) ||
		OutRawMaterialIndices.IsEmpty())
	{
		OutRawMaterialIndices.Reset();
		return true;
	}

	bOutAuthoritative = true;
	return true;
}

bool GatherUsedMaterialIndices(
	const ltu_mesh* Mesh,
	int32 MaterialCount,
	TSet<int32>& OutIndices,
	FMetadataExtractionBudget& Budget,
	FString& OutError)
{
	OutIndices.Reset();
	if (!Mesh || MaterialCount <= 0)
	{
		return true;
	}
	// UE 5.8's uFBX Interchange importer only creates a skeletal material
	// slot when the corresponding material part owns at least one face.
	// A zero-face helper mesh therefore contributes no imported slots even
	// when FBX lists materials on its node.
	const size_t FaceCount = ltu_mesh_face_count(Mesh);
	if (FaceCount == 0)
	{
		return true;
	}

	auto AddIndex = [&OutIndices, MaterialCount](uint32 MaterialIndex)
	{
		OutIndices.Add(MaterialIndex < static_cast<uint32>(MaterialCount) ? static_cast<int32>(MaterialIndex) : 0);
	};

	const size_t FaceMaterialCount = ltu_mesh_face_material_count(Mesh);
	if (FaceMaterialCount == 0)
	{
		// Without a polygon material layer, UE's legacy FBX importer treats every
		// face as material 0; this mirrors that behaviour.
		AddIndex(0);
		return true;
	}

	for (size_t FaceIndex = 0; FaceIndex < FaceCount; ++FaceIndex)
	{
		if (!Budget.TryConsumeTraversalStep(TEXT("mesh face materials"), OutError))
		{
			return false;
		}
		AddIndex(FaceIndex < FaceMaterialCount ? ltu_mesh_face_material_at(Mesh, FaceIndex) : 0);
		if (OutIndices.Num() >= MaterialCount)
		{
			break;
		}
	}
	return true;
}

bool IsIdentityLocalScale(const ltu_node* Node)
{
	if (!Node)
	{
		return false;
	}
	const ltu_vec3 Scale = ltu_node_local_scale(Node);
	return Scale.x == 1.0 && Scale.y == 1.0 && Scale.z == 1.0;
}

bool TryHasUfbxSkeletalBoneCluster(
	const ltu_mesh* Mesh,
	FMetadataExtractionBudget& Budget,
	FString& OutError,
	bool& bOutHasBoneCluster)
{
	bOutHasBoneCluster = false;
	if (!Mesh)
	{
		return true;
	}

	// Match UE 5.8 FUfbxMesh::IsSkinnedMesh(): an attached skin deformer by
	// itself is insufficient. At least one cluster must resolve to a bone node.
	for (size_t DeformerIndex = 0; DeformerIndex < ltu_mesh_skin_deformer_count(Mesh); ++DeformerIndex)
	{
		if (!Budget.TryConsumeTraversalStep(TEXT("skin deformers"), OutError))
		{
			return false;
		}
		const ltu_skin_deformer* Deformer = ltu_mesh_skin_deformer_at(Mesh, DeformerIndex);
		if (!Deformer)
		{
			continue;
		}
		for (size_t ClusterIndex = 0; ClusterIndex < ltu_skin_deformer_cluster_count(Deformer); ++ClusterIndex)
		{
			if (!Budget.TryConsumeTraversalStep(TEXT("skin clusters"), OutError))
			{
				return false;
			}
			const ltu_skin_cluster* Cluster = ltu_skin_deformer_cluster_at(Deformer, ClusterIndex);
			if (Cluster && ltu_skin_cluster_bone_node(Cluster))
			{
				bOutHasBoneCluster = true;
				return true;
			}
		}
	}
	return true;
}

bool GatherMaterialSlots(
	const ltu_node* Node,
	const FString& ParentPath,
	bool bIsSceneRoot,
	const TMap<uint32, FString>& ImportedMaterialNames,
	const TMap<uint32, FString>& ImportedMaterialNamesWithNamespace,
	TMap<uint32, TSharedPtr<const TArray<FUnityRawFbxTextureReference>, ESPMode::ThreadSafe>>& TextureReferencesByMaterialId,
	const TMap<const ltu_node*, int32>& NodeIndicesBySource,
	TArray<FUnityRawFbxObjectNode>& ObjectNodes,
	TArray<FUnityRawFbxMaterialSlot>& OutSlots,
	FMetadataExtractionBudget& Budget,
	FString& OutError)
{
	if (!Node)
	{
		return true;
	}

	FString NodeName;
	if (bIsSceneRoot)
	{
		NodeName = LegacyRootNodeName;
		if (!Budget.TryConsumeString(NodeName, TEXT("material root node name"), OutError))
		{
			return false;
		}
	}
	else if (!DecodeUfbxString(ltu_node_name(Node), TEXT("material node name"), Budget, NodeName, OutError))
	{
		return false;
	}
	FString NodePath = MakeNodePath(ParentPath, NodeName);
	if (!Budget.TryConsumeString(NodePath, TEXT("material node path"), OutError))
	{
		return false;
	}
	const ltu_mesh* Mesh = ltu_node_mesh(Node);
	FString MeshUid;
	FString ImportedNodeUid;
	if (const int32* RawNodeIndex = NodeIndicesBySource.Find(Node);
		RawNodeIndex && ObjectNodes.IsValidIndex(*RawNodeIndex))
	{
		MeshUid = ObjectNodes[*RawNodeIndex].MeshUid;
		ImportedNodeUid = ObjectNodes[*RawNodeIndex].ImportedNodeUid;
	}
	bool bSkeletalMeshNode = false;
	if (!TryHasUfbxSkeletalBoneCluster(Mesh, Budget, OutError, bSkeletalMeshNode))
	{
		return false;
	}
	const int32 MaterialCount = static_cast<int32>(FMath::Min<size_t>(ltu_node_material_count(Node), MAX_int32));
	TArray<int32> UnitySubMeshRawMaterialIndices;
	bool bHasAuthoritativeUnitySubMeshLayout = false;
	if (!GatherUnitySubMeshLayout(
			Mesh,
			MaterialCount,
			UnitySubMeshRawMaterialIndices,
			bHasAuthoritativeUnitySubMeshLayout,
			Budget,
			OutError))
	{
		return false;
	}
	if (const int32* RawNodeIndex = NodeIndicesBySource.Find(Node);
		RawNodeIndex && ObjectNodes.IsValidIndex(*RawNodeIndex))
	{
		FUnityRawFbxObjectNode& RawNode = ObjectNodes[*RawNodeIndex];
		RawNode.bHasAuthoritativeUnityMaterialArraySize =
			bHasAuthoritativeUnitySubMeshLayout;
		RawNode.UnityMaterialArraySize =
			bHasAuthoritativeUnitySubMeshLayout
				? UnitySubMeshRawMaterialIndices.Num()
				: 0;
	}
	TSet<int32> UsedMaterialIndices;
	if (bHasAuthoritativeUnitySubMeshLayout)
	{
		for (const int32 RawMaterialIndex : UnitySubMeshRawMaterialIndices)
		{
			if (RawMaterialIndex != INDEX_NONE)
			{
				UsedMaterialIndices.Add(RawMaterialIndex);
			}
		}
	}
	else if (bSkeletalMeshNode)
	{
		if (!GatherUsedMaterialIndices(Mesh, MaterialCount, UsedMaterialIndices, Budget, OutError))
		{
			return false;
		}
	}

	for (int32 MaterialIndex = 0; MaterialIndex < MaterialCount; ++MaterialIndex)
	{
		if (!Budget.TryConsumeTraversalStep(TEXT("node materials"), OutError))
		{
			return false;
		}
		const ltu_material* Material = ltu_node_material_at(Node, MaterialIndex);
		if (!Material)
		{
			continue;
		}
		if (!Budget.TryConsumeElement(TEXT("material slot"), OutError))
		{
			return false;
		}

		FUnityRawFbxMaterialSlot& Slot = OutSlots.AddDefaulted_GetRef();
		if (!DecodeUfbxString(ltu_material_name(Material), TEXT("material slot name"), Budget, Slot.MaterialName, OutError))
		{
			return false;
		}
		Slot.MaterialElementId = ltu_material_element_id(Material);
		if (!GatherMaterialBaseColorTextureName(
				Material,
				Budget,
				Slot.BaseColorTextureName,
				OutError))
		{
			return false;
		}
		Slot.ImportedMaterialName = FindImportedElementName(
			ImportedMaterialNames,
			ltu_material_element_id(Material));
		Slot.ImportedMaterialNameWithNamespace = FindImportedElementName(
			ImportedMaterialNamesWithNamespace,
			ltu_material_element_id(Material));
		if (Slot.ImportedMaterialName.IsSet() &&
			!Budget.TryConsumeString(Slot.ImportedMaterialName.GetValue(), TEXT("material slot imported name"), OutError))
		{
			return false;
		}
		if (Slot.ImportedMaterialNameWithNamespace.IsSet() &&
			!Budget.TryConsumeString(
				Slot.ImportedMaterialNameWithNamespace.GetValue(),
				TEXT("material slot imported namespaced name"),
				OutError))
		{
			return false;
		}
		if (!Budget.TryConsumeString(NodeName, TEXT("material slot node name"), OutError) ||
			!Budget.TryConsumeString(NodePath, TEXT("material slot node path"), OutError) ||
			!Budget.TryConsumeString(MeshUid, TEXT("material slot mesh UID"), OutError) ||
			!Budget.TryConsumeString(
				ImportedNodeUid,
				TEXT("material slot imported node UID"),
				OutError))
		{
			return false;
		}
		Slot.NodeName = NodeName;
		Slot.NodePath = NodePath;
		Slot.ImportedNodeUid = ImportedNodeUid;
		Slot.MeshUid = MeshUid;
		Slot.NodeMaterialIndex = MaterialIndex;
		if (bHasAuthoritativeUnitySubMeshLayout)
		{
			Slot.UnityMaterialIndex =
				UnitySubMeshRawMaterialIndices.IndexOfByKey(MaterialIndex);
		}
		Slot.bInSkeletalImportOrder = bSkeletalMeshNode && UsedMaterialIndices.Contains(MaterialIndex);
		const uint32 MaterialId = ltu_material_element_id(Material);
		if (const TSharedPtr<const TArray<FUnityRawFbxTextureReference>, ESPMode::ThreadSafe>* Existing =
			TextureReferencesByMaterialId.Find(MaterialId))
		{
			Slot.TextureReferences = *Existing;
		}
		else
		{
			if (!GatherMaterialTextureReferences(Material, Budget, Slot.TextureReferences, OutError))
			{
				return false;
			}
			TextureReferencesByMaterialId.Add(MaterialId, Slot.TextureReferences);
		}
	}

	// A mesh without materials still has one Unity submesh (and one UE payload
	// group named NAME_None). Record it so its slot can be mapped like any other.
	if (MaterialCount == 0 && bHasAuthoritativeUnitySubMeshLayout &&
		UnitySubMeshRawMaterialIndices.Num() == 1)
	{
		if (!Budget.TryConsumeElement(TEXT("material slot"), OutError))
		{
			return false;
		}
		FUnityRawFbxMaterialSlot& Slot = OutSlots.AddDefaulted_GetRef();
		Slot.MaterialElementId = MAX_uint32;
		Slot.NodeName = NodeName;
		Slot.NodePath = NodePath;
		Slot.ImportedNodeUid = ImportedNodeUid;
		Slot.MeshUid = MeshUid;
		Slot.NodeMaterialIndex = 0;
		Slot.UnityMaterialIndex = 0;
		Slot.bInSkeletalImportOrder = bSkeletalMeshNode;
	}

	TArray<const ltu_node*> ScaledChildren;
	for (size_t ChildIndex = 0; ChildIndex < ltu_node_child_count(Node); ++ChildIndex)
	{
		if (!Budget.TryConsumeTraversalStep(TEXT("material node hierarchy"), OutError))
		{
			return false;
		}
		const ltu_node* Child = ltu_node_child_at(Node, ChildIndex);
		if (!Child)
		{
			continue;
		}

		// UE's legacy FBX skeletal importer visits unscaled children first, except
		// below an LOD group. Material slot order must match that traversal because
		// Unity Prefab overrides are indexed against it.
		if (ltu_node_is_lod_group(Node) || IsIdentityLocalScale(Child))
		{
			if (!GatherMaterialSlots(
				Child,
				NodePath,
				false,
				ImportedMaterialNames,
				ImportedMaterialNamesWithNamespace,
				TextureReferencesByMaterialId,
				NodeIndicesBySource,
				ObjectNodes,
				OutSlots,
				Budget,
				OutError))
			{
				return false;
			}
		}
		else
		{
			ScaledChildren.Add(Child);
		}
	}
	for (const ltu_node* Child : ScaledChildren)
	{
		if (!GatherMaterialSlots(
			Child,
			NodePath,
			false,
			ImportedMaterialNames,
			ImportedMaterialNamesWithNamespace,
			TextureReferencesByMaterialId,
			NodeIndicesBySource,
			ObjectNodes,
			OutSlots,
			Budget,
			OutError))
		{
			return false;
		}
	}
	return true;
}

bool GatherMorphTargetMeshes(
	const ltu_node* Node,
	const FString& ParentPath,
	bool bParentPathIsKnown,
	bool bIsSceneRoot,
	const TMap<uint32, FString>& ImportedMorphElementNames,
	const FUnityModelImporterNodeNameMap& UnityNodeNames,
	const TMap<const ltu_node*, int32>& NodeIndicesBySource,
	TArray<FUnityRawFbxObjectNode>& ObjectNodes,
	TArray<FUnityRawFbxMorphTargetMesh>& OutMeshes,
	FMetadataExtractionBudget& Budget,
	FString& OutError)
{
	if (!Node)
	{
		return true;
	}

	// Morph renderers are matched against ModelImporter paths, so they use the
	// uniqued names; an unproven name leaves this path and those below empty.
	FString NodeName;
	bool bPathIsKnown = bParentPathIsKnown;
	if (bIsSceneRoot)
	{
		NodeName = LegacyRootNodeName;
	}
	else if (const TOptional<FString>* UnityNodeName = UnityNodeNames.Find(Node);
		UnityNodeName && UnityNodeName->IsSet())
	{
		NodeName = UnityNodeName->GetValue();
	}
	else
	{
		bPathIsKnown = false;
	}
	if (!Budget.TryConsumeString(NodeName, TEXT("morph node name"), OutError))
	{
		return false;
	}
	FString NodePath = bPathIsKnown ? MakeNodePath(ParentPath, NodeName) : FString();
	if (!Budget.TryConsumeString(NodePath, TEXT("morph node path"), OutError))
	{
		return false;
	}
	FUnityRawFbxMorphTargetMesh RawMesh;

	if (const ltu_mesh* Mesh = ltu_node_mesh(Node))
	{
		for (size_t DeformerIndex = 0; DeformerIndex < ltu_mesh_blend_deformer_count(Mesh); ++DeformerIndex)
		{
			if (!Budget.TryConsumeTraversalStep(TEXT("morph target deformers"), OutError))
			{
				return false;
			}
			const ltu_blend_deformer* Deformer = ltu_mesh_blend_deformer_at(Mesh, DeformerIndex);
			if (!Deformer)
			{
				continue;
			}

			for (size_t ChannelIndex = 0; ChannelIndex < ltu_blend_deformer_channel_count(Deformer); ++ChannelIndex)
			{
				if (!Budget.TryConsumeTraversalStep(TEXT("morph target channels"), OutError))
				{
					return false;
				}
				const ltu_blend_channel* Channel = ltu_blend_deformer_channel_at(Deformer, ChannelIndex);
				if (!Channel)
				{
					continue;
				}
				if (!Budget.TryConsumeElement(TEXT("morph target channel"), OutError))
				{
					return false;
				}

				FUnityRawFbxMorphTargetChannel RawChannel;
				if (!DecodeUfbxString(ltu_blend_deformer_name(Deformer), TEXT("morph deformer name"), Budget, RawChannel.DeformerName, OutError) ||
					!DecodeUfbxString(ltu_blend_channel_name(Channel), TEXT("morph channel name"), Budget, RawChannel.ChannelName, OutError))
				{
					return false;
				}
				RawChannel.DeformerChannelIndex = static_cast<int32>(FMath::Min<size_t>(ChannelIndex, MAX_int32));
				RawChannel.ImportedDeformerName = FindImportedElementName(
					ImportedMorphElementNames,
					ltu_blend_deformer_element_id(Deformer));
				RawChannel.ImportedChannelName = FindImportedElementName(
					ImportedMorphElementNames,
					ltu_blend_channel_element_id(Channel));
				if ((RawChannel.ImportedDeformerName.IsSet() &&
						!Budget.TryConsumeString(RawChannel.ImportedDeformerName.GetValue(), TEXT("imported morph deformer name"), OutError)) ||
					(RawChannel.ImportedChannelName.IsSet() &&
						!Budget.TryConsumeString(RawChannel.ImportedChannelName.GetValue(), TEXT("imported morph channel name"), OutError)))
				{
					return false;
				}
				for (size_t FrameIndex = 0; FrameIndex < ltu_blend_channel_keyframe_count(Channel); ++FrameIndex)
				{
					if (!Budget.TryConsumeTraversalStep(TEXT("morph target frames"), OutError) ||
						!Budget.TryConsumeElement(TEXT("morph target frame"), OutError))
					{
						return false;
					}
					const ltu_blend_shape* Shape = ltu_blend_channel_keyframe_shape_at(Channel, FrameIndex);
					FUnityRawFbxMorphTargetFrame& RawFrame = RawChannel.Frames.AddDefaulted_GetRef();
					if (Shape && !DecodeUfbxString(ltu_blend_shape_name(Shape), TEXT("morph shape name"), Budget, RawFrame.ShapeName, OutError))
					{
						return false;
					}
					RawFrame.ImportedShapeName = Shape
						? FindImportedElementName(ImportedMorphElementNames, ltu_blend_shape_element_id(Shape))
						: FString();
					if (RawFrame.ImportedShapeName.IsSet() &&
						!Budget.TryConsumeString(RawFrame.ImportedShapeName.GetValue(), TEXT("imported morph shape name"), OutError))
					{
						return false;
					}
					RawFrame.TargetWeight = ltu_blend_channel_keyframe_target_weight(Channel, FrameIndex);
				}

				if (!RawChannel.Frames.IsEmpty())
				{
					RawMesh.Channels.Add(MoveTemp(RawChannel));
				}
			}
		}
	}
	if (const int32* RawNodeIndex = NodeIndicesBySource.Find(Node);
		RawNodeIndex && ObjectNodes.IsValidIndex(*RawNodeIndex))
	{
		FUnityRawFbxObjectNode& RawNode = ObjectNodes[*RawNodeIndex];
		if (RawNode.bHasMesh)
		{
			RawMesh.MeshUid = RawNode.MeshUid;
			RawMesh.ImportedNodeUid = RawNode.ImportedNodeUid;
		}
		if (RawNode.bHasMesh && RawNode.bUsesSkinnedMeshRenderer)
		{
			RawNode.bHasAuthoritativeUnityBlendShapeArraySize = true;
			RawNode.UnityBlendShapeArraySize = RawMesh.Channels.Num();
		}
	}

	if (!RawMesh.Channels.IsEmpty())
	{
		if (!Budget.TryConsumeElement(TEXT("morph target mesh"), OutError) ||
			!Budget.TryConsumeString(NodeName, TEXT("morph target mesh node name"), OutError) ||
			!Budget.TryConsumeString(NodePath, TEXT("morph target mesh node path"), OutError) ||
			!Budget.TryConsumeString(
				RawMesh.ImportedNodeUid,
				TEXT("morph target scene-node UID"),
				OutError) ||
			!Budget.TryConsumeString(RawMesh.MeshUid, TEXT("morph target mesh UID"), OutError))
		{
			return false;
		}
		RawMesh.NodeName = NodeName;
		RawMesh.NodePath = NodePath;
		OutMeshes.Add(MoveTemp(RawMesh));
	}

	for (size_t ChildIndex = 0; ChildIndex < ltu_node_child_count(Node); ++ChildIndex)
	{
		if (!Budget.TryConsumeTraversalStep(TEXT("morph node hierarchy"), OutError) ||
			!GatherMorphTargetMeshes(
			ltu_node_child_at(Node, ChildIndex),
			NodePath,
			bPathIsKnown,
			false,
			ImportedMorphElementNames,
			UnityNodeNames,
			NodeIndicesBySource,
			ObjectNodes,
			OutMeshes,
			Budget,
			OutError))
		{
			return false;
		}
	}
	return true;
}

void AddEstimatedResidentBytes(int64& InOutBytes, uint64 AdditionalBytes)
{
	if (AdditionalBytes >= static_cast<uint64>(MAX_int64) ||
		InOutBytes > MAX_int64 - static_cast<int64>(AdditionalBytes))
	{
		InOutBytes = MAX_int64;
		return;
	}
	InOutBytes += static_cast<int64>(AdditionalBytes);
}

void AddEstimatedStringResidentBytes(int64& InOutBytes, const FString& Value)
{
	AddEstimatedResidentBytes(InOutBytes, Value.GetAllocatedSize());
}

int64 EstimateSharedTextureReferencesResidentBytes(const TArray<FUnityRawFbxMaterialSlot>& MaterialSlots)
{
	int64 EstimatedBytes = 0;
	TSet<const void*> CountedArrays;
	for (const FUnityRawFbxMaterialSlot& Slot : MaterialSlots)
	{
		const TArray<FUnityRawFbxTextureReference>* Textures = Slot.TextureReferences.Get();
		if (!Textures || CountedArrays.Contains(Textures))
		{
			continue;
		}
		CountedArrays.Add(Textures);
		// Include the separately allocated TArray object and an estimate for the
		// shared-pointer controller. The slot's TSharedPtr itself is already part
		// of MaterialSlots.GetAllocatedSize().
		AddEstimatedResidentBytes(
			EstimatedBytes,
			sizeof(TArray<FUnityRawFbxTextureReference>) + sizeof(void*) * 4u + Textures->GetAllocatedSize());
		for (const FUnityRawFbxTextureReference& Texture : *Textures)
		{
			AddEstimatedStringResidentBytes(EstimatedBytes, Texture.Name);
			AddEstimatedStringResidentBytes(EstimatedBytes, Texture.AbsoluteFilename);
			AddEstimatedStringResidentBytes(EstimatedBytes, Texture.RelativeFilename);
		}
	}
	return EstimatedBytes;
}

int64 EstimateRawFbxMetadataResidentBytes(const FUnityRawFbxMetadata& Metadata)
{
	int64 EstimatedBytes = sizeof(FUnityRawFbxMetadata) + sizeof(void*) * 4u;
	AddEstimatedStringResidentBytes(EstimatedBytes, Metadata.ContentHash);
	AddEstimatedResidentBytes(EstimatedBytes, Metadata.ObjectNodes.GetAllocatedSize());
	for (const FUnityRawFbxObjectNode& Node : Metadata.ObjectNodes)
	{
		AddEstimatedStringResidentBytes(EstimatedBytes, Node.SourceName);
		AddEstimatedStringResidentBytes(EstimatedBytes, Node.Name);
		AddEstimatedStringResidentBytes(EstimatedBytes, Node.ImportedNodeUid);
		AddEstimatedStringResidentBytes(EstimatedBytes, Node.MeshUid);
		AddEstimatedStringResidentBytes(EstimatedBytes, Node.SourceMeshName);
		AddEstimatedStringResidentBytes(EstimatedBytes, Node.RelativePath);
	}

	AddEstimatedResidentBytes(EstimatedBytes, Metadata.MaterialSlots.GetAllocatedSize());
	for (const FUnityRawFbxMaterialSlot& Slot : Metadata.MaterialSlots)
	{
		AddEstimatedStringResidentBytes(EstimatedBytes, Slot.MaterialName);
		AddEstimatedStringResidentBytes(
			EstimatedBytes,
			Slot.BaseColorTextureName);
		if (Slot.ImportedMaterialName.IsSet())
		{
			AddEstimatedStringResidentBytes(EstimatedBytes, Slot.ImportedMaterialName.GetValue());
		}
		if (Slot.ImportedMaterialNameWithNamespace.IsSet())
		{
			AddEstimatedStringResidentBytes(
				EstimatedBytes,
				Slot.ImportedMaterialNameWithNamespace.GetValue());
		}
		AddEstimatedStringResidentBytes(EstimatedBytes, Slot.NodeName);
		AddEstimatedStringResidentBytes(EstimatedBytes, Slot.NodePath);
		AddEstimatedStringResidentBytes(EstimatedBytes, Slot.ImportedNodeUid);
		AddEstimatedStringResidentBytes(EstimatedBytes, Slot.MeshUid);
	}
	AddEstimatedResidentBytes(EstimatedBytes, EstimateSharedTextureReferencesResidentBytes(Metadata.MaterialSlots));

	AddEstimatedResidentBytes(
		EstimatedBytes,
		Metadata.MeshMaterialLayouts.GetAllocatedSize());
	for (const FUnityRawFbxMeshMaterialLayout& Layout :
		 Metadata.MeshMaterialLayouts)
	{
		AddEstimatedStringResidentBytes(EstimatedBytes, Layout.MeshUid);
		AddEstimatedResidentBytes(
			EstimatedBytes,
			Layout.PolygonGroups.GetAllocatedSize());
		for (const FUnityRawFbxMeshMaterialPart& Part : Layout.PolygonGroups)
		{
			AddEstimatedStringResidentBytes(
				EstimatedBytes,
				Part.ImportedMaterialName);
			AddEstimatedStringResidentBytes(
				EstimatedBytes,
				Part.ImportedMaterialNameWithNamespace);
		}
	}

	AddEstimatedResidentBytes(EstimatedBytes, Metadata.MorphTargetMeshes.GetAllocatedSize());
	for (const FUnityRawFbxMorphTargetMesh& Mesh : Metadata.MorphTargetMeshes)
	{
		AddEstimatedStringResidentBytes(EstimatedBytes, Mesh.NodeName);
		AddEstimatedStringResidentBytes(EstimatedBytes, Mesh.NodePath);
		AddEstimatedStringResidentBytes(EstimatedBytes, Mesh.ImportedNodeUid);
		AddEstimatedStringResidentBytes(EstimatedBytes, Mesh.MeshUid);
		AddEstimatedResidentBytes(EstimatedBytes, Mesh.Channels.GetAllocatedSize());
		for (const FUnityRawFbxMorphTargetChannel& Channel : Mesh.Channels)
		{
			AddEstimatedStringResidentBytes(EstimatedBytes, Channel.DeformerName);
			AddEstimatedStringResidentBytes(EstimatedBytes, Channel.ChannelName);
			if (Channel.ImportedDeformerName.IsSet())
			{
				AddEstimatedStringResidentBytes(EstimatedBytes, Channel.ImportedDeformerName.GetValue());
			}
			if (Channel.ImportedChannelName.IsSet())
			{
				AddEstimatedStringResidentBytes(EstimatedBytes, Channel.ImportedChannelName.GetValue());
			}
			AddEstimatedResidentBytes(EstimatedBytes, Channel.Frames.GetAllocatedSize());
			for (const FUnityRawFbxMorphTargetFrame& Frame : Channel.Frames)
			{
				AddEstimatedStringResidentBytes(EstimatedBytes, Frame.ShapeName);
				if (Frame.ImportedShapeName.IsSet())
				{
					AddEstimatedStringResidentBytes(EstimatedBytes, Frame.ImportedShapeName.GetValue());
				}
			}
		}
	}
	return EstimatedBytes;
}

int64 EstimateRawFbxCacheEntryResidentBytes(
	const FString& CacheKey,
	const TSharedPtr<const FUnityRawFbxMetadata, ESPMode::ThreadSafe>& Metadata,
	const FString& Error)
{
	int64 EstimatedBytes = sizeof(FCachedRawFbxMetadata);
	// The key is retained once by the map and once by insertion order.
	AddEstimatedResidentBytes(EstimatedBytes, static_cast<uint64>(CacheKey.GetAllocatedSize()) * 2u);
	AddEstimatedStringResidentBytes(EstimatedBytes, Error);
	if (Metadata.IsValid())
	{
		AddEstimatedResidentBytes(EstimatedBytes, EstimateRawFbxMetadataResidentBytes(*Metadata));
	}
	return EstimatedBytes;
}

FString FormatUfbxError(const ltu_error& Error)
{
	return UTF8_TO_TCHAR(Error.description);
}

bool TryGetCachedMetadata(const FString& CacheKey, FUnityRawFbxMetadataReadResult& OutResult)
{
	FScopeLock Lock(&GRawFbxMetadataCacheMutex);
	const FCachedRawFbxMetadata* Cached = GRawFbxMetadataCache.Find(CacheKey);
	if (!Cached)
	{
		return false;
	}

	OutResult.Metadata = Cached->Metadata;
	OutResult.Error = Cached->Error;
	OutResult.bCacheHit = true;
	return true;
}

void AddCachedMetadata(
	const FString& CacheKey,
	const TSharedPtr<const FUnityRawFbxMetadata, ESPMode::ThreadSafe>& Metadata,
	const FString& Error,
	FUnityRawFbxMetadataReadResult& InOutResult)
{
	const int64 EstimatedResidentBytes = EstimateRawFbxCacheEntryResidentBytes(CacheKey, Metadata, Error);
	FScopeLock Lock(&GRawFbxMetadataCacheMutex);
	if (const FCachedRawFbxMetadata* Existing = GRawFbxMetadataCache.Find(CacheKey))
	{
		// Another thread completed the same content while this thread parsed it.
		InOutResult.Metadata = Existing->Metadata;
		InOutResult.Error = Existing->Error;
		InOutResult.bCacheHit = true;
		return;
	}

	if (EstimatedResidentBytes < 0 || EstimatedResidentBytes > MaxCacheableFbxMetadataBytes)
	{
		return;
	}

	while (!GRawFbxMetadataCacheInsertionOrder.IsEmpty() &&
		(GRawFbxMetadataCacheInsertionOrder.Num() >= MaxCachedFbxSources ||
			GRawFbxMetadataCachedResidentBytes > MaxCachedFbxMetadataBytes - EstimatedResidentBytes))
	{
		const FString OldestKey = MoveTemp(GRawFbxMetadataCacheInsertionOrder[0]);
		GRawFbxMetadataCacheInsertionOrder.RemoveAt(0, 1, EAllowShrinking::No);
		if (const FCachedRawFbxMetadata* Oldest = GRawFbxMetadataCache.Find(OldestKey))
		{
			GRawFbxMetadataCachedResidentBytes -= Oldest->EstimatedResidentBytes;
		}
		GRawFbxMetadataCache.Remove(OldestKey);
	}

	FCachedRawFbxMetadata& Cached = GRawFbxMetadataCache.Add(CacheKey);
	Cached.Metadata = Metadata;
	Cached.Error = Error;
	Cached.EstimatedResidentBytes = EstimatedResidentBytes;
	GRawFbxMetadataCacheInsertionOrder.Add(CacheKey);
	GRawFbxMetadataCachedResidentBytes += EstimatedResidentBytes;
}

FString MakeProvidedCacheKey(const FString& KnownContentHash)
{
	FString Normalized = KnownContentHash;
	Normalized.TrimStartAndEndInline();
	Normalized.ToLowerInline();
	constexpr int32 DigestCharacterCount = 40;
	const FString Prefix = TEXT("blake3-160:");
	if (!Normalized.StartsWith(Prefix) || Normalized.Len() != Prefix.Len() + DigestCharacterCount)
	{
		return FString();
	}

	for (int32 Index = Prefix.Len(); Index < Normalized.Len(); ++Index)
	{
		if (!FChar::IsHexDigit(Normalized[Index]))
		{
			return FString();
		}
	}
	return Normalized;
}

FString MakeCacheKey(const FString& ContentKey, EUnityNodeNameCollisionStrategy NodeNameCollisionStrategy)
{
	// Node names depend on the .meta, so one source may be cached once per rule.
	return FString::Printf(TEXT("%s|nodeNames=%d"), *ContentKey, static_cast<int32>(NodeNameCollisionStrategy));
}
}

FUnityRawFbxMetadataReadResult ReadUnityRawFbxMetadata(
	const FString& Filename,
	const FString& KnownContentHash,
	EUnityNodeNameCollisionStrategy NodeNameCollisionStrategy)
{
	FUnityRawFbxMetadataReadResult Result;
	FString ContentKey = MakeProvidedCacheKey(KnownContentHash);
	FString CacheKey = ContentKey.IsEmpty() ? FString() : MakeCacheKey(ContentKey, NodeNameCollisionStrategy);
	if (!CacheKey.IsEmpty() && TryGetCachedMetadata(CacheKey, Result))
	{
		return Result;
	}

	const double ReadStartSeconds = FPlatformTime::Seconds();
	TUniquePtr<IFileHandle> SourceFile(IPlatformFile::GetPlatformPhysical().OpenRead(*Filename));
	if (!SourceFile.IsValid())
	{
		Result.Error = FString::Printf(TEXT("Failed to open FBX source '%s'."), *Filename);
		Result.FileReadAndHashSeconds = FPlatformTime::Seconds() - ReadStartSeconds;
		return Result;
	}
	const int64 ReportedSourceByteSize = SourceFile->Size();
	if (ReportedSourceByteSize < 0)
	{
		Result.Error = FString::Printf(TEXT("Failed to query FBX source '%s'."), *Filename);
		Result.FileReadAndHashSeconds = FPlatformTime::Seconds() - ReadStartSeconds;
		return Result;
	}
	if (ReportedSourceByteSize > MaxRawFbxSourceBytes)
	{
		Result.Error = FString::Printf(
			TEXT("FBX source exceeds the raw metadata input limit (%lld > %lld bytes): '%s'."),
			ReportedSourceByteSize,
			MaxRawFbxSourceBytes,
			*Filename);
		Result.FileReadAndHashSeconds = FPlatformTime::Seconds() - ReadStartSeconds;
		return Result;
	}
	TArray64<uint8> SourceBytes;
	SourceBytes.SetNumUninitialized(ReportedSourceByteSize);
	if (ReportedSourceByteSize > 0 && !SourceFile->Read(SourceBytes.GetData(), ReportedSourceByteSize))
	{
		Result.Error = FString::Printf(TEXT("Failed to read FBX source '%s'."), *Filename);
		Result.FileReadAndHashSeconds = FPlatformTime::Seconds() - ReadStartSeconds;
		return Result;
	}
	SourceFile.Reset();

	if (ContentKey.IsEmpty())
	{
		const FIoHash ContentHash = FIoHash::HashBuffer(SourceBytes.GetData(), static_cast<uint64>(SourceBytes.Num()));
		ContentKey = TEXT("blake3-160:") + LexToString(ContentHash);
		CacheKey = MakeCacheKey(ContentKey, NodeNameCollisionStrategy);
	}
	Result.FileReadAndHashSeconds = FPlatformTime::Seconds() - ReadStartSeconds;

	if (TryGetCachedMetadata(CacheKey, Result))
	{
		return Result;
	}

	const double ParseStartSeconds = FPlatformTime::Seconds();
	ltu_load_options Options = {};
	Options.flags = GetRawFbxMetadataLoadFlags();
	Options.file_size_estimate = static_cast<uint64>(SourceBytes.Num());

	const FTCHARToUTF8 Utf8Filename(*Filename);
	Options.filename.data = Utf8Filename.Get();
	Options.filename.length = static_cast<size_t>(Utf8Filename.Length());

	ltu_error UfbxError = {};
	ltu_scene* Scene = ltu_scene_load_memory(
		SourceBytes.GetData(),
		static_cast<size_t>(SourceBytes.Num()),
		&Options,
		&UfbxError);
	if (!Scene)
	{
		Result.ParseSeconds = FPlatformTime::Seconds() - ParseStartSeconds;
		Result.Error = FormatUfbxError(UfbxError);
		if (Result.Error.IsEmpty())
		{
			Result.Error = TEXT("uFBX failed to parse the source without an error description.");
		}
		AddCachedMetadata(CacheKey, nullptr, Result.Error, Result);
		return Result;
	}

	TSharedPtr<FUnityRawFbxMetadata, ESPMode::ThreadSafe> MutableMetadata =
		MakeShared<FUnityRawFbxMetadata, ESPMode::ThreadSafe>();
	FMetadataExtractionBudget ExtractionBudget;
	FString ExtractionError;
	MutableMetadata->ContentHash = ContentKey;
	MutableMetadata->UnitMeters = ltu_scene_unit_meters(Scene);
	MutableMetadata->NodeNameCollisionStrategy = NodeNameCollisionStrategy;
	TMap<uint32, FString> ImportedMaterialNames;
	TMap<uint32, FString> ImportedMaterialNamesWithNamespace;
	TMap<uint32, FString> MeshUidsByElementId;
	TMap<uint32, FString> MeshSourceNamesByElementId;
	TMap<uint32, FString> ImportedMorphElementNames;
	TMap<uint32, TSharedPtr<const TArray<FUnityRawFbxTextureReference>, ESPMode::ThreadSafe>> TextureReferencesByMaterialId;
	bool bExtractionSucceeded = ExtractionBudget.TryConsumeString(
		MutableMetadata->ContentHash,
		TEXT("metadata content hash"),
		ExtractionError);
	bExtractionSucceeded = bExtractionSucceeded && BuildUfbxImportedMaterialNames(
		Scene,
		ImportedMaterialNames,
		ImportedMaterialNamesWithNamespace,
		ExtractionBudget,
		ExtractionError);
	bExtractionSucceeded = bExtractionSucceeded && BuildUfbxMeshUids(
		Scene,
		MeshUidsByElementId,
		MeshSourceNamesByElementId,
		ExtractionBudget,
		ExtractionError);
	bExtractionSucceeded = bExtractionSucceeded && GatherUfbxMeshMaterialLayouts(
		Scene,
		MeshUidsByElementId,
		ImportedMaterialNames,
		ImportedMaterialNamesWithNamespace,
		MutableMetadata->MeshMaterialLayouts,
		ExtractionBudget,
		ExtractionError);
	bExtractionSucceeded = bExtractionSucceeded && BuildUfbxImportedMorphElementNames(
		Scene,
		ImportedMorphElementNames,
		ExtractionBudget,
		ExtractionError);
	TSet<const ltu_node*> CommonJointRoots;
	bExtractionSucceeded = bExtractionSucceeded && GatherUe58CommonJointRoots(
		Scene,
		CommonJointRoots,
		ExtractionBudget,
		ExtractionError);
	TMap<const ltu_node*, FUe58ImportedNodeIdentity> ImportedNodeIdentities;
	FUnityModelImporterNodeNameMap UnityNodeNames;
	TMap<const ltu_node*, int32> RawNodeIndicesBySource;
	TArray<const ltu_node*> HierarchyRoots;
	if (bExtractionSucceeded)
	{
		bExtractionSucceeded = GatherUe58HierarchyRoots(
			Scene,
			HierarchyRoots,
			ExtractionBudget,
			ExtractionError);
		bExtractionSucceeded = bExtractionSucceeded &&
			BuildImportedNodeIdentities(
				Scene,
				ImportedNodeIdentities,
				ExtractionBudget,
				ExtractionError);
		bExtractionSucceeded = bExtractionSucceeded &&
			BuildUnityModelImporterNodeNames(
				Scene,
				NodeNameCollisionStrategy,
				UnityNodeNames,
				ExtractionBudget,
				ExtractionError);

		const ltu_node* SceneRoot = ltu_scene_root_node(Scene);
		for (const ltu_node* HierarchyRoot : HierarchyRoots)
		{
			if (!bExtractionSucceeded)
			{
				break;
			}
			if (HierarchyRoot == SceneRoot)
			{
				bExtractionSucceeded = GatherObjectNodes(
					HierarchyRoot,
					FString(),
					CommonJointRoots,
					ImportedNodeIdentities,
					MeshUidsByElementId,
					MeshSourceNamesByElementId,
					UnityNodeNames,
					CommonJointRoots.Contains(HierarchyRoot),
					RawNodeIndicesBySource,
					MutableMetadata->ObjectNodes,
					ExtractionBudget,
					ExtractionError);
			}
			else
			{
				bExtractionSucceeded =
					ExtractionBudget.TryConsumeTraversalStep(
						TEXT("disconnected object roots"),
						ExtractionError) &&
					GatherObjectNodeAndDescendants(
						HierarchyRoot,
						FString(),
						true,
						true,
						FString(),
						true,
						true,
						CommonJointRoots,
						ImportedNodeIdentities,
						MeshUidsByElementId,
						MeshSourceNamesByElementId,
						UnityNodeNames,
						false,
						RawNodeIndicesBySource,
						MutableMetadata->ObjectNodes,
						ExtractionBudget,
						ExtractionError);
			}
		}

		for (const ltu_node* HierarchyRoot : HierarchyRoots)
		{
			if (!bExtractionSucceeded)
			{
				break;
			}
			const bool bIsSceneRoot = HierarchyRoot == SceneRoot;
			bExtractionSucceeded = GatherMaterialSlots(
				HierarchyRoot,
				FString(),
				bIsSceneRoot,
				ImportedMaterialNames,
				ImportedMaterialNamesWithNamespace,
				TextureReferencesByMaterialId,
				RawNodeIndicesBySource,
				MutableMetadata->ObjectNodes,
				MutableMetadata->MaterialSlots,
				ExtractionBudget,
				ExtractionError);
			bExtractionSucceeded = bExtractionSucceeded &&
				GatherMorphTargetMeshes(
					HierarchyRoot,
					FString(),
					true,
					bIsSceneRoot,
					ImportedMorphElementNames,
					UnityNodeNames,
					RawNodeIndicesBySource,
					MutableMetadata->ObjectNodes,
					MutableMetadata->MorphTargetMeshes,
					ExtractionBudget,
					ExtractionError);
		}
	}
	ltu_scene_free(Scene);

	Result.ParseSeconds = FPlatformTime::Seconds() - ParseStartSeconds;
	if (!bExtractionSucceeded)
	{
		Result.Error = ExtractionError.IsEmpty()
			? TEXT("FBX metadata extraction exceeded a safety budget.")
			: MoveTemp(ExtractionError);
		AddCachedMetadata(CacheKey, nullptr, Result.Error, Result);
		return Result;
	}
	Result.Metadata = MutableMetadata;
	AddCachedMetadata(CacheKey, Result.Metadata, FString(), Result);
	return Result;
}
