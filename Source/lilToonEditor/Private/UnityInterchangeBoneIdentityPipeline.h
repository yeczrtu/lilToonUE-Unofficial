#pragma once

#include "CoreMinimal.h"
#include "InterchangePipelineBase.h"
#include "UnityInterchangeBoneIdentityPipeline.generated.h"

class USkeletalMesh;
class UStaticMesh;
struct FUnityImportedBoneIdentityMap;
struct FUnityImportedSkeletalMeshSourceGraph;
struct FUnityImportedStaticMeshSourceGraph;

/**
 * Captures compact skeletal factory/scene identity while the Interchange node
 * container still exists. Interchange deliberately removes translated mesh and
 * scene nodes from UInterchangeAssetImportData, so neither bone nor render-
 * section identity can be reconstructed from the imported asset afterward.
 */
UCLASS(Transient)
class UUnityInterchangeBoneIdentityPipeline final : public UInterchangePipelineBase
{
	GENERATED_BODY()

public:
	void SetCaptureConfiguration(
		const FString& InCaptureId,
		bool bInCaptureBoneIdentity,
		bool bInCaptureSourceGraph)
	{
		CaptureId = InCaptureId;
		bCaptureBoneIdentity = bInCaptureBoneIdentity;
		bCaptureSourceGraph = bInCaptureSourceGraph;
	}

	virtual bool IsScripted() override
	{
		return false;
	}

	virtual bool SupportReimport() const override
	{
		return false;
	}

	virtual bool CanExecuteOnAnyThread(EInterchangePipelineTask) override
	{
		return false;
	}

protected:
	virtual void ExecutePostImportPipeline(
		const UInterchangeBaseNodeContainer* BaseNodeContainer,
		const FString& NodeKey,
		UObject* CreatedAsset,
		bool) override;

private:
	/** Identifies one synchronous FBX import; copied into Interchange's duplicate. */
	UPROPERTY()
	FString CaptureId;

	UPROPERTY()
	bool bCaptureBoneIdentity = false;

	UPROPERTY()
	bool bCaptureSourceGraph = false;
};

/** Moves the import-time mapping into the unitypackage import context. */
bool TakeUnityInterchangeBoneIdentityMap(
	const FString& CaptureId,
	const USkeletalMesh& SkeletalMesh,
	FUnityImportedBoneIdentityMap& OutMap);

/** Moves the exact imported LOD/mesh/scene source graph into the import context. */
bool TakeUnityInterchangeSkeletalMeshSourceGraph(
	const FString& CaptureId,
	const USkeletalMesh& SkeletalMesh,
	FUnityImportedSkeletalMeshSourceGraph& OutGraph);

/** Moves the exact LOD 0 mesh sources of an imported StaticMesh into the import context. */
bool TakeUnityInterchangeStaticMeshSourceGraph(
	const FString& CaptureId,
	const UStaticMesh& StaticMesh,
	FUnityImportedStaticMeshSourceGraph& OutGraph);

/** Removes any unconsumed results belonging to one completed import. */
void DiscardUnityInterchangeBoneIdentityCapture(const FString& CaptureId);
