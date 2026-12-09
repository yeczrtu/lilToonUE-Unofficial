#pragma once

#include "UnityPackageImportContext.h"
#include "lilToonUnityAnimatorTypes.h"

struct FUnityAnimationAnimatorOwner
{
	FlilToonAnimatorObjectRef Animator;
	FString InstanceIdentity;
	FString RootPath;
	bool bApplyRootMotion = true;
	TSet<FString> ControllerKeys;
};

/** How this package's Controllers play a clip, for Unity's use of saved IK goals. */
struct FUnityAnimationIKUsage
{
	/** False without the typed Animator inventory (Animator graph import disabled). */
	bool bAnalyzed = false;
	/** "Controller/Layer/State" with Foot IK; with Foot IK off on a layer without IK pass; "Controller/Layer" with IK pass. */
	TArray<FString> FootIKStates, ExactStates, IKPassLayers;
};

struct FUnityAnimationReferenceTargets
{
	bool bHasPrefabOwner = false;
	TSet<FString> ModelGuids;
	TSet<FString> PrefabGuids;
	TArray<FString> ReferencePaths;
	TArray<FString> Unresolved;
};

/** Import-scoped inventory. Build after FBX/Prefab resolution and reuse for all clips. */
class FUnityAnimationReferenceResolver
{
public:
	explicit FUnityAnimationReferenceResolver(const FlilToonUnityPackageImportContext& Context);
	~FUnityAnimationReferenceResolver();
	FUnityAnimationReferenceTargets Resolve(const FUnityAnimationClipData& Clip) const;
	FUnityAnimationIKUsage ResolveIKUsage(const FUnityAnimationClipData& Clip) const;
	FUnityAnimationReferenceTargets ResolveController(const FString& Guid, int64 FileId) const;
	bool ResolveAnimatorOwner(const FUnityPrefabRendererData& Renderer, FUnityAnimationAnimatorOwner& Out) const;
	/** Canonical model Transform fileID to paths relative to each exact receiving Animator. */
	TMap<int64, TArray<FString>> ResolveControllerBonePaths(const FlilToonAnimatorObjectRef& Controller, const FString& ModelGuid) const;
	/** True means Controller ownership is authoritative, including an unresolved path. */
	bool ResolveClipTransform(const FUnityAnimationClipData& Clip, const FString& ModelGuid, const FString& Path, TArray<int64>& OutFileIds) const;

	/**
	 * Avatar GUIDs (lower case; empty for an Animator without Avatar) of the Animators whose Controllers play the clip on
	 * the model's Renderers. False when no such Animator is known.
	 */
	bool ResolveClipAnimatorAvatars(const FUnityAnimationClipData& Clip, const FString& ModelGuid, TSet<FString>& OutAvatarGuids) const;

	/** Exact placed Renderer identities, indexed by Animator-relative path. */
	bool ResolveClipRenderers(const FUnityAnimationClipData& Clip, const FString& ModelGuid, const FString& Path, TArray<FUnityModelRendererSourceIdentity>& Out) const;

private:
	/** Controllers that play the clip; adds their reference paths and diagnostics to Result. */
	TSet<FString> CollectControllers(const FUnityAnimationClipData& Clip, FUnityAnimationReferenceTargets& Result) const;
	void ResolveOwners(const TSet<FString>& Controllers, FUnityAnimationReferenceTargets& Result) const;
	struct FData;
	TUniquePtr<FData> Data;
};
