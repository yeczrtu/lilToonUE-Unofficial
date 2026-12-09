#include "UnityInterchangeBoneIdentityPipeline.h"

#include "UnityPackageImportContext.h"

#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "HAL/CriticalSection.h"
#include "InterchangeCommonPipelineDataFactoryNode.h"
#include "InterchangeMeshFactoryNode.h"
#include "InterchangeMeshNode.h"
#include "InterchangeSceneNode.h"
#include "InterchangeSkeletalMeshFactoryNode.h"
#include "InterchangeSkeletalMeshLodDataNode.h"
#include "InterchangeSkeletonHelper.h"
#include "InterchangeSkeletonFactoryNode.h"
#include "InterchangeStaticMeshFactoryNode.h"
#include "InterchangeStaticMeshLodDataNode.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/ScopeLock.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "ReferenceSkeleton.h"
#include "UObject/ObjectKey.h"

#if !UE_VERSION_OLDER_THAN(5, 9, 0)
#include "InterchangeTransformNode.h"
#endif

namespace
{
// The node type of a translated skeleton joint, as FSkeletonHelper walks it. UE 5.8 translates joints as scene
// nodes; UE 5.9 translates them as bone nodes, which share UInterchangeTransformNode with scene nodes.
#if UE_VERSION_OLDER_THAN(5, 9, 0)
using UUnitySkeletonTransformNode = UInterchangeSceneNode;
#else
using UUnitySkeletonTransformNode = UInterchangeTransformNode;
#endif

FCriticalSection GUnityInterchangeBoneIdentityMapsMutex;
TMap<FString, TMap<FObjectKey, FUnityImportedBoneIdentityMap>>
	GUnityInterchangeBoneIdentityMaps;
TMap<FString, TMap<FObjectKey, FUnityImportedSkeletalMeshSourceGraph>>
	GUnityInterchangeSkeletalMeshSourceGraphs;
TMap<FString, TMap<FObjectKey, FUnityImportedStaticMeshSourceGraph>>
	GUnityInterchangeStaticMeshSourceGraphs;

bool FindUniqueInterchangeSceneNodeIdentity(
	const UInterchangeBaseNodeContainer& NodeContainer,
	const UInterchangeMeshNode& MeshNode,
	const FString& SceneNodeName,
	FString& OutUid)
{
	OutUid.Reset();
	TArray<FString> SceneInstanceUids;
	MeshNode.GetSceneInstanceUids(SceneInstanceUids);
	const UInterchangeSceneNode* UniqueSceneNode = nullptr;
	for (const FString& SceneInstanceUid : SceneInstanceUids)
	{
		const UInterchangeSceneNode* Candidate =
			Cast<UInterchangeSceneNode>(NodeContainer.GetNode(SceneInstanceUid));
		FString AssetInstanceUid;
		if (!Candidate ||
			(!SceneNodeName.IsEmpty() &&
			 Candidate->GetDisplayLabel() != SceneNodeName) ||
			!Candidate->GetCustomAssetInstanceUid(AssetInstanceUid) ||
			AssetInstanceUid != MeshNode.GetUniqueID())
		{
			continue;
		}
		if (UniqueSceneNode)
		{
			return false;
		}
		UniqueSceneNode = Candidate;
	}

	if (!UniqueSceneNode || UniqueSceneNode->GetUniqueID().IsEmpty())
	{
		return false;
	}
	OutUid = UniqueSceneNode->GetUniqueID();
	return true;
}

bool BuildExactImportedSkeletalMeshSourceGraph(
	const UInterchangeBaseNodeContainer& NodeContainer,
	const UInterchangeSkeletalMeshFactoryNode& MeshFactoryNode,
	const USkeletalMesh& SkeletalMesh,
	FUnityImportedSkeletalMeshSourceGraph& OutGraph)
{
	OutGraph = FUnityImportedSkeletalMeshSourceGraph();
	OutGraph.bHasKeepSectionsSeparate =
		MeshFactoryNode.GetCustomKeepSectionsSeparate(
			OutGraph.bKeepSectionsSeparate);

	TArray<FString> LodDataUids;
	MeshFactoryNode.GetLodDataUniqueIds(LodDataUids);
	if (LodDataUids.IsEmpty())
	{
		return false;
	}

	FUnitySkeletalMeshFbxSourceIdentity& SourceIdentity =
		OutGraph.SourceIdentity;
	TMap<FString, FString> MeshUidBySceneNodeUid;
	TSet<FString> AmbiguousSceneNodeUids;
	int32 SourceEntryCount = 0;
	bool bMeshUidInventoryComplete = true;
	bool bSceneNodeUidInventoryComplete = true;
	for (const FString& LodDataUid : LodDataUids)
	{
		const UInterchangeSkeletalMeshLodDataNode* LodDataNode =
			Cast<UInterchangeSkeletalMeshLodDataNode>(
				NodeContainer.GetNode(LodDataUid));
		FString SkeletonFactoryUid;
		if (!LodDataNode ||
			!LodDataNode->GetCustomSkeletonUid(SkeletonFactoryUid))
		{
			continue;
		}
		const UInterchangeSkeletonFactoryNode* SkeletonFactoryNode =
			Cast<UInterchangeSkeletonFactoryNode>(
				NodeContainer.GetNode(SkeletonFactoryUid));
		FString RootJointUid;
		if (!SkeletonFactoryNode ||
			!SkeletonFactoryNode->GetCustomRootJointUid(RootJointUid) ||
			RootJointUid.IsEmpty() ||
			!NodeContainer.GetNode(RootJointUid))
		{
			continue;
		}

		// The skeletal factory compacts invalid LOD nodes before assigning the
		// USkeletalMesh LOD index. Store only the same valid nodes in that order.
		FUnityImportedSkeletalMeshLodSourceGraph& ImportedLod =
			OutGraph.ImportedLods.AddDefaulted_GetRef();
		TArray<FInterchangeLODMeshData> MeshEntries;
		LodDataNode->GetLODMeshDataArray(MeshEntries);
		ImportedLod.MeshEntries.Reserve(MeshEntries.Num());
		for (const FInterchangeLODMeshData& MeshEntry : MeshEntries)
		{
			FUnityImportedSkeletalMeshSourceEntry& ImportedEntry =
				ImportedLod.MeshEntries.AddDefaulted_GetRef();
			ImportedEntry.MeshUid = MeshEntry.MeshUid;
			const UInterchangeMeshNode* MeshNode =
				Cast<UInterchangeMeshNode>(
					NodeContainer.GetNode(MeshEntry.MeshUid));
			ImportedEntry.bHasPayload =
				MeshNode && MeshNode->GetPayLoadKey().IsSet();
			if (!ImportedEntry.bHasPayload)
			{
				// BuildMeshReferences() omits invalid mesh nodes and entries without
				// a payload. They are part of the factory input, but not part of this
				// imported SkeletalMesh product's source ownership inventory.
				continue;
			}
			if (MeshEntry.MeshUid.IsEmpty())
			{
				bMeshUidInventoryComplete = false;
				bSceneNodeUidInventoryComplete = false;
				continue;
			}

			SourceIdentity.MeshUids.Add(MeshEntry.MeshUid);
			++SourceEntryCount;
			if (!FindUniqueInterchangeSceneNodeIdentity(
					NodeContainer,
					*MeshNode,
					MeshEntry.SceneNodeName,
					ImportedEntry.SceneNodeUid))
			{
				bSceneNodeUidInventoryComplete = false;
				continue;
			}

			if (const FString* ExistingMeshUid =
				MeshUidBySceneNodeUid.Find(ImportedEntry.SceneNodeUid))
			{
				if (!ExistingMeshUid->Equals(
						MeshEntry.MeshUid,
						ESearchCase::CaseSensitive))
				{
					bSceneNodeUidInventoryComplete = false;
					MeshUidBySceneNodeUid.Remove(ImportedEntry.SceneNodeUid);
					SourceIdentity.SceneNodeUids.Remove(
						ImportedEntry.SceneNodeUid);
					AmbiguousSceneNodeUids.Add(ImportedEntry.SceneNodeUid);
				}
			}
			else if (!AmbiguousSceneNodeUids.Contains(
						 ImportedEntry.SceneNodeUid))
			{
				MeshUidBySceneNodeUid.Add(
					ImportedEntry.SceneNodeUid,
					MeshEntry.MeshUid);
			}
			if (!AmbiguousSceneNodeUids.Contains(
					 ImportedEntry.SceneNodeUid))
			{
				SourceIdentity.SceneNodeUids.Add(ImportedEntry.SceneNodeUid);
			}
		}
	}

	if (OutGraph.ImportedLods.IsEmpty() ||
		OutGraph.ImportedLods.Num() != SkeletalMesh.GetLODNum())
	{
		// A factory may stop after its graph was built (for example when a
		// precomputed LOD cannot be consumed). Such entries are not ownership
		// evidence for the object that was actually created.
		OutGraph = FUnityImportedSkeletalMeshSourceGraph();
		return false;
	}
	SourceIdentity.bMeshUidInventoryComplete = SourceEntryCount > 0 &&
		bMeshUidInventoryComplete && !SourceIdentity.MeshUids.IsEmpty();
	SourceIdentity.bSceneNodeUidInventoryComplete =
		SourceIdentity.bMeshUidInventoryComplete &&
		bSceneNodeUidInventoryComplete &&
		!SourceIdentity.SceneNodeUids.IsEmpty();
	SourceIdentity.MeshUidBySceneNodeUid = MoveTemp(MeshUidBySceneNodeUid);
	OutGraph.bGraphResolved = true;
	return true;
}

bool BuildExactImportedStaticMeshSourceGraph(
	const UInterchangeBaseNodeContainer& NodeContainer,
	const UInterchangeStaticMeshFactoryNode& MeshFactoryNode,
	FUnityImportedStaticMeshSourceGraph& OutGraph)
{
	OutGraph = FUnityImportedStaticMeshSourceGraph();
	TArray<FString> LodDataUids;
	MeshFactoryNode.GetLodDataUniqueIds(LodDataUids);
	// UInterchangeStaticMeshFactory::CreatePayloadTasks() reads LOD 0 from the
	// first LOD data node and one payload per FInterchangeLODMeshData entry whose
	// MeshUid is a mesh node with a payload key.
	const UInterchangeStaticMeshLodDataNode* LodDataNode = LodDataUids.IsEmpty()
		? nullptr
		: Cast<UInterchangeStaticMeshLodDataNode>(NodeContainer.GetNode(LodDataUids[0]));
	if (!LodDataNode)
	{
		return false;
	}
	TArray<FInterchangeLODMeshData> MeshEntries;
	LodDataNode->GetLODMeshDataArray(MeshEntries);
	for (const FInterchangeLODMeshData& MeshEntry : MeshEntries)
	{
		const UInterchangeMeshNode* MeshNode =
			Cast<UInterchangeMeshNode>(NodeContainer.GetNode(MeshEntry.MeshUid));
		if (!MeshNode || !MeshNode->GetPayLoadKey().IsSet())
		{
			continue;
		}
		OutGraph.Lod0MeshUids.Add(MeshEntry.MeshUid);
	}
	OutGraph.bGraphResolved = !OutGraph.Lod0MeshUids.IsEmpty();
	return OutGraph.bGraphResolved;
}

bool FindFinalImportedSkeletonRoot(
	const UInterchangeBaseNodeContainer& NodeContainer,
	const UInterchangeSkeletalMeshFactoryNode& MeshFactoryNode,
	FString& OutRootJointUid)
{
	OutRootJointUid.Reset();
	TArray<FString> LodDataUids;
	MeshFactoryNode.GetLodDataUniqueIds(LodDataUids);
	for (const FString& LodDataUid : LodDataUids)
	{
		const UInterchangeSkeletalMeshLodDataNode* LodDataNode =
			Cast<UInterchangeSkeletalMeshLodDataNode>(
				NodeContainer.GetNode(LodDataUid));
		FString SkeletonFactoryUid;
		if (!LodDataNode ||
			!LodDataNode->GetCustomSkeletonUid(SkeletonFactoryUid))
		{
			continue;
		}

		const UInterchangeSkeletonFactoryNode* SkeletonFactoryNode =
			Cast<UInterchangeSkeletonFactoryNode>(
				NodeContainer.GetNode(SkeletonFactoryUid));
		FString RootJointUid;
		if (!SkeletonFactoryNode ||
			!SkeletonFactoryNode->GetCustomRootJointUid(RootJointUid) ||
			RootJointUid.IsEmpty() ||
			!NodeContainer.GetNode(RootJointUid))
		{
			continue;
		}

		// UInterchangeSkeletalMeshFactory::BeginImportAsset_GameThread()
		// processes LOD data in this order and ProcessImportMeshSkeleton()
		// clears the mesh reference skeleton for every valid LOD. The last valid
		// root is therefore the exact source of the final reference skeleton;
		// requiring all LOD roots to share a UID incorrectly drops valid assets.
		OutRootJointUid = MoveTemp(RootJointUid);
	}
	return !OutRootJointUid.IsEmpty();
}

bool BuildExactImportedBoneIdentityMap(
	const UInterchangeBaseNodeContainer& NodeContainer,
	const UInterchangeSkeletalMeshFactoryNode& MeshFactoryNode,
	const USkeletalMesh& SkeletalMesh,
	FUnityImportedBoneIdentityMap& OutMap)
{
	OutMap = FUnityImportedBoneIdentityMap();
	FString RootJointUid;
	if (!FindFinalImportedSkeletonRoot(
			NodeContainer,
			MeshFactoryNode,
			RootJointUid))
	{
		return false;
	}

	bool bImportSockets = false;
	MeshFactoryNode.GetCustomImportSockets(bImportSockets);
	const TArray<FMeshBoneInfo>& BoneInfos =
		SkeletalMesh.GetRefSkeleton().GetRawRefBoneInfo();
	if (BoneInfos.IsEmpty())
	{
		return false;
	}

	FTransform GlobalOffsetTransform = FTransform::Identity;
	bool bBakeMeshes = false;
	if (const UInterchangeCommonPipelineDataFactoryNode* CommonPipelineData =
		UInterchangeCommonPipelineDataFactoryNode::GetUniqueInstance(
			&NodeContainer))
	{
		CommonPipelineData->GetCustomGlobalOffsetTransform(
			GlobalOffsetTransform);
		CommonPipelineData->GetBakeMeshes(bBakeMeshes);
	}
	const bool bHasValidGlobalOffset = !GlobalOffsetTransform.ContainsNaN();

	// The bone names come from the engine's own skeleton walk, so a renamed
	// duplicate gets exactly the name Interchange gave it. The walk below visits
	// the nodes in the same order and takes the names by position.
	TArray<UE::Interchange::Private::FJointInfo> JointInfos;
	{
		TArray<SkeletalMeshImportData::FBone> RefBonesBinary;
		TSet<FName> EngineUsedBoneNames;
		TArray<FString> BoneNotBindNames;
		bool bDiffPose = false;
		UE::Interchange::Private::FSkeletonHelper::RecursiveAddBones(
			&NodeContainer,
			RootJointUid,
			JointInfos,
			INDEX_NONE,
			RefBonesBinary,
			EngineUsedBoneNames,
			false,
			bDiffPose,
			BoneNotBindNames,
			bImportSockets);
	}
	if (JointInfos.Num() != BoneInfos.Num())
	{
		return false;
	}
	int32 NextJointIndex = 0;

	TSet<FName> UsedBoneNames;
	TSet<FString> VisitedNodeUids;
	TSet<int32> MappedBoneIndices;
	TFunction<bool(const FString&, int32)> VisitNode =
		[&](const FString& NodeUid, int32 ParentBoneIndex) -> bool
	{
		if (NodeUid.IsEmpty() || VisitedNodeUids.Contains(NodeUid))
		{
			return false;
		}
		VisitedNodeUids.Add(NodeUid);

		const UInterchangeBaseNode* BaseNode = NodeContainer.GetNode(NodeUid);
		if (!BaseNode ||
			!BaseNode->GetUniqueID().Equals(
				NodeUid,
				ESearchCase::CaseSensitive))
		{
			return false;
		}

		if (!JointInfos.IsValidIndex(NextJointIndex) ||
			JointInfos[NextJointIndex].Name.IsEmpty())
		{
			return false;
		}
		const FName FinalBoneFName(*JointInfos[NextJointIndex++].Name);
		int32 BoneIndex = INDEX_NONE;
		for (int32 CandidateIndex = 0;
			 CandidateIndex < BoneInfos.Num();
			 ++CandidateIndex)
		{
			if (BoneInfos[CandidateIndex].Name != FinalBoneFName)
			{
				continue;
			}
			if (BoneIndex != INDEX_NONE)
			{
				return false;
			}
			BoneIndex = CandidateIndex;
		}
		if (UsedBoneNames.Contains(FinalBoneFName) ||
			!BoneInfos.IsValidIndex(BoneIndex) ||
			MappedBoneIndices.Contains(BoneIndex) ||
			BoneInfos[BoneIndex].ParentIndex != ParentBoneIndex)
		{
			return false;
		}
		UsedBoneNames.Add(FinalBoneFName);
		MappedBoneIndices.Add(BoneIndex);

		const UUnitySkeletonTransformNode* SceneNode =
			Cast<UUnitySkeletonTransformNode>(BaseNode);
		if (!SceneNode)
		{
			// FSkeletonHelper::RecursiveAddBones() accepts one synthetic root
			// bone, but it has no translated source-object identity or children.
			return BoneIndex == 0;
		}
		if (OutMap.BindingsByImportedNodeUid.Contains(NodeUid))
		{
			return false;
		}
		FUnityImportedBoneIdentityBinding& Binding =
			OutMap.BindingsByImportedNodeUid.Add(NodeUid);
		Binding.BoneName = FinalBoneFName;
		Binding.BoneIndex = BoneIndex;
		Binding.bHasImportedNodeLocalTransform =
			SceneNode->GetCustomLocalTransform(
				Binding.ImportedNodeLocalTransform) &&
			!Binding.ImportedNodeLocalTransform.ContainsNaN();
		Binding.bReferencePoseUsesGlobalTransform =
			BoneIndex == 0 && bBakeMeshes;
		if (Binding.bReferencePoseUsesGlobalTransform)
		{
			if (bHasValidGlobalOffset)
			{
				Binding.ImportedNodeReferenceSpaceParent =
					GlobalOffsetTransform;
				if (const UUnitySkeletonTransformNode* ParentSceneNode =
					Cast<UUnitySkeletonTransformNode>(
						NodeContainer.GetNode(SceneNode->GetParentUid())))
				{
					FTransform ParentGlobalWithOffset;
					if (ParentSceneNode->GetCustomGlobalTransform(
							&NodeContainer,
							GlobalOffsetTransform,
							ParentGlobalWithOffset) &&
						!ParentGlobalWithOffset.ContainsNaN())
					{
						Binding.ImportedNodeReferenceSpaceParent =
							ParentGlobalWithOffset;
					}
				}
			}
			Binding.bHasImportedNodeReferenceSpaceTransform =
				bHasValidGlobalOffset &&
				SceneNode->GetCustomGlobalTransform(
					&NodeContainer,
					GlobalOffsetTransform,
					Binding.ImportedNodeReferenceSpaceTransform) &&
				!Binding.ImportedNodeReferenceSpaceTransform.ContainsNaN();
		}
		else if (Binding.bHasImportedNodeLocalTransform)
		{
			Binding.ImportedNodeReferenceSpaceTransform =
				Binding.ImportedNodeLocalTransform;
			Binding.ImportedNodeReferenceSpaceParent = FTransform::Identity;
			Binding.bHasImportedNodeReferenceSpaceTransform = true;
		}

		for (const FString& ChildUid :
			 NodeContainer.GetNodeChildrenUids(NodeUid))
		{
			const UUnitySkeletonTransformNode* ChildSceneNode =
				Cast<UUnitySkeletonTransformNode>(NodeContainer.GetNode(ChildUid));
			if (!ChildSceneNode)
			{
				continue;
			}
			// Interchange imports these children as sockets, not bones.
			const bool bIsImportedSocket = bImportSockets &&
				UE::Interchange::Private::FSkeletonHelper::IsValidSocket(
					&NodeContainer,
					ChildSceneNode);
			if (!bIsImportedSocket && !VisitNode(ChildUid, BoneIndex))
			{
				return false;
			}
		}
		return true;
	};

	const bool bVisitedRoot = VisitNode(RootJointUid, INDEX_NONE);
	if (!bVisitedRoot ||
		MappedBoneIndices.Num() != BoneInfos.Num())
	{
		OutMap = FUnityImportedBoneIdentityMap();
		return false;
	}
	OutMap.bGraphResolved = true;
	return true;
}

void StoreUnityInterchangeBoneIdentityMap(
	const FString& CaptureId,
	const USkeletalMesh& SkeletalMesh,
	FUnityImportedBoneIdentityMap&& Map)
{
	if (CaptureId.IsEmpty())
	{
		return;
	}
	FScopeLock Lock(&GUnityInterchangeBoneIdentityMapsMutex);
	TMap<FObjectKey, FUnityImportedBoneIdentityMap>& CaptureMaps =
		GUnityInterchangeBoneIdentityMaps.FindOrAdd(CaptureId);
	if (Map.bGraphResolved)
	{
		CaptureMaps.Add(
			FObjectKey(&SkeletalMesh),
			MoveTemp(Map));
	}
	else
	{
		CaptureMaps.Remove(FObjectKey(&SkeletalMesh));
		if (CaptureMaps.IsEmpty())
		{
			GUnityInterchangeBoneIdentityMaps.Remove(CaptureId);
		}
	}
}

void StoreUnityInterchangeSkeletalMeshSourceGraph(
	const FString& CaptureId,
	const USkeletalMesh& SkeletalMesh,
	FUnityImportedSkeletalMeshSourceGraph&& Graph)
{
	if (CaptureId.IsEmpty() || !Graph.bGraphResolved)
	{
		return;
	}
	FScopeLock Lock(&GUnityInterchangeBoneIdentityMapsMutex);
	GUnityInterchangeSkeletalMeshSourceGraphs
		.FindOrAdd(CaptureId)
		.Add(FObjectKey(&SkeletalMesh), MoveTemp(Graph));
}
}

void UUnityInterchangeBoneIdentityPipeline::ExecutePostImportPipeline(
	const UInterchangeBaseNodeContainer* BaseNodeContainer,
	const FString& NodeKey,
	UObject* CreatedAsset,
	bool)
{
	if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(CreatedAsset))
	{
		const UInterchangeStaticMeshFactoryNode* StaticFactoryNode =
			BaseNodeContainer
				? Cast<UInterchangeStaticMeshFactoryNode>(
					BaseNodeContainer->GetFactoryNode(NodeKey))
				: nullptr;
		FUnityImportedStaticMeshSourceGraph StaticGraph;
		if (bCaptureSourceGraph && !CaptureId.IsEmpty() && StaticFactoryNode &&
			BuildExactImportedStaticMeshSourceGraph(
				*BaseNodeContainer,
				*StaticFactoryNode,
				StaticGraph))
		{
			FScopeLock Lock(&GUnityInterchangeBoneIdentityMapsMutex);
			GUnityInterchangeStaticMeshSourceGraphs
				.FindOrAdd(CaptureId)
				.Add(FObjectKey(StaticMesh), MoveTemp(StaticGraph));
		}
		return;
	}

	USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(CreatedAsset);
	const UInterchangeSkeletalMeshFactoryNode* MeshFactoryNode =
		BaseNodeContainer
			? Cast<UInterchangeSkeletalMeshFactoryNode>(
				BaseNodeContainer->GetFactoryNode(NodeKey))
			: nullptr;
	if (!SkeletalMesh || !BaseNodeContainer || !MeshFactoryNode)
	{
		return;
	}

	if (bCaptureBoneIdentity)
	{
		FUnityImportedBoneIdentityMap Map;
		BuildExactImportedBoneIdentityMap(
			*BaseNodeContainer,
			*MeshFactoryNode,
			*SkeletalMesh,
			Map);
		StoreUnityInterchangeBoneIdentityMap(
			CaptureId,
			*SkeletalMesh,
			MoveTemp(Map));
	}

	if (bCaptureSourceGraph)
	{
		FUnityImportedSkeletalMeshSourceGraph SourceGraph;
		BuildExactImportedSkeletalMeshSourceGraph(
			*BaseNodeContainer,
			*MeshFactoryNode,
			*SkeletalMesh,
			SourceGraph);
		StoreUnityInterchangeSkeletalMeshSourceGraph(
			CaptureId,
			*SkeletalMesh,
			MoveTemp(SourceGraph));
	}
}

bool TakeUnityInterchangeBoneIdentityMap(
	const FString& CaptureId,
	const USkeletalMesh& SkeletalMesh,
	FUnityImportedBoneIdentityMap& OutMap)
{
	OutMap = FUnityImportedBoneIdentityMap();
	if (CaptureId.IsEmpty())
	{
		return false;
	}
	FScopeLock Lock(&GUnityInterchangeBoneIdentityMapsMutex);
	TMap<FObjectKey, FUnityImportedBoneIdentityMap>* CaptureMaps =
		GUnityInterchangeBoneIdentityMaps.Find(CaptureId);
	if (!CaptureMaps)
	{
		return false;
	}
	FUnityImportedBoneIdentityMap* Stored =
		CaptureMaps->Find(FObjectKey(&SkeletalMesh));
	if (!Stored || !Stored->bGraphResolved)
	{
		return false;
	}
	OutMap = MoveTemp(*Stored);
	CaptureMaps->Remove(FObjectKey(&SkeletalMesh));
	if (CaptureMaps->IsEmpty())
	{
		GUnityInterchangeBoneIdentityMaps.Remove(CaptureId);
	}
	return true;
}

bool TakeUnityInterchangeSkeletalMeshSourceGraph(
	const FString& CaptureId,
	const USkeletalMesh& SkeletalMesh,
	FUnityImportedSkeletalMeshSourceGraph& OutGraph)
{
	OutGraph = FUnityImportedSkeletalMeshSourceGraph();
	if (CaptureId.IsEmpty())
	{
		return false;
	}
	FScopeLock Lock(&GUnityInterchangeBoneIdentityMapsMutex);
	TMap<FObjectKey, FUnityImportedSkeletalMeshSourceGraph>* CaptureGraphs =
		GUnityInterchangeSkeletalMeshSourceGraphs.Find(CaptureId);
	if (!CaptureGraphs)
	{
		return false;
	}
	FUnityImportedSkeletalMeshSourceGraph* Stored =
		CaptureGraphs->Find(FObjectKey(&SkeletalMesh));
	if (!Stored || !Stored->bGraphResolved)
	{
		return false;
	}
	OutGraph = MoveTemp(*Stored);
	CaptureGraphs->Remove(FObjectKey(&SkeletalMesh));
	if (CaptureGraphs->IsEmpty())
	{
		GUnityInterchangeSkeletalMeshSourceGraphs.Remove(CaptureId);
	}
	return true;
}

bool TakeUnityInterchangeStaticMeshSourceGraph(
	const FString& CaptureId,
	const UStaticMesh& StaticMesh,
	FUnityImportedStaticMeshSourceGraph& OutGraph)
{
	OutGraph = FUnityImportedStaticMeshSourceGraph();
	if (CaptureId.IsEmpty())
	{
		return false;
	}
	FScopeLock Lock(&GUnityInterchangeBoneIdentityMapsMutex);
	TMap<FObjectKey, FUnityImportedStaticMeshSourceGraph>* CaptureGraphs =
		GUnityInterchangeStaticMeshSourceGraphs.Find(CaptureId);
	FUnityImportedStaticMeshSourceGraph* Stored = CaptureGraphs
		? CaptureGraphs->Find(FObjectKey(&StaticMesh))
		: nullptr;
	if (!Stored || !Stored->bGraphResolved)
	{
		return false;
	}
	OutGraph = MoveTemp(*Stored);
	CaptureGraphs->Remove(FObjectKey(&StaticMesh));
	if (CaptureGraphs->IsEmpty())
	{
		GUnityInterchangeStaticMeshSourceGraphs.Remove(CaptureId);
	}
	return true;
}

void DiscardUnityInterchangeBoneIdentityCapture(const FString& CaptureId)
{
	if (CaptureId.IsEmpty())
	{
		return;
	}
	FScopeLock Lock(&GUnityInterchangeBoneIdentityMapsMutex);
	GUnityInterchangeBoneIdentityMaps.Remove(CaptureId);
	GUnityInterchangeSkeletalMeshSourceGraphs.Remove(CaptureId);
	GUnityInterchangeStaticMeshSourceGraphs.Remove(CaptureId);
}
