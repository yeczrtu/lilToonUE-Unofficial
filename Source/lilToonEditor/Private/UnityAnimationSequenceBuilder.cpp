#include "UnityAnimationSequenceBuilder.h"
#include "lilToonUnityAnimationImportData.h"
#include "UnityAnimationClipPlayback.h"
#include "UnityAnimationCurves.h"
#include "UnityAnimationReferenceResolver.h"
#include "UnityHumanPoseEvaluator.h"
#include "UnityImportedReferencePose.h"
#include "lilToonUnityTransform.h"
#include "UnityAnimatorImportData.h"
#include "UObject/StrongObjectPtr.h"


#include "UnityPackageDiagnostics.h"
#include "UnityPackagePathResolver.h"
#include "UnityYamlPrimitives.h"

#include "Algo/StableSort.h"
#include "Animation/AnimData/CurveIdentifier.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimBoneCompressionSettings.h"
#include "Animation/AnimCurveCompressionSettings.h"
#include "Animation/AnimCurveCompressionCodec_CompressedRichCurve.h"
#include "AnimBoneCompressionCodec_ACL.h"
#include "Animation/MorphTarget.h"
#include "Animation/Skeleton.h"
#include "Curves/RichCurve.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/PackageName.h"
#include "Misc/FeedbackContext.h"
#include "Templates/Function.h"
#include "UObject/Package.h"

FString NormalizeMorphTargetLookupKey(FString Name)
{
	Name = StripUnityYamlScalar(Name);
	Name.TrimStartAndEndInline();
	if (Name.StartsWith(TEXT("blendShape."), ESearchCase::IgnoreCase))
	{
		Name.RightChopInline(11);
		Name.TrimStartAndEndInline();
	}
	Name = MakeSafeObjectName(Name);
	Name.ReplaceInline(TEXT("-"), TEXT("_"));
	Name.ReplaceInline(TEXT(" "), TEXT("_"));
	return Name.ToLower();
}

void AddMorphTargetLookupAlias(TMap<FString, FName>& Lookup, const FString& Alias, FName MorphTargetName)
{
	const FString Key = NormalizeMorphTargetLookupKey(Alias);
	if (!Key.IsEmpty())
	{
		Lookup.FindOrAdd(Key, MorphTargetName);
	}
}

TMap<FString, FName> BuildMorphTargetLookup(const TSet<FName>& MorphTargetNames)
{
	TMap<FString, FName> Lookup;
	for (const FName MorphTargetName : MorphTargetNames)
	{
		const FString Name = MorphTargetName.ToString();
		AddMorphTargetLookupAlias(Lookup, Name, MorphTargetName);

		const TCHAR* Separators[] = { TEXT("."), TEXT(":"), TEXT("|") };
		for (const TCHAR* Separator : Separators)
		{
			FString Prefix;
			FString Suffix;
			if (Name.Split(Separator, &Prefix, &Suffix, ESearchCase::CaseSensitive, ESearchDir::FromEnd))
			{
				AddMorphTargetLookupAlias(Lookup, Suffix, MorphTargetName);
			}
		}
	}
	return Lookup;
}

FName ResolveImportedMorphTargetName(
	const TSet<FName>& MorphTargetNames,
	const TMap<FString, FName>& MorphTargetLookup,
	const FUnityAnimationMorphCurveData& MorphCurve)
{
	const FName ExactName(*MorphCurve.MorphName);
	if (MorphTargetNames.Contains(ExactName))
	{
		return ExactName;
	}

	const FName SafeName(*MakeSafeObjectName(MorphCurve.MorphName));
	if (MorphTargetNames.Contains(SafeName))
	{
		return SafeName;
	}

	TArray<FString> Aliases;
	Aliases.Add(MorphCurve.MorphName);
	Aliases.Add(MorphCurve.Attribute);
	if (!MorphCurve.Path.IsEmpty())
	{
		Aliases.Add(MorphCurve.Path + TEXT(".") + MorphCurve.MorphName);
		Aliases.Add(MorphCurve.Path + TEXT("_") + MorphCurve.MorphName);
		Aliases.Add(MorphCurve.Path + TEXT("__") + MorphCurve.MorphName);
	}

	for (const FString& Alias : Aliases)
	{
		if (const FName* ResolvedName = MorphTargetLookup.Find(NormalizeMorphTargetLookupKey(Alias)))
		{
			return *ResolvedName;
		}
	}

	const FString MorphKey = NormalizeMorphTargetLookupKey(MorphCurve.MorphName);
	const FString PathKey = NormalizeMorphTargetLookupKey(MorphCurve.Path);
	for (const FName MorphTargetName : MorphTargetNames)
	{
		const FString TargetKey = NormalizeMorphTargetLookupKey(MorphTargetName.ToString());
		if (TargetKey.EndsWith(TEXT("_") + MorphKey) ||
			TargetKey.EndsWith(TEXT("__") + MorphKey) ||
			(!PathKey.IsEmpty() && TargetKey == PathKey + TEXT("_") + MorphKey) ||
			(!PathKey.IsEmpty() && TargetKey == PathKey + TEXT("__") + MorphKey))
		{
			return MorphTargetName;
		}
	}

	return NAME_None;
}


namespace
{
struct FAnimationModel
{
	FString Guid;
	const FUnityAnimationClipData* Clip = nullptr;
	const FUnityImportedBoneIdentityMap* Identities = nullptr;
	const TMap<int64, FUnityModelSourceTransformData>* Sources = nullptr;
	const FUnityModelImportSettings* Settings = nullptr;
	double Units = 0;
};

FAnimationModel ResolveModel(const FlilToonUnityPackageImportContext& Context, const USkeletalMesh* Mesh, const FUnityAnimationClipData& Clip)
{
	FAnimationModel Model;
	Model.Clip = &Clip;
	Model.Identities = Context.ImportedBoneIdentityMapsBySkeletalMesh.Find(const_cast<USkeletalMesh*>(Mesh));
	if (!Model.Identities || !Model.Identities->bGraphResolved) { return Model; }
	Model.Guid = Model.Identities->SourceGuid;
	Model.Sources = Context.ModelSourceTransformsByGuid.Find(Model.Guid);
	Model.Settings = Context.ModelImportSettingsByGuid.Find(Model.Guid);
	if (const double* Units = Context.ModelUnitScaleToCentimetersByGuid.Find(Model.Guid)) { Model.Units = *Units; }
	return Model;
}

bool MatchesRelativePath(FString SourcePath, const FString& ClipPath)
{
	for (const TCHAR* Kind : {TEXT("/Transform"), TEXT("/SkinnedMeshRenderer"), TEXT("/MeshRenderer")}) { SourcePath.RemoveFromEnd(Kind); }
	SourcePath.RemoveFromEnd(TEXT("/"));
	return SourcePath.Equals(ClipPath, ESearchCase::CaseSensitive) || (!ClipPath.IsEmpty() && SourcePath.EndsWith(TEXT("/") + ClipPath, ESearchCase::CaseSensitive));
}

const FUnityModelSourceTransformData* ResolveSourceByPath(const FlilToonUnityPackageImportContext& Context,
	const FAnimationModel& Model, const FString& Path)
{
	if (!Model.Sources) { return nullptr; }
	TSet<FString> Uids;
	const FUnityModelSourceTransformData* Found = nullptr;
	int64 FoundFileId = 0;
	auto Add = [&](int64 FileId)
	{
		if (const auto* Source = Model.Sources->Find(FileId); Source && !Source->ImportedJointUid.IsEmpty())
		{
			Uids.Add(Source->ImportedJointUid); Found = Source; FoundFileId = FileId;
		}
	};
	TArray<int64> ExactIds;
	if (Model.Clip && Model.Clip->FbxSourceUnitsToMeters <= 0 && Context.AnimationReferenceResolver &&
		Context.AnimationReferenceResolver->ResolveClipTransform(*Model.Clip, Model.Guid, Path, ExactIds))
	{
		for (int64 Id : ExactIds) { Add(Id); }
		return Uids.Num() == 1 ? Found : nullptr;
	}
	if (Path.IsEmpty()) { return nullptr; }
	const FString CacheKey = Model.Guid + TEXT("\n") + Path;
	if (const int64* Cached = Context.AnimationLegacySourceTransformsByPath.Find(CacheKey))
	{
		return *Cached != 0 ? Model.Sources->Find(*Cached) : nullptr;
	}
	if (const auto* Paths = Context.ModelObjectPathsByGuid.Find(Model.Guid))
	{
		for (const auto& Pair : *Paths) { if (MatchesRelativePath(Pair.Value, Path)) { Add(Pair.Key); } }
	}
	for (const auto& Alias : Context.PrefabObjectAliases)
	{
		if (!Alias.bAmbiguous && Alias.Kind == EUnityPrefabObjectKind::Transform &&
			Alias.CanonicalGuid.Equals(Model.Guid, ESearchCase::IgnoreCase) &&
			(MatchesRelativePath(Alias.Path, Path) || (Alias.bHasHierarchyPath && MatchesRelativePath(Alias.HierarchyPath, Path)))) { Add(Alias.CanonicalFileId); }
	}
	Context.AnimationLegacySourceTransformsByPath.Add(CacheKey, Uids.Num() == 1 ? FoundFileId : 0);
	return Uids.Num() == 1 ? Found : nullptr;
}

const FUnityImportedBoneIdentityBinding* BindingFor(const FAnimationModel& Model, const FUnityModelSourceTransformData* Source)
{
	return Source && Model.Identities ? Model.Identities->BindingsByImportedNodeUid.Find(Source->ImportedJointUid) : nullptr;
}

const FUnityFbxMorphTargetInfo* ResolveMorphRenderer(const FlilToonUnityPackageImportContext& Context,
	const FAnimationModel& Model, const FUnityAnimationMorphCurveData& Curve)
{
	const auto* Map = Context.FbxMorphTargetMapsByGuid.Find(Model.Guid);
	if (!Map || !Curve.bValid) { return nullptr; }
	TArray<FUnityModelRendererSourceIdentity> Identities;
	const bool bOwnedPath = Model.Clip && Model.Clip->FbxSourceUnitsToMeters <= 0 && Context.AnimationReferenceResolver &&
		Context.AnimationReferenceResolver->ResolveClipRenderers(*Model.Clip, Model.Guid, Curve.Path, Identities);
	const FUnityFbxMorphTargetInfo* Found = nullptr;
	for (const auto& Renderer : Map->Meshes)
	{
		const bool bMatches = bOwnedPath ? Identities.ContainsByPredicate([&](const auto& Identity)
		{
			return (Identity.MeshUid.IsEmpty() || Identity.MeshUid == Renderer.MeshUid) &&
				(Identity.ImportedNodeUid.IsEmpty() || Identity.ImportedNodeUid == Renderer.ImportedNodeUid);
		}) : MatchesRelativePath(Renderer.NodePath, Curve.Path);
		if (!bMatches) { continue; }
		if (Found) { return nullptr; }
		Found = &Renderer;
	}
	return Found;
}

const FUnityFbxMorphTargetInfo::FChannel* ResolveMorphChannel(const FlilToonUnityPackageImportContext& Context,
	const FAnimationModel& Model, const USkeletalMesh& Mesh, const FUnityAnimationMorphCurveData& Curve)
{
	const auto* Renderer = ResolveMorphRenderer(Context, Model, Curve);
	if (!Renderer) { return nullptr; }
	const FUnityFbxMorphTargetInfo::FChannel* Found = nullptr;
	for (const auto& Channel : Renderer->BlendShapeChannels)
	{
		if (Channel.ChannelName != Curve.MorphName) { continue; }
		bool bPresent = !Channel.ImportedTargetNames.IsEmpty();
		for (const FString& Name : Channel.ImportedTargetNames) { bPresent &= Mesh.FindMorphTarget(FName(*Name)) != nullptr; }
		if (!bPresent) { continue; }
		if (Found) { return nullptr; }
		Found = &Channel;
	}
	return Found;
}

FTransform SourcePose(const FAnimationModel& Model, const FUnityModelSourceTransformData& Source)
{
	const bool bBaked = Model.Settings && Model.Settings->bBakeAxisConversion;
	const FVector4 Q = bBaked ? Source.BakedLocalRotation : Source.UnbakedLocalRotation;
	return FTransform(FQuat(Q.X, Q.Y, Q.Z, Q.W), bBaked ? Source.BakedLocalPosition : Source.UnbakedLocalPosition,
		bBaked ? Source.BakedLocalScale : Source.UnbakedLocalScale);
}

FTransform SampleTransform(const FUnityAnimationTransformCurveData& Curve, float Time, const FTransform& Reference)
{
	FVector P = Reference.GetTranslation(), S = Reference.GetScale3D(); FQuat Q = Reference.GetRotation();
	FVector Euler = FVector::ZeroVector; bool bEuler = false, bQuaternion = false; int32 Order = 4;
	// Unity binds Transform components as complete vector/quaternion groups.
	// Missing components inside an authored group have their canonical defaults.
	for (const auto& Pair : Curve.ComponentCurves)
	{
		if (Pair.Key.StartsWith(TEXT("m_LocalPosition."))) { P = FVector::ZeroVector; }
		if (Pair.Key.StartsWith(TEXT("m_LocalScale."))) { S = FVector::OneVector; }
		if (Pair.Key.StartsWith(TEXT("m_LocalRotation."))) { Q = FQuat::Identity; }
	}
	for (const auto& Pair : Curve.ComponentCurves)
	{
		if (Pair.Key.StartsWith(TEXT("localEulerAnglesRaw."))) { Order = FMath::Clamp(Pair.Value.RotationOrder, 0, 5); break; }
	}
	for (const auto& Pair : Curve.ComponentCurves)
	{
		const int32 Axis = FString(TEXT("xyzw")).Find(Pair.Key.Right(1));
		if (Axis == INDEX_NONE) { continue; }
		if (Pair.Key.StartsWith(TEXT("m_LocalPosition.")) && Axis < 3) { P[Axis] = EvaluateUnityAnimationCurve(Pair.Value, Time, P[Axis]); }
		else if (Pair.Key.StartsWith(TEXT("m_LocalScale.")) && Axis < 3) { S[Axis] = EvaluateUnityAnimationCurve(Pair.Value, Time, S[Axis]); }
		else if (Pair.Key.StartsWith(TEXT("m_LocalRotation.")))
		{
			double* Components[] = {&Q.X, &Q.Y, &Q.Z, &Q.W};
			*Components[Axis] = EvaluateUnityAnimationCurve(Pair.Value, Time, static_cast<float>(*Components[Axis])); bQuaternion = true;
		}
		else if (Pair.Key.StartsWith(TEXT("localEulerAnglesRaw.")) && Axis < 3)
		{
			Euler[Axis] = EvaluateUnityAnimationCurve(Pair.Value, Time, Euler[Axis]); bEuler = true;
		}
	}
	if (bEuler && !bQuaternion)
	{
		Q = UE::lilToon::Unity::QuaternionFromEulerAngles(Euler, Order);
	}
	if (Q.SizeSquared() < UE_SMALL_NUMBER) { Q = Reference.GetRotation(); }
	return FTransform(Q.GetNormalized(), P, S);
}

FTransform SamplePlaybackTransform(const FUnityClipPlayback& Playback, const FUnityAnimationTransformCurveData& Curve, float Time, const FTransform& Reference)
{
	const FTransform Value = SampleTransform(Curve, Time, Reference);
	if (!Playback.bLoopPose) { return Value; }
	return ApplyUnityLoopPose(Playback, Time, Value, SampleTransform(Curve, static_cast<float>(Playback.Start), Reference),
		SampleTransform(Curve, static_cast<float>(Playback.Start + Playback.Length), Reference));
}

// The sequence is the pose without Foot IK and OnAnimatorIK. Unity applies Foot IK (the saved foot goals, or the body
// centre without them) in Foot IK states, and OnAnimatorIK scripts on IK pass layers; it reads saved goals nowhere else.
void ClassifyUnityControllerIK(const FlilToonUnityPackageImportContext& Context, const FUnityAnimationClipData& Clip,
	TArray<FString>& OutUnresolved, TArray<FString>& OutNotes)
{
	const FUnityAnimationIKUsage Usage = Context.AnimationReferenceResolver ? Context.AnimationReferenceResolver->ResolveIKUsage(Clip) : FUnityAnimationIKUsage();
	auto Join = [](const TArray<FString>& Items) { return FString::Join(Items, TEXT(", ")); };
	if (!Usage.FootIKStates.IsEmpty() || !Usage.IKPassLayers.IsEmpty())
	{
		FString Line = TEXT("Controller IK is not converted; the sequence is the pose without Foot IK and OnAnimatorIK.");
		if (!Usage.FootIKStates.IsEmpty()) { Line += TEXT(" Foot IK states: ") + Join(Usage.FootIKStates) + TEXT("."); }
		if (!Usage.IKPassLayers.IsEmpty()) { Line += TEXT(" IK pass layers (OnAnimatorIK scripts set the goals): ") + Join(Usage.IKPassLayers) + TEXT("."); }
		if (!Usage.ExactStates.IsEmpty()) { Line += TEXT(" Exact for: ") + Join(Usage.ExactStates) + TEXT("."); }
		OutUnresolved.AddUnique(Line);
	}
	else if (!HasUnitySavedIKGoals(Clip)) { return; }
	else if (!Usage.bAnalyzed) { OutUnresolved.AddUnique(TEXT("Saved IK goals: Foot IK and IK pass use is not analyzed while Animator graph import is disabled; the sequence is the pose without them.")); }
	else if (Usage.ExactStates.IsEmpty()) { OutUnresolved.AddUnique(TEXT("Saved IK goals: no Controller state in this package plays the clip, so Unity's Foot IK use is unknown; the sequence is the pose without Foot IK.")); }
	else { OutNotes.AddUnique(TEXT("Saved IK goals are unused: every Controller state that plays this clip has Foot IK off on a layer without IK pass, so Unity's pose is this FK pose.")); }
}

struct FAnimationTrack
{
	const FUnityModelSourceTransformData* Source = nullptr;
	TUniquePtr<FUnityModelSourceTransformData> NormalizedSource;
	const FUnityImportedBoneIdentityBinding* Binding = nullptr;
	const FUnityAnimationTransformCurveData* Curve = nullptr;
	int32 HumanNode = INDEX_NONE;
	bool bRootCompensation = false;
	/** False for an Avatar skeleton bone of a clip without Humanoid curves: a Controller layer keeps it from the layers below. */
	bool bControllerWrite = true;
	TArray<FVector3f> Positions;
	TArray<FQuat4f> Rotations;
	TArray<FVector3f> Scales;
};
}

FUnityAnimationTargetCompatibility EvaluateUnityAnimationTargetCompatibility(
	const FlilToonUnityPackageImportContext& Context, const FUnityAnimationClipData& Clip, const USkeletalMesh* PreviewMesh)
{
	FUnityAnimationTargetCompatibility Result;
	if (!PreviewMesh) { return Result; }
	const auto Model = ResolveModel(Context, PreviewMesh, Clip);
	for (const auto& Curve : Clip.MorphCurves) { Result.ResolvedMorphCurveCount += ResolveMorphChannel(Context, Model, *PreviewMesh, Curve) ? 1 : 0; }
	for (const auto& Pair : Clip.TransformCurvesByPath) { Result.ResolvedTransformCurveCount += BindingFor(Model, ResolveSourceByPath(Context, Model, Pair.Key)) ? 1 : 0; }
	return Result;
}

bool IsUnityAnimationTransformBoundToBone(const FlilToonUnityPackageImportContext& Context, const FUnityAnimationClipData& Clip, const FString& Path,
	const TArray<USkeletalMesh*>& Targets)
{
	for (USkeletalMesh* Target : Targets)
	{
		const auto Model = ResolveModel(Context, Target, Clip);
		if (BindingFor(Model, ResolveSourceByPath(Context, Model, Path))) { return true; }
	}
	return false;
}

bool IsUnityAnimationPoseForOtherSkeletons(const FlilToonUnityPackageImportContext& Context, const FUnityAnimationClipData& Clip,
	const USkeletalMesh* Target, const TArray<USkeletalMesh*>& Targets)
{
	if (!Target || !Clip.HumanoidCurvesByAttribute.IsEmpty() || !Context.AnimationReferenceResolver || Clip.FbxSourceUnitsToMeters > 0) { return false; }
	const auto Model = ResolveModel(Context, Target, Clip); bool bOtherPose = false;
	for (const auto& Curve : Clip.MorphCurves)
	{
		TArray<FUnityModelRendererSourceIdentity> CurrentRenderers;
		// An ambiguous or failed binding on this model is still a failure. Only
		// authoritative absence permits projection onto a different Skeleton.
		if (!Context.AnimationReferenceResolver->ResolveClipRenderers(Clip, Model.Guid, Curve.Path, CurrentRenderers) || !CurrentRenderers.IsEmpty()) { return false; }
		const bool bResolvedElsewhere = Targets.ContainsByPredicate([&](const auto* Other)
		{
			return Other && Other->GetSkeleton() != Target->GetSkeleton() && ResolveMorphRenderer(Context, ResolveModel(Context, Other, Clip), Curve);
		});
		if (!bResolvedElsewhere) { return false; } bOtherPose = true;
	}
	for (const auto& Pair : Clip.TransformCurvesByPath)
	{
		if (BindingFor(Model, ResolveSourceByPath(Context, Model, Pair.Key))) { return false; }
		for (const auto* Other : Targets)
		{
			if (!Other || Other->GetSkeleton() == Target->GetSkeleton()) { continue; }
			const auto OtherModel = ResolveModel(Context, Other, Clip);
			bOtherPose |= BindingFor(OtherModel, ResolveSourceByPath(Context, OtherModel, Pair.Key)) != nullptr;
		}
	}
	return bOtherPose;
}

namespace
{
/** The pose Unity subtracts from a clip in an additive layer. */
struct FUnityAdditiveReference
{
	/** Another clip; null for the clip itself. */
	const FUnityAnimationClipData* Clip = nullptr;
	float Time = 0;
	/** The FBX take at the reference frame (FUnityAnimationClipData::FbxAdditiveReferencePose). */
	bool bFbxPose = false;
};

/** The Avatar of the Animators that play a clip on a model, which decides how Unity binds the clip's curves. */
enum class EUnityClipAvatar : uint8 { Unknown, None, Generic, Humanoid, Conflict };

EUnityClipAvatar ResolveClipAvatar(const FlilToonUnityPackageImportContext& Context, const FAnimationModel& Model,
	const FUnityAnimationClipData& Clip, FString& OutAvatars)
{
	TSet<FString> Avatars;
	if (Model.Guid.IsEmpty() || !Context.AnimationReferenceResolver ||
		!Context.AnimationReferenceResolver->ResolveClipAnimatorAvatars(Clip, Model.Guid, Avatars)) { return EUnityClipAvatar::Unknown; }
	TArray<FString> Names;
	for (const FString& Avatar : Avatars) { Names.Add(Avatar.IsEmpty() ? TEXT("none") : Avatar); }
	Names.Sort(); OutAvatars = FString::Join(Names, TEXT(", "));
	if (Avatars.Num() != 1) { return EUnityClipAvatar::Conflict; }
	const FString& Avatar = *Avatars.CreateConstIterator();
	if (Avatar.IsEmpty()) { return EUnityClipAvatar::None; }
	// The model's own Avatar, or the one it copies (Copy From Other Avatar). Another model's Avatar maps its human bones
	// by its own description, which is not resolved here.
	TSet<FString> Own; Own.Add(Model.Guid.ToLower());
	for (const FUnityModelImportSettings* Settings = Model.Settings; Settings && Settings->AvatarSetup == 2 && Settings->SourceAvatar.IsValid();)
	{
		const FString Source = Settings->SourceAvatar.Guid.ToLower();
		if (Own.Contains(Source)) { break; }
		Own.Add(Source); Settings = Context.ModelImportSettingsByGuid.Find(Source);
	}
	if (!Own.Contains(Avatar)) { return EUnityClipAvatar::Conflict; }
	return Model.Settings && Model.Settings->AnimationType == 3 ? EUnityClipAvatar::Humanoid : EUnityClipAvatar::Generic;
}

/** The Humanoid rig of the model's Avatar, following Avatar copies. */
bool BuildAnimationHumanRig(const FlilToonUnityPackageImportContext& Context, const FAnimationModel& Model, FUnityHumanPoseRig& Rig, FString& Reason)
{
	const FUnityModelImportSettings* AvatarSettings = Model.Settings;
	TSet<FString> AvatarSources;
	AvatarSources.Add(Model.Guid);
	while (AvatarSettings && AvatarSettings->AvatarSetup == 2 && AvatarSettings->SourceAvatar.IsValid())
	{
		const FString SourceGuid = AvatarSettings->SourceAvatar.Guid.ToLower();
		if (AvatarSources.Contains(SourceGuid)) { Reason = TEXT("Cyclic Avatar copy source: ") + SourceGuid; AvatarSettings = nullptr; break; }
		AvatarSources.Add(SourceGuid);
		AvatarSettings = Context.ModelImportSettingsByGuid.Find(SourceGuid);
		if (!AvatarSettings) { Reason = TEXT("Avatar copy source is not included in this package: ") + SourceGuid; }
	}
	if (AvatarSettings && AvatarSettings->AvatarSetup == 2 && !AvatarSettings->SourceAvatar.IsValid())
	{
		Reason = TEXT("Avatar copy setup has no valid source reference."); AvatarSettings = nullptr;
	}
	return AvatarSettings && Model.Sources && BuildUnityHumanPoseRig(*AvatarSettings, Rig, Reason);
}

UAnimationAsset* BuildUnityAnimationAsset(FlilToonUnityPackageImportContext& Context, const FUnityAnimationClipData& InClip,
	USkeletalMesh* Mesh, int32& OutUnresolvedMorphCount, TArray<FString>& OutUnresolvedBindings, const FUnityAdditiveReference* Additive, bool bStateMirror = false)
{
	OutUnresolvedMorphCount = 0;
	if (!Mesh || !Mesh->GetSkeleton()) { return nullptr; }
	// Unity binds a clip by the Avatar of the Animator that plays it. FBX takes keep their source transforms (Unity
	// retargets them to muscles at import), so the rule does not apply to them.
	const bool bFbxTake = InClip.FbxSourceUnitsToMeters > 0;
	FString AvatarGuids;
	const EUnityClipAvatar Avatar = bFbxTake ? EUnityClipAvatar::Unknown : ResolveClipAvatar(Context, ResolveModel(Context, Mesh, InClip), InClip, AvatarGuids);
	const bool bGenericAvatar = Avatar == EUnityClipAvatar::None || Avatar == EUnityClipAvatar::Generic;
	TArray<FString> Notes;
	// Without a Humanoid Avatar, Unity binds no Humanoid curve (measured): the clip plays its Generic curves only.
	TOptional<FUnityAnimationClipData> GenericClip;
	if (bGenericAvatar && !InClip.HumanoidCurvesByAttribute.IsEmpty())
	{
		GenericClip.Emplace(InClip); GenericClip->HumanoidCurvesByAttribute.Reset();
		Notes.Add(Avatar == EUnityClipAvatar::None ? TEXT("The Animator that plays this clip has no Avatar: Unity ignores the Humanoid curves, so they are not converted.")
			: TEXT("The Animator that plays this clip has a Generic Avatar: Unity ignores the Humanoid curves, so they are not converted."));
	}
	const FUnityAnimationClipData& SourceClip = GenericClip ? *GenericClip : InClip;
	// The clip Mirror reflects the Humanoid pose only: Generic curves, auxiliary bones and morphs keep their values.
	// A state Mirror plays the clip with the opposite Mirror, exactly as the clip's own Mirror would (measured).
	auto Mirrored = [](const FUnityAnimationClipData& Source)
	{
		FUnityAnimationClipData Result(Source);
		Result.HumanoidCurvesByAttribute = MirrorUnityHumanoidCurves(Source.HumanoidCurvesByAttribute);
		return Result;
	};
	TOptional<FUnityAnimationClipData> MirroredClip;
	if (SourceClip.bMirror != bStateMirror && !SourceClip.HumanoidCurvesByAttribute.IsEmpty()) { MirroredClip.Emplace(Mirrored(SourceClip)); }
	const FUnityAnimationClipData& Clip = MirroredClip ? *MirroredClip : SourceClip;
	// A mirrored clip adds mirrored deltas: the reference is subtracted in the same mirrored pose space. Under a state
	// Mirror, Unity subtracts the reference as the clip plays without the state Mirror (measured).
	TOptional<FUnityAnimationClipData> MirroredReference, AuthoredClip;
	const FUnityAnimationClipData* ReferenceClip = Additive ? (Additive->Clip ? Additive->Clip : &Clip) : nullptr;
	if (Additive && Additive->Clip && SourceClip.bMirror && !Additive->Clip->HumanoidCurvesByAttribute.IsEmpty())
	{
		MirroredReference.Emplace(Mirrored(*Additive->Clip));
		ReferenceClip = &*MirroredReference;
	}
	if (Additive && !Additive->Clip && bStateMirror && !SourceClip.HumanoidCurvesByAttribute.IsEmpty())
	{
		AuthoredClip.Emplace(SourceClip.bMirror ? Mirrored(SourceClip) : SourceClip);
		ReferenceClip = &*AuthoredClip;
	}
	// Loop Time, Cycle Offset and Loop Pose are baked into the sequence timeline.
	const FUnityClipPlayback Playback(Clip);
	const auto Model = ResolveModel(Context, Mesh, Clip);
	// Unity binds no Transform curve to the Avatar's human bones and their ancestors (measured): with a Humanoid Avatar,
	// the Humanoid pose (unauthored muscles at 0) sets the human bones and the Avatar's default pose the other ancestors,
	// with or without Humanoid curves in the clip. Transforms outside that skeleton keep their curves.
	const bool bHumanCurves = !Clip.HumanoidCurvesByAttribute.IsEmpty();
	const bool bHumanModel = Model.Settings && Model.Settings->AnimationType == 3;
	FUnityHumanPoseRig Rig;
	FString RigReason;
	const bool bRig = (bHumanCurves || (bHumanModel && !bGenericAvatar)) && BuildAnimationHumanRig(Context, Model, Rig, RigReason);
	const auto* Joints = Context.ModelHumanoidSourceJointsByGuid.Find(Model.Guid);
	auto NodeJointUids = [&](int32 Node)
	{
		TSet<FString> Uids;
		if (Joints) { for (const auto& Joint : *Joints) { if (Joint.Name == Rig.Nodes[Node].Name) { Uids.Add(Joint.ImportedJointUid); } } }
		return Uids;
	};
	// Bound Transform paths on the Avatar skeleton. Without a rig, the skeleton is found by name: the assigned human
	// bones and their ancestors in the Avatar's skeleton description.
	TMap<FString, int32> AvatarPaths;
	TArray<FString> UnmappedAvatarPaths;
	TSet<FString> AvatarSkeletonNames;
	if (!bRig && bHumanModel)
	{
		for (const auto& Assignment : Model.Settings->HumanBoneNames)
		{
			for (FString Name = Assignment.Value; !Name.IsEmpty() && !AvatarSkeletonNames.Contains(Name);)
			{
				AvatarSkeletonNames.Add(Name);
				const auto* Node = Model.Settings->HumanSkeleton.FindByPredicate([&](const auto& N) { return N.Name == Name; });
				Name = Node ? Node->ParentName : FString();
			}
		}
	}
	if (!bFbxTake && !bGenericAvatar && Joints)
	{
		for (const auto& Pair : Clip.TransformCurvesByPath)
		{
			const auto* Source = ResolveSourceByPath(Context, Model, Pair.Key);
			if (!BindingFor(Model, Source)) { continue; }
			const auto* Joint = Joints->FindByPredicate([&](const auto& J) { return J.ImportedJointUid == Source->ImportedJointUid; });
			if (!Joint) { continue; }
			if (bRig)
			{
				const int32 Node = Rig.Nodes.IndexOfByPredicate([&](const auto& N) { return N.Name == Joint->Name; });
				if (Node == INDEX_NONE) { continue; }
				const TSet<FString> Uids = NodeJointUids(Node);
				if (Uids.Num() == 1 && Uids.Contains(Source->ImportedJointUid)) { AvatarPaths.Add(Pair.Key, Node); }
				else { OutUnresolvedBindings.AddUnique(TEXT("Ambiguous human joint: ") + Rig.Nodes[Node].Name); }
			}
			else if (AvatarSkeletonNames.Contains(Joint->Name)) { UnmappedAvatarPaths.Add(Pair.Key); }
		}
	}
	TMap<FString, int32> ReplacedPaths;
	if (Avatar == EUnityClipAvatar::Humanoid && bRig) { ReplacedPaths = AvatarPaths; }
	else
	{
		TArray<FString> Undetermined;
		AvatarPaths.GetKeys(Undetermined); Undetermined.Append(UnmappedAvatarPaths); Undetermined.Sort();
		for (const FString& Path : Undetermined)
		{
			OutUnresolvedBindings.AddUnique(Avatar == EUnityClipAvatar::Humanoid
				? TEXT("Unity's Humanoid Animator replaces this Transform curve with the Humanoid pose, which cannot be evaluated here; the authored Transform is kept: ") + Path
				: Avatar == EUnityClipAvatar::Conflict
				? FString::Printf(TEXT("The Animators that play this clip on this model have different or another model's Avatars (%s), so Unity's binding of this Transform curve is not determined; the authored Transform is kept: %s"), *AvatarGuids, *Path)
				: TEXT("No Animator in this package plays this clip on this model, so it is not determined whether Unity applies this Transform curve (no or Generic Avatar) or replaces it with the Humanoid pose (Humanoid Avatar); the authored Transform is kept: ") + Path);
		}
	}
	// Constancy only controls sampling; unsupported events/data remain diagnostics.
	bool bStatic = true;
	const float End = Clip.StartTime + Clip.LengthSeconds;
	for (const auto& Curve : Clip.MorphCurves) { bStatic &= IsUnityAnimationCurveConstant(Curve, Clip.StartTime, End); }
	for (const auto& Pair : Clip.HumanoidCurvesByAttribute) { bStatic &= IsUnityAnimationCurveConstant(Pair.Value, Clip.StartTime, End); }
	for (const auto& Pair : Clip.TransformCurvesByPath)
	{
		if (ReplacedPaths.Contains(Pair.Key) || !BindingFor(Model, ResolveSourceByPath(Context, Model, Pair.Key))) { continue; }
		for (const auto& Component : Pair.Value.ComponentCurves) { bStatic &= IsUnityAnimationCurveConstant(Component.Value, Clip.StartTime, End); }
	}
	double Rate = Clip.SampleRate > 0 ? Clip.SampleRate : 30.0;
	const double Duration = Clip.LengthSeconds > 0 ? Clip.LengthSeconds : 1.0 / Rate;
	if (!FMath::IsFinite(Duration) || !FMath::IsFinite(Rate) || !FMath::IsFinite(Clip.StartTime) || Duration <= 0) { OutUnresolvedBindings.AddUnique(TEXT("Non-finite animation interval or sample rate.")); return nullptr; }
	bool bContinuousBoneCurve = false;
	TArray<float> StepTimes, CornerTimes;
	if (!bStatic && Clip.LengthSeconds > 0 && Clip.FbxSourceUnitsToMeters <= 0)
	{
		Rate = FMath::Max(Rate, 4.0 / Clip.LengthSeconds);
		auto IncludeKeyIntervals = [&](const FUnityAnimationMorphCurveData& Curve)
		{
			// Clip playback holds the end keys, so a sloped curve end inside the clip is a corner.
			if (Curve.Keys.Num() > 1)
			{
				const auto& First = Curve.Keys[0]; const auto& Last = Curve.Keys.Last();
				if (First.Time > Clip.StartTime && First.Time < End && FMath::IsFinite(First.OutSlope) && First.OutSlope != 0) { CornerTimes.AddUnique(First.Time); }
				if (Last.Time > Clip.StartTime && Last.Time < End && FMath::IsFinite(Last.InSlope) && Last.InSlope != 0) { CornerTimes.AddUnique(Last.Time); }
			}
			for (int32 Index = 1; Index < Curve.Keys.Num(); ++Index)
			{
				const auto& A = Curve.Keys[Index - 1]; const auto& B = Curve.Keys[Index];
				if (A.Time >= End || B.Time <= Clip.StartTime || B.Time <= A.Time) { continue; }
				if (A.Value != B.Value || A.OutSlope != 0 || B.InSlope != 0)
				{
					// Float key times on the clip's sample grid differ from whole frames by rounding. Use the exact
					// interval, or the frame count gains one and the frames drift off the keys.
					double Interval = static_cast<double>(B.Time) - A.Time;
					const double GridFrames = Interval * Clip.SampleRate;
					if (Clip.SampleRate > 0 && GridFrames >= 0.5 && FMath::Abs(GridFrames - FMath::RoundToDouble(GridFrames)) < 1e-3) { Interval = FMath::RoundToDouble(GridFrames) / Clip.SampleRate; }
					Rate = FMath::Max(Rate, 4.0 / Interval);
				}
				if (IsUnityAnimationCurveConstant(Curve, FMath::Max(A.Time, Clip.StartTime), FMath::Min(B.Time, End))) { continue; }
				if (!FMath::IsFinite(A.OutSlope) || !FMath::IsFinite(B.InSlope)) { StepTimes.AddUnique(B.Time); }
				else { bContinuousBoneCurve = true; }
			}
		};
		for (const auto& Pair : Clip.HumanoidCurvesByAttribute) { IncludeKeyIntervals(Pair.Value); }
		for (const auto& Pair : Clip.TransformCurvesByPath)
		{
			if (ReplacedPaths.Contains(Pair.Key) || !BindingFor(Model, ResolveSourceByPath(Context, Model, Pair.Key))) { continue; }
			for (const auto& Component : Pair.Value.ComponentCurves) { IncludeKeyIntervals(Component.Value); }
		}
		// Packed quaternion curves retain cubic tangents. Four samples per shortest interval
		// can exceed 0.1 degrees after linear bone-track interpolation (Unity spin fixture).
		// Keep the existing sampling policy for uncompressed clips, and double its density here.
		if (Clip.bHasDecodedCompressedRotations) { Rate *= 2; }
	}
	// The float clip length carries the same rounding, relative to the frame count.
	double FrameCount = bStatic ? 1.0 : FMath::Max(1.0, FMath::CeilToDouble(Clip.LengthSeconds * Rate - FMath::Max(1e-5, Clip.LengthSeconds * Rate * 1e-6)));
	// Packed key times are whole centiseconds. Prefer a frame count, up to four times the minimum, that
	// samples every corner exactly. A linear bone track otherwise cuts it by up to one frame.
	// A Cycle Offset moves the wrap from stop to start inside the sequence; sample it exactly too.
	TArray<double> AlignedTimes;
	if (Clip.bHasDecodedCompressedRotations) { for (float Time : CornerTimes) { AlignedTimes.Add(Playback.PlaybackTime(Time)); } }
	if (Playback.WrapTime() > 0) { AlignedTimes.Add(Playback.WrapTime()); }
	if (!bStatic && !AlignedTimes.IsEmpty() && FMath::IsFinite(FrameCount) && FrameCount <= 1000000)
	{
		// Alignment never selects a count whose output rate (Frames / Duration) is not representable.
		const double Limit = FMath::Min3(FrameCount * 4, 1000000.0, FMath::FloorToDouble((MAX_int32 - 1.0) * Duration));
		for (double Candidate = FrameCount; Candidate <= Limit; ++Candidate)
		{
			bool bAligned = true;
			for (double Time : AlignedTimes)
			{
				const double Frame = Time * Candidate / Duration;
				if (FMath::Abs(Frame - FMath::RoundToDouble(Frame)) > 1e-4) { bAligned = false; break; }
			}
			if (bAligned) { FrameCount = Candidate; break; }
		}
	}
	// Check the rate the frame count implies too: it, not the requested Rate, becomes the FFrameRate below.
	if (!FMath::IsFinite(FrameCount) || FrameCount > 1000000 || Rate > MAX_int32 || FrameCount / Duration > MAX_int32 - 1.0)
	{
		OutUnresolvedBindings.AddUnique(TEXT("Clip requires more animation samples than can be represented safely.")); return nullptr;
	}
	const int32 Frames = static_cast<int32>(FrameCount);
	// Fit the rational UE rate to the authored interval. Rounding the source FPS
	// or adding a trailing frame changes the duration of short/nonintegral clips.
	Rate = Frames / Duration;
	const int32 Denominator = FMath::Max(1, FMath::Min(1000000, FMath::FloorToInt((MAX_int32 - 1.0) / Rate)));
	const FFrameRate FrameRate(FMath::RoundToInt(Rate * Denominator), Denominator);
	if (!FrameRate.IsValid()) { OutUnresolvedBindings.AddUnique(TEXT("Animation duration cannot be represented by a standard frame rate.")); return nullptr; }
	if (!StepTimes.IsEmpty())
	{
		if (bContinuousBoneCurve) { OutUnresolvedBindings.AddUnique(TEXT("Mixed stepped and continuous bone curves cannot retain per-track interpolation in AnimSequence.")); }
		for (float Time : StepTimes)
		{
			const double Frame = Playback.PlaybackTime(Time) * Rate;
			if (FMath::Abs(Frame - FMath::RoundToDouble(Frame)) > 1e-5)
			{
				OutUnresolvedBindings.AddUnique(TEXT("A bone step falls between output frames; its transition time is quantized.")); break;
			}
		}
	}
	const int32 KeyCount = Frames + 1;
	TArray<FAnimationTrack> Tracks;
	for (const auto& Pair : Clip.TransformCurvesByPath)
	{
		const auto* Source = ResolveSourceByPath(Context, Model, Pair.Key);
		const auto* Binding = BindingFor(Model, Source);
		// Non-bone bindings are handled by the state builder, including diagnostics.
		if (!Source || !Binding) { continue; }
		if (const int32* Node = ReplacedPaths.Find(Pair.Key))
		{
			// The Humanoid pose fills this track. A Controller layer writes the Humanoid pose for a clip with Humanoid
			// curves; for one without, it keeps the pose of the layers below (measured).
			FAnimationTrack Track; Track.Source = Source; Track.Binding = Binding; Track.HumanNode = *Node; Track.bControllerWrite = bHumanCurves;
			Tracks.Add(MoveTemp(Track)); continue;
		}
		bool bValid = true;
		int32 EulerOrder = INDEX_NONE;
		for (const auto& Component : Pair.Value.ComponentCurves)
		{
			bValid &= Component.Value.bValid;
			if (Component.Key.StartsWith(TEXT("localEulerAnglesRaw.")))
			{
				const int32 Order = Component.Value.RotationOrder;
				bValid &= Order >= 0 && Order < 6 && (EulerOrder == INDEX_NONE || EulerOrder == Order);
				EulerOrder = Order;
			}
		}
		if (!bValid) { OutUnresolvedBindings.AddUnique(TEXT("Invalid Transform: ") + Pair.Key); continue; }
		if (bFbxTake && bHumanModel && Joints)
		{
			for (const auto& Joint : *Joints)
			{
				if (Joint.ImportedJointUid != Source->ImportedJointUid) { continue; }
				for (const auto& Assignment : Model.Settings->HumanBoneNames)
				{
					if (Assignment.Value == Joint.Name)
					{
						OutUnresolvedBindings.AddUnique(TEXT("Authored Transform is preserved as a bone pose; Unity Humanoid Animator may replace this binding during muscle evaluation: ") + Pair.Key);
					}
				}
			}
		}
		FAnimationTrack Track; Track.Source = Source; Track.Binding = Binding; Track.Curve = &Pair.Value; Tracks.Add(MoveTemp(Track));
	}
	bool bHuman = false;
	if (bHumanCurves || !ReplacedPaths.IsEmpty() || (Avatar == EUnityClipAvatar::Humanoid && !UnmappedAvatarPaths.IsEmpty()))
	{
		bHuman = bRig && Joints;
		if (bHuman && bHumanCurves)
		{
			TSet<int32> Authored;
			bool bBody = false;
			for (const auto& Pair : Clip.HumanoidCurvesByAttribute) { bBody |= Pair.Key.StartsWith(TEXT("Root")) || Pair.Key.StartsWith(TEXT("Motion")) || Pair.Key.Contains(TEXT("TDOF")); }
			for (const auto& Muscle : UE::lilToon::UnityHuman::Muscles)
			{
				if (Clip.HumanoidCurvesByAttribute.Contains(Muscle.Attribute)) { Authored.Add(Muscle.Bone); bBody |= Muscle.Bone < 24; }
			}
			for (int32 Human = 0; Human < UE::lilToon::UnityHuman::BoneCount; ++Human)
			{
				const int32 Node = Rig.Joints[Human].Node;
				if (Node == INDEX_NONE || (!bBody && !Authored.Contains(Human))) { continue; }
				const TSet<FString> Uids = NodeJointUids(Node);
				if (Uids.Num() != 1) { OutUnresolvedBindings.AddUnique(TEXT("Ambiguous human joint: ") + Rig.Nodes[Node].Name); continue; }
				const FString Uid = *Uids.CreateConstIterator();
				const FUnityModelSourceTransformData* Source = nullptr;
				for (const auto& Pair : *Model.Sources) { if (Pair.Value.ImportedJointUid == Uid) { Source = &Pair.Value; break; } }
				const auto* Binding = BindingFor(Model, Source);
				if (!Binding || !Source) { OutUnresolvedBindings.AddUnique(TEXT("Unresolved human joint: ") + Rig.Nodes[Node].Name); continue; }
				if (Tracks.ContainsByPredicate([&](const auto& Track) { return Track.Binding->BoneName == Binding->BoneName; })) { continue; }
				FAnimationTrack Track; Track.Source = Source; Track.Binding = Binding; Track.HumanNode = Node; Tracks.Add(MoveTemp(Track));
			}
		}
		else if (!bHuman)
		{
			if (RigReason.IsEmpty()) { RigReason = TEXT("Missing exact FBX joint inventory or ModelImporter settings."); }
			OutUnresolvedBindings.AddUnique(TEXT("Humanoid: ") + RigReason);
		}
	}
	if (!ReplacedPaths.IsEmpty())
	{
		TArray<FString> Paths; ReplacedPaths.GetKeys(Paths); Paths.Sort();
		Notes.Add(TEXT("Unity's Humanoid Animator binds no Transform curve to the Avatar's human bones and their ancestors: the Humanoid pose (unauthored muscles at 0) replaces them, as in Unity: ") + FString::Join(Paths, TEXT(", ")));
		if (!bHumanCurves) { Notes.Add(TEXT("The clip has no Humanoid curves: a Controller layer that plays it keeps the Humanoid pose of the layers below, as in Unity, so these bones are not in its write profile.")); }
	}
	TMap<FName, TArray<FRichCurveKey>> MorphKeys;
	TMap<FName, FCurveAttributes> MorphAttributes;
	TSet<FName> ConflictingMorphs;
	for (const auto& Curve : Clip.MorphCurves)
	{
		const auto* Channel = ResolveMorphChannel(Context, Model, *Mesh, Curve);
		if (!Channel || Channel->ImportedTargetNames.Num() != 1 || Channel->FullWeights.Num() != 1 || Channel->FullWeights[0] == 0)
		{
			++OutUnresolvedMorphCount; OutUnresolvedBindings.AddUnique(DescribeUnityAnimationBinding(Curve)); continue;
		}
		const FName Name(*Channel->ImportedTargetNames[0]);
		if (MorphKeys.Contains(Name) || ConflictingMorphs.Contains(Name))
		{
			++OutUnresolvedMorphCount; OutUnresolvedBindings.AddUnique(TEXT("Conflicting morph binding: ") + DescribeUnityAnimationBinding(Curve));
			MorphKeys.Remove(Name); ConflictingMorphs.Add(Name); continue;
		}
		TArray<FRichCurveKey>& Keys = MorphKeys.Add(Name);
		auto Extrapolation = [](int32 Mode) { return Mode == 0 ? RCCE_Oscillate : Mode == 1 ? RCCE_Cycle : RCCE_Constant; };
		MorphAttributes.Add(Name, FCurveAttributes().SetPreExtrapolation(Extrapolation(Curve.PreInfinity)).SetPostExtrapolation(Extrapolation(Curve.PostInfinity)));
		const double Factor = 1.0 / Channel->FullWeights[0];
		// Additive layers add the weight change from the reference; a weight the reference lacks counts as 0, as in Unity.
		double Reference = 0;
		if (Additive && !Additive->bFbxPose)
		{
			const FString Binding = MakeUnityAnimationBindingKey(Curve);
			const auto* ReferenceCurve = ReferenceClip == &Clip ? &Curve : ReferenceClip->MorphCurves.FindByPredicate([&](const auto& Candidate) { return MakeUnityAnimationBindingKey(Candidate) == Binding; });
			if (ReferenceCurve) { Reference = EvaluateUnityAnimationCurve(*ReferenceCurve, Additive->Time); }
		}
		if (bStatic)
		{
			Keys.Emplace(0, (EvaluateUnityAnimationCurve(Curve, Clip.StartTime) - Reference) * Factor);
			Keys.Emplace(1.0f / Rate, Keys[0].Value);
		}
		else
		{
			const TArray<FUnityAnimationCurveKey> PlayedKeys = MakeUnityPlaybackCurve(Playback, Curve).Keys;
			if (Playback.bLoopPose && Curve.Keys.ContainsByPredicate([](const auto& K) { return !FMath::IsFinite(K.InSlope) || !FMath::IsFinite(K.OutSlope); }))
			{
				OutUnresolvedBindings.AddUnique(TEXT("Loop Pose on a stepped morph curve is applied at its keys only: ") + DescribeUnityAnimationBinding(Curve));
			}
			for (int32 Index = 0; Index < PlayedKeys.Num(); ++Index)
			{
				const auto& Source = PlayedKeys[Index];
				FRichCurveKey Key(Source.Time - Clip.StartTime, (Source.Value - Reference) * Factor);
				Key.InterpMode = !FMath::IsFinite(Source.OutSlope) || (Index + 1 < PlayedKeys.Num() && !FMath::IsFinite(PlayedKeys[Index + 1].InSlope)) ? RCIM_Constant : RCIM_Cubic;
				Key.TangentMode = RCTM_Break;
				Key.ArriveTangent = FMath::IsFinite(Source.InSlope) ? Source.InSlope * Factor : 0;
				Key.LeaveTangent = FMath::IsFinite(Source.OutSlope) ? Source.OutSlope * Factor : 0;
				Key.TangentWeightMode = static_cast<ERichCurveTangentWeightMode>(Source.WeightedMode);
				const double Before = Index > 0 ? Source.Time - PlayedKeys[Index - 1].Time : 0;
				const double After = Index + 1 < PlayedKeys.Num() ? PlayedKeys[Index + 1].Time - Source.Time : 0;
				Key.ArriveTangentWeight = Before * Source.InWeight * FMath::Sqrt(1.0 + FMath::Square(Key.ArriveTangent));
				Key.LeaveTangentWeight = After * Source.OutWeight * FMath::Sqrt(1.0 + FMath::Square(Key.LeaveTangent));
				Keys.Add(Key);
			}
		}
	}
	if (Tracks.IsEmpty() && MorphKeys.IsEmpty()) { return nullptr; }
	// Both .anim Transform keys and HumanPose evaluation use Unity metres. Raw
	// FBX reference translations retain the source file's units; normalize the
	// reference before transporting the animation delta onto the imported bone.
	// Leave the shared source metadata untouched (Prefab mapping also uses it).
	const double SourceUnitsToMeters = Clip.FbxSourceUnitsToMeters > 0 ? Clip.FbxSourceUnitsToMeters : Model.Units / 100.0;
	if (!Tracks.IsEmpty() && (!FMath::IsFinite(SourceUnitsToMeters) || SourceUnitsToMeters <= 0))
	{
		OutUnresolvedBindings.AddUnique(TEXT("Cannot normalize animated bone reference translations without exact FBX units.")); return nullptr;
	}
	if (SourceUnitsToMeters > 0)
	{
		for (auto& Track : Tracks)
		{
			Track.NormalizedSource = MakeUnique<FUnityModelSourceTransformData>(*Track.Source);
			Track.NormalizedSource->UnbakedLocalPosition *= SourceUnitsToMeters;
			Track.NormalizedSource->BakedLocalPosition *= SourceUnitsToMeters;
			Track.Source = Track.NormalizedSource.Get();
		}
	}
	for (int32 Key = 0; Key < (bStatic ? 1 : KeyCount); ++Key)
	{
		if ((Key & 31) == 0 && GWarn && GWarn->ReceivedUserCancel()) { return nullptr; }
		const float Time = bStatic ? Clip.StartTime : static_cast<float>(Playback.ClipTime(Clip.LengthSeconds * (static_cast<double>(Key) / Frames), nullptr, Key == Frames));
		TArray<FTransform> HumanPose;
		if (bHuman && !EvaluateUnityHumanPose(Rig, Clip, Time, HumanPose, OutUnresolvedBindings))
		{
			OutUnresolvedBindings.AddUnique(FString::Printf(TEXT("Humanoid evaluation failed at time %.9g."), Time)); return nullptr;
		}
		for (auto& Track : Tracks)
		{
			const FTransform UnityPose = Track.HumanNode != INDEX_NONE ? HumanPose[Track.HumanNode] : SamplePlaybackTransform(Playback, *Track.Curve, Time, SourcePose(Model, *Track.Source));
			FTransform Converted;
			if (!ConvertUnityAnimatedBoneLocalTransform(*Track.Source, *Track.Binding, Model.Settings && Model.Settings->bBakeAxisConversion,
				Track.Source->bIsTopLevel ? 1.0 : Model.Units, UnityPose, Converted))
			{
				OutUnresolvedBindings.AddUnique(TEXT("Invalid FBX transform mapping: ") + Track.Binding->BoneName.ToString()); return nullptr;
			}
			Track.Positions.Add(FVector3f(Converted.GetTranslation())); Track.Rotations.Add(FQuat4f(Converted.GetRotation())); Track.Scales.Add(FVector3f(Converted.GetScale3D()));
		}
	}
	if (bStatic)
	{
		for (auto& Track : Tracks)
		{
			const FVector3f Position = Track.Positions[0], Scale = Track.Scales[0];
			const FQuat4f Rotation = Track.Rotations[0];
			Track.Positions.Add(Position); Track.Rotations.Add(Rotation); Track.Scales.Add(Scale);
		}
	}
	// Unity's additive layer adds the clip's change from its reference pose to the layers below.
	TArray<FTransform> ReferencePoses;
	if (Additive)
	{
		TArray<FTransform> ReferenceHuman;
		if (bHuman && !EvaluateUnityHumanPose(Rig, *ReferenceClip, Additive->Time, ReferenceHuman, OutUnresolvedBindings, false))
		{
			OutUnresolvedBindings.AddUnique(TEXT("Humanoid evaluation of the additive reference pose failed.")); return nullptr;
		}
		for (const auto& Track : Tracks)
		{
			FTransform UnityPose = FTransform::Identity;
			if (Track.HumanNode != INDEX_NONE) { UnityPose = ReferenceHuman[Track.HumanNode]; }
			else
			{
				const FUnityAnimationTransformCurveData* Curve = Additive->bFbxPose ? Clip.FbxAdditiveReferencePose.Find(Track.Curve->Path)
					: ReferenceClip == &Clip ? Track.Curve : ReferenceClip->TransformCurvesByPath.Find(Track.Curve->Path);
				// Bindings that the reference lacks count as position 0, rotation identity and scale 1, as in Unity.
				if (Curve) { UnityPose = SampleTransform(*Curve, Additive->bFbxPose ? 0.0f : Additive->Time, FTransform::Identity); }
				auto HasRotation = [](const FUnityAnimationTransformCurveData* Data, const TCHAR* Prefix)
				{
					return Data && Data->ComponentCurves.Contains(FString(Prefix) + TEXT("x"));
				};
				// Unity instead resets a quaternion-curve rotation that its reference lacks (measured): not an additive change.
				if (HasRotation(Track.Curve, TEXT("m_LocalRotation.")) && !HasRotation(Curve, TEXT("m_LocalRotation.")) && !HasRotation(Curve, TEXT("localEulerAnglesRaw.")))
				{
					OutUnresolvedBindings.AddUnique(TEXT("Unity resets this rotation in an additive layer because the reference pose has no rotation for it; the variant adds the change from the identity instead: ") + Track.Curve->Path);
				}
			}
			FTransform Converted;
			if (!ConvertUnityAnimatedBoneLocalTransform(*Track.Source, *Track.Binding, Model.Settings && Model.Settings->bBakeAxisConversion,
				Track.Source->bIsTopLevel ? 1.0 : Model.Units, UnityPose, Converted))
			{
				OutUnresolvedBindings.AddUnique(TEXT("Invalid FBX transform mapping: ") + Track.Binding->BoneName.ToString()); return nullptr;
			}
			ReferencePoses.Add(Converted);
		}
	}
	bool bExtractRootMotion = false;
	bool bHasRootTrajectory = false, bMotion = false;
	for (const auto& Pair : Clip.HumanoidCurvesByAttribute)
	{
		const bool bMotionCurve = Pair.Key.StartsWith(TEXT("MotionT.")) || Pair.Key.StartsWith(TEXT("MotionQ."));
		bHasRootTrajectory |= bMotionCurve || Pair.Key.StartsWith(TEXT("RootT.")) || Pair.Key.StartsWith(TEXT("RootQ."));
		bMotion |= bMotionCurve;
	}
	// Unity moves the root by saved Motion curves as they are and ignores the clip's Root Transform
	// settings (bake, Based Upon, offsets) for such clips; the pose evaluation does the same.
	const bool bBakeRotation = !bMotion && Clip.bBakeRootRotation, bBakeY = !bMotion && Clip.bBakeRootPositionY, bBakeXZ = !bMotion && Clip.bBakeRootPositionXZ;
	if (bHuman && bHasRootTrajectory && (!bBakeRotation || !bBakeY || !bBakeXZ))
	{
		const auto& Reference = Mesh->GetSkeleton()->GetReferenceSkeleton();
		const auto* ComponentMapping = Context.ModelComponentLocalTransformMappingsByGuid.Find(Model.Guid);
		const FUnityImportedBoneIdentityBinding* RootBinding = nullptr;
		for (const auto& Pair : Model.Identities->BindingsByImportedNodeUid) { if (Pair.Value.BoneName == Reference.GetBoneName(0)) { RootBinding = &Pair.Value; break; } }
		const auto* HipTrack = Tracks.FindByPredicate([&](const auto& Track) { return Track.HumanNode == Rig.Joints[0].Node; });
		const bool bMapping = ComponentMapping && ComponentMapping->Resolution == EUnityLocalTransformMappingResolution::Unique;
		const bool bExtract = RootBinding && HipTrack && HipTrack->Binding != RootBinding && bMapping;
		if (!bExtract)
		{
			OutUnresolvedBindings.AddUnique(TEXT("Root motion needs a distinct imported root and an exact FBX component basis; movement remains in the pose."));
		}
		if (bMapping && HipTrack && (bExtract || Playback.Phase > 0))
		{
			const auto& Mapping = ComponentMapping->Mapping;
			auto ToComponent = [&](const FTransform& Root)
			{
				const FVector P = Root.GetTranslation() * Rig.HumanScale;
				return FTransform((Mapping.RotationBasis * Root.GetRotation() * Mapping.RotationBasis.Inverse()).GetNormalized(),
					(Mapping.PositionFromUnityX * P.X + Mapping.PositionFromUnityY * P.Y + Mapping.PositionFromUnityZ * P.Z) * 100);
			};
			// With a Cycle Offset the sequence crosses a cycle boundary; Unity then continues the root from the
			// end of the completed cycle.
			const FTransform CycleRoot = EvaluateUnityRootTransform(Clip, Clip.StartTime + Clip.LengthSeconds);
			TArray<FTransform> Deltas, Cycles; Deltas.Reserve(KeyCount); Cycles.Reserve(KeyCount);
			for (int32 Key = 0; Key < KeyCount; ++Key)
			{
				int32 Cycle = 0;
				const double Time = bStatic ? Clip.StartTime : Playback.ClipTime(Clip.LengthSeconds * static_cast<double>(Key) / Frames, &Cycle, Key == Frames);
				FTransform Completed = FTransform::Identity;
				for (int32 Index = 0; Index < Cycle; ++Index) { Completed = Completed * CycleRoot; }
				Deltas.Add(ToComponent(EvaluateUnityRootTransform(Clip, static_cast<float>(Time)) * Completed)); Cycles.Add(ToComponent(Completed));
			}
			// Unity's root starts at the playback start, which a Cycle Offset moves away from the clip start.
			const FTransform StartInverse = Deltas[0].Inverse();
			for (int32 Key = 0; Key < KeyCount; ++Key) { Deltas[Key] = Deltas[Key] * StartInverse; Cycles[Key] = Cycles[Key] * StartInverse; }
			auto FindTrack = [&](FName Name) { return Tracks.FindByPredicate([&](const auto& T) { return T.Binding->BoneName == Name; }); };
			auto SampleTrack = [&](const FAnimationTrack* Track, int32 Bone, int32 Key)
			{
				return Track ? FTransform(FQuat(Track->Rotations[Key]), FVector(Track->Positions[Key]), FVector(Track->Scales[Key])) : Reference.GetRefBonePose()[Bone];
			};
			if (!bExtract)
			{
				// The movement stays in the pose. Continue it across the wrap inside the sequence from the
				// playback start, as Unity's root does; the pose still returns at the end of the sequence.
				auto* Hips = FindTrack(HipTrack->Binding->BoneName);
				const int32 HipBone = Reference.FindBoneIndex(Hips->Binding->BoneName);
				if (HipBone == INDEX_NONE) { OutUnresolvedBindings.AddUnique(TEXT("Missing exact Hips bone for the Cycle Offset.")); return nullptr; }
				for (int32 Key = 0; Key < KeyCount; ++Key)
				{
					FTransform Parent = FTransform::Identity;
					for (int32 Bone = Reference.GetParentIndex(HipBone); Bone != INDEX_NONE; Bone = Reference.GetParentIndex(Bone)) { Parent = Parent * SampleTrack(FindTrack(Reference.GetBoneName(Bone)), Bone, Key); }
					const FTransform Local = (SampleTrack(Hips, HipBone, Key) * Parent * Cycles[Key]).GetRelativeTransform(Parent);
					Hips->Positions[Key] = FVector3f(Local.GetTranslation()); Hips->Rotations[Key] = FQuat4f(Local.GetRotation()); Hips->Scales[Key] = FVector3f(Local.GetScale3D());
				}
				Hips->bRootCompensation = true;
			}
			else
			{
				TArray<FTransform> OldRoots, NewRoots;
				for (int32 Key = 0; Key < KeyCount; ++Key) { const FTransform Old = SampleTrack(FindTrack(RootBinding->BoneName), 0, Key); OldRoots.Add(Old); NewRoots.Add(Old * Deltas[Key]); }
				// Only the Hips carries the body motion that moves to the root, so only the Hips is compensated:
				// disabling extraction keeps the body's component pose. Unity moves every other root child
				// (props, unauthored branches) with the root transform, so they keep their root-relative pose.
				auto* Hips = FindTrack(HipTrack->Binding->BoneName);
				const int32 HipBone = Reference.FindBoneIndex(Hips->Binding->BoneName);
				if (HipBone <= 0) { OutUnresolvedBindings.AddUnique(TEXT("Missing exact Hips bone during native root extraction.")); return nullptr; }
				TArray<int32> HipAncestors; // Below the root, nearest first.
				for (int32 Bone = Reference.GetParentIndex(HipBone); Bone > 0; Bone = Reference.GetParentIndex(Bone)) { HipAncestors.Add(Bone); }
				Hips->bRootCompensation = true;
				for (int32 Key = 0; Key < KeyCount; ++Key)
				{
					FTransform Parent = FTransform::Identity;
					for (int32 Bone : HipAncestors) { Parent = Parent * SampleTrack(FindTrack(Reference.GetBoneName(Bone)), Bone, Key); }
					const FTransform Local = (SampleTrack(Hips, HipBone, Key) * Parent * OldRoots[Key] * Cycles[Key]).GetRelativeTransform(Parent * NewRoots[Key]);
					Hips->Positions[Key] = FVector3f(Local.GetTranslation()); Hips->Rotations[Key] = FQuat4f(Local.GetRotation()); Hips->Scales[Key] = FVector3f(Local.GetScale3D());
				}
				if (Additive)
				{
					// Additive deltas are taken relative to the Root Transform; the reference body is too.
					auto ReferenceTrack = [&](int32 Bone)
					{
						const int32 Index = Tracks.IndexOfByPredicate([&](const auto& T) { return T.Binding->BoneName == Reference.GetBoneName(Bone); });
						return ReferencePoses.IsValidIndex(Index) ? ReferencePoses[Index] : Reference.GetRefBonePose()[Bone];
					};
					FTransform Parent = FTransform::Identity;
					for (int32 Bone : HipAncestors) { Parent = Parent * ReferenceTrack(Bone); }
					const FTransform OldRoot = ReferenceTrack(0);
					const FTransform NewRoot = OldRoot * ToComponent(EvaluateUnityRootTransform(*ReferenceClip, Additive->Time));
					FTransform& HipReference = ReferencePoses[UE_PTRDIFF_TO_INT32(Hips - Tracks.GetData())];
					HipReference = (HipReference * Parent * OldRoot).GetRelativeTransform(Parent * NewRoot);
				}
				auto* Root = FindTrack(RootBinding->BoneName); if (!Root) { Root = &Tracks.AddDefaulted_GetRef(); Root->Binding = RootBinding; }
				Root->bRootCompensation = true; Root->Positions.Reset(); Root->Rotations.Reset(); Root->Scales.Reset();
				// An additive layer variant keeps the root in place: Unity adds the Body change relative to the Root Transform.
				for (const auto& Pose : Additive ? OldRoots : NewRoots) { Root->Positions.Add(FVector3f(Pose.GetTranslation())); Root->Rotations.Add(FQuat4f(Pose.GetRotation())); Root->Scales.Add(FVector3f(Pose.GetScale3D())); }
				bExtractRootMotion = !Additive;
			}
		}
	}
	if (Additive)
	{
		// The Layer Compose node adds (layer pose - Skeleton reference pose): write the reference pose composed with the
		// Unity delta. Translation and scale differences add; rotation is the reference inverse times the clip, applied
		// on the right, as in Unity.
		const auto& RefSkeleton = Mesh->GetSkeleton()->GetReferenceSkeleton();
		for (int32 Index = 0; Index < Tracks.Num(); ++Index)
		{
			auto& Track = Tracks[Index];
			const int32 Bone = RefSkeleton.FindBoneIndex(Track.Binding->BoneName);
			if (Bone == INDEX_NONE) { continue; }
			const FTransform& Base = RefSkeleton.GetRefBonePose()[Bone];
			uint8 Channels = ReferencePoses.IsValidIndex(Index) ? 7 : 0;
			if (Track.Curve && Channels)
			{
				Channels = 0;
				for (const auto& Component : Track.Curve->ComponentCurves)
				{
					if (Component.Key.StartsWith(TEXT("m_LocalPosition."))) { Channels |= 1; }
					if (Component.Key.StartsWith(TEXT("m_LocalRotation.")) || Component.Key.StartsWith(TEXT("localEulerAnglesRaw."))) { Channels |= 2; }
					if (Component.Key.StartsWith(TEXT("m_LocalScale."))) { Channels |= 4; }
				}
			}
			const FTransform ReferencePose = ReferencePoses.IsValidIndex(Index) ? ReferencePoses[Index] : Base;
			FQuat4f Previous = FQuat4f::Identity;
			for (int32 Key = 0; Key < Track.Positions.Num(); ++Key)
			{
				const FVector Translation = (Channels & 1) ? Base.GetTranslation() + FVector(Track.Positions[Key]) - ReferencePose.GetTranslation() : Base.GetTranslation();
				FQuat4f Rotation((Channels & 2) ? (Base.GetRotation() * (ReferencePose.GetRotation().Inverse() * FQuat(Track.Rotations[Key]))).GetNormalized() : Base.GetRotation());
				if (Key > 0 && (Rotation | Previous) < 0) { Rotation = Rotation * -1.0f; }
				Previous = Rotation;
				const FVector Scale = (Channels & 4) ? Base.GetScale3D() + FVector(Track.Scales[Key]) - ReferencePose.GetScale3D() : Base.GetScale3D();
				Track.Positions[Key] = FVector3f(Translation); Track.Rotations[Key] = Rotation; Track.Scales[Key] = FVector3f(Scale);
			}
		}
	}
	TStrongObjectPtr<UAnimSequence> Sequence(CreateLilToonUnityAnimationSequence(GetTransientPackage(), NAME_None, RF_Transient));
	auto* ImportData = CastChecked<UlilToonUnityAnimationImportData>(Sequence->GetAssetUserDataOfClass(UlilToonUnityAnimationImportData::StaticClass()));
	ImportData->SourceGuid = Clip.Source ? Clip.Source->UnityGuid : FString();
	ImportData->SourceFileId = Clip.FileId;
	ImportData->SourcePath = Clip.Source ? Clip.Source->UnityPath : FString();
	ImportData->SourceStartTime = Clip.StartTime; ImportData->SourceDuration = Clip.LengthSeconds;
	ImportData->bConstantPose = bStatic;
	if (Clip.LengthSeconds <= 0) { ImportData->ConversionNotes.Add(TEXT("Zero-length source uses one frame at the source FPS, or 30 FPS when unspecified.")); }
	if (Clip.DenseCurveCount > 0)
	{
		ImportData->ConversionNotes.Add(FString::Printf(TEXT("%d curves use Unity's dense representation (Use High Quality Curve off): samples every 1/%g s, linear in between."), Clip.DenseCurveCount, Clip.SampleRate));
	}
	if (bHuman && bHumanCurves) { ClassifyUnityControllerIK(Context, Clip, OutUnresolvedBindings, ImportData->ConversionNotes); }
	ImportData->bSourceLoopPose = SourceClip.bLoopBlend; ImportData->SourceCycleOffset = SourceClip.CycleOffset; ImportData->bSourceMirror = SourceClip.bMirror;
	ImportData->bAdditiveLayerVariant = Additive != nullptr; ImportData->bStateMirrorVariant = bStateMirror;
	if (Additive)
	{
		ImportData->ConversionNotes.Add(Additive->bFbxPose ? TEXT("Additive layer variant: the clip minus the FBX take at the Additive Reference Pose frame, on the Skeleton reference pose.")
			: Additive->Clip ? FString::Printf(TEXT("Additive layer variant: the clip minus %s at %g s, on the Skeleton reference pose."), *Additive->Clip->Name, Additive->Time)
			: FString::Printf(TEXT("Additive layer variant: the clip minus its own pose at %g s, on the Skeleton reference pose."), Additive->Time));
		if (bHuman && bHumanCurves) { ImportData->ConversionNotes.Add(TEXT("Unity adds Humanoid muscles; the variant adds bone rotation deltas, which differ where muscles combine.")); }
	}
	ImportData->bSourceHasAdditiveReferencePose = SourceClip.bHasAdditiveReferencePose; ImportData->SourceAdditiveReferenceTime = SourceClip.AdditiveReferencePoseTime;
	ImportData->SourceAdditiveReferenceGuid = SourceClip.AdditiveReferencePoseClip.Guid; ImportData->SourceAdditiveReferenceFileId = SourceClip.AdditiveReferencePoseClip.FileId;
	if (Playback.Phase > 0) { ImportData->ConversionNotes.Add(FString::Printf(TEXT("Clip Cycle Offset %g starts the sequence at that phase; Controller state and BlendTree offsets add to it, as in Unity."), SourceClip.CycleOffset)); }
	if (Playback.bLoopPose) { ImportData->ConversionNotes.Add(TEXT("Loop Pose is baked: the start/stop difference is spread over the cycle (Body relative to the Root Transform); the root trajectory is unchanged.")); }
	if (!Clip.bLoopTime && (SourceClip.bLoopBlend || SourceClip.CycleOffset != 0)) { ImportData->ConversionNotes.Add(TEXT("Loop Pose and Cycle Offset have no effect without Loop Time, as in Unity.")); }
	if (bStateMirror)
	{
		ImportData->ConversionNotes.Add(SourceClip.bMirror ? TEXT("State Mirror variant: the state Mirror undoes the clip's own Mirror, so the Humanoid pose and root motion are not mirrored.")
			: TEXT("State Mirror variant: the Humanoid pose and root motion are mirrored like the clip Mirror; Generic curves, auxiliary bones and morphs are not mirrored, as in Unity."));
		ImportData->ConversionNotes.Add(TEXT("The Controller plays this variant half a cycle later than the clip, as Unity plays a mirrored state."));
	}
	else if (MirroredClip) { ImportData->ConversionNotes.Add(TEXT("Clip Mirror is baked into the Humanoid pose and root motion; Generic curves, auxiliary bones and morphs are not mirrored, as in Unity.")); }
	else if (SourceClip.bMirror) { ImportData->ConversionNotes.Add(TEXT("Mirror has no effect on a clip without Humanoid curves, as in Unity.")); }
	ImportData->ConversionNotes.Append(Notes);
	Sequence->SetSkeleton(Mesh->GetSkeleton()); Sequence->SetPreviewMesh(Mesh);
	{
		// Keep verification precision after cooking, independently of project-wide
		// compression defaults. These settings are exports inside this sequence.
		auto* BoneSettings = NewObject<UAnimBoneCompressionSettings>(Sequence.Get(), TEXT("UnityBoneCompression"));
		auto* BoneCodec = NewObject<UAnimBoneCompressionCodec_ACL>(BoneSettings, TEXT("UnityBoneCodec"));
		BoneCodec->ErrorThreshold = 0.00001f;
		BoneCodec->KeyframeStrippingProportion.Default = 0;
		BoneCodec->KeyframeStrippingThreshold.Default = 0;
		BoneSettings->Codecs = {BoneCodec}; Sequence->BoneCompressionSettings = BoneSettings;
		auto* CurveSettings = NewObject<UAnimCurveCompressionSettings>(Sequence.Get(), TEXT("UnityCurveCompression"));
		auto* CurveCodec = NewObject<UAnimCurveCompressionCodec_CompressedRichCurve>(CurveSettings, TEXT("UnityCurveCodec"));
		CurveCodec->MaxCurveError = 0; CurveSettings->Codec = CurveCodec; Sequence->CurveCompressionSettings = CurveSettings;
	}
	Sequence->bLoop = Clip.bLoopTime;
	Sequence->bEnableRootMotion = bExtractRootMotion;
	Sequence->RootMotionRootLock = ERootMotionRootLock::AnimFirstFrame;
	// The root track keeps the reference scale (e.g. 100 for FBX centimetre roots); the normalized root
	// motion scale would multiply the extracted translation by it.
	if (bExtractRootMotion) { Sequence->bUseNormalizedRootMotionScale = false; }
	if (bExtractRootMotion) { ImportData->ConversionNotes.Add(TEXT("Body/saved Motion trajectory is extracted into the standard root track; UE Movement Components consume root motion. Hips compensation preserves the unextracted body pose; other root children move with the root, as in Unity.")); }
	Sequence->Interpolation = !StepTimes.IsEmpty() && !bContinuousBoneCurve ? EAnimInterpolationType::Step : EAnimInterpolationType::Linear;
	Sequence->SetRetargetSourceAsset(Mesh); Sequence->UpdateRetargetSourceAssetData();
	IAnimationDataController& Controller = Sequence->GetController(); Controller.InitializeModel();
	bool bWritten = true;
	{
		IAnimationDataController::FScopedBracket Bracket(Controller, NSLOCTEXT("lilToonUE", "UnityClipAssets", "Convert Unity AnimationClip"), false);
		Controller.SetFrameRate(FrameRate, false); Controller.SetNumberOfFrames(FFrameNumber(Frames), false);
		// UE extracts root motion only when the root is the first bone track, so write tracks in skeleton order.
		const auto& RefSkeleton = Mesh->GetSkeleton()->GetReferenceSkeleton();
		TArray<const FAnimationTrack*> Ordered;
		for (const auto& Track : Tracks) { Ordered.Add(&Track); }
		Algo::StableSortBy(Ordered, [&](const FAnimationTrack* Track) { return RefSkeleton.FindBoneIndex(Track->Binding->BoneName); });
		for (const FAnimationTrack* TrackPtr : Ordered)
		{
			const auto& Track = *TrackPtr;
			bWritten &= Controller.AddBoneCurve(Track.Binding->BoneName, false);
			bWritten &= Controller.SetBoneTrackKeys(Track.Binding->BoneName, Track.Positions, Track.Rotations, Track.Scales, false);
		}
		for (const auto& Pair : MorphKeys)
		{
			const FAnimationCurveIdentifier Id(Pair.Key, ERawCurveTrackTypes::RCT_Float);
			bWritten &= Controller.AddCurve(Id, AACF_DefaultCurve, false); bWritten &= Controller.SetCurveKeys(Id, Pair.Value, false);
			bWritten &= Controller.SetCurveAttributes(Id, MorphAttributes.FindChecked(Pair.Key), false);
			Mesh->GetSkeleton()->AccumulateCurveMetaData(Pair.Key, false, true);
		}
		Controller.NotifyPopulated();
	}
	if (!bWritten) { OutUnresolvedBindings.AddUnique(TEXT("UE rejected one or more animation tracks or curves.")); return nullptr; }
	const FString SubPath = Clip.Source ? MakeUnitySourceSubPath(Context, *Clip.Source, TEXT("Animations")) : TEXT("Animations");
	const FString PackageName = MakeLongPackagePath(Context.DestinationRoot, SubPath, TEXT("A_"), Clip.Name + (bStateMirror ? TEXT("_StateMirror") : TEXT("")) + (Additive ? TEXT("_Additive") : TEXT("")));
	UPackage* Package = CreatePackage(*PackageName);
	Sequence->Rename(*GetPackageObjectName(PackageName), Package, REN_DontCreateRedirectors);
	Sequence->ClearFlags(RF_Transient); Sequence->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
	Context.TrackCreatedAsset(Sequence.Get());
	UAnimationAsset* Result = Sequence.Get();
	// Additive layer and state Mirror variants are registered by the caller as variants of the clip's motion, not as other clips.
	const bool bVariant = Additive || bStateMirror;
	if (Clip.Source && !bVariant) { Context.AnimationSequencesByGuid.FindOrAdd(Clip.Source->UnityGuid).AddUnique(Sequence.Get()); }
	// Closing the bracket started compression; the key has no object path, so the rename keeps it.
	// PostEditChange would discard and restart it. The caller registers the asset.
	Package->MarkPackageDirty();
	if (Clip.Source)
	{
		if (!bVariant) { Context.ImportedAssetsByGuid.Add(Clip.Source->UnityGuid + TEXT(":AnimationClip:") + LexToString(Clip.FileId) + TEXT(":") + Mesh->GetSkeleton()->GetPathName(), Result); }
		AddGeneratedAsset(Context, Additive ? TEXT("UnityAdditiveLayerSequence") : bStateMirror ? TEXT("UnityStateMirrorSequence") : TEXT("UnityAnimationSequence"), Clip.Source->UnityGuid, Clip.Source->UnityPath, Result);
		AddGuidMapping(Context, Clip.Source->UnityGuid, Clip.Source->UnityPath, Clip.Source->AssetHash, Result);
	}
	TArray<int32> WrittenBones; TMap<int32, uint8> WrittenBoneChannels;
	for (const auto& Track : Tracks)
	{
		const int32 Bone = Mesh->GetSkeleton()->GetReferenceSkeleton().FindBoneIndex(Track.Binding->BoneName);
		if (Bone != INDEX_NONE && Track.bControllerWrite)
		{
			WrittenBones.AddUnique(Bone); uint8 Channels = Track.HumanNode != INDEX_NONE || Track.bRootCompensation ? 7 : 0;
			if (Track.Curve) for (const auto& Component : Track.Curve->ComponentCurves)
			{
				if (Component.Key.StartsWith(TEXT("m_LocalPosition."))) { Channels |= 1; }
				if (Component.Key.StartsWith(TEXT("m_LocalRotation.")) || Component.Key.StartsWith(TEXT("localEulerAnglesRaw."))) { Channels |= 2; }
				if (Component.Key.StartsWith(TEXT("m_LocalScale."))) { Channels |= 4; }
			}
			WrittenBoneChannels.FindOrAdd(Bone) |= Channels;
		}
	}
	TArray<FName> WrittenMorphs; MorphKeys.GetKeys(WrittenMorphs);
	for (const auto& Pair : WrittenBoneChannels) { ImportData->BoneChannels.Add(Mesh->GetSkeleton()->GetReferenceSkeleton().GetBoneName(Pair.Key), Pair.Value); }
	ImportData->MorphCurves = WrittenMorphs;
	for (const auto& Curve : Clip.MorphCurves) { ImportData->Bindings.Add(DescribeUnityAnimationBinding(Curve)); }
	for (const auto& Pair : Clip.TransformCurvesByPath) { for (const auto& Curve : Pair.Value.ComponentCurves) { ImportData->Bindings.Add(DescribeUnityAnimationBinding(Curve.Value)); } }
	ImportData->ConversionNotes.Append(OutUnresolvedBindings);
	if (!bVariant) { RegisterUnityAnimatorMotion(Context, SourceClip, Mesh->GetSkeleton(), Result, nullptr, OutUnresolvedBindings, WrittenBones, WrittenMorphs, WrittenBoneChannels); }
	return Result;
}
}

bool IsUnityAnimationHumanoidIgnored(const FlilToonUnityPackageImportContext& Context, const FUnityAnimationClipData& Clip, const USkeletalMesh* Target)
{
	if (!Target || Clip.HumanoidCurvesByAttribute.IsEmpty() || Clip.FbxSourceUnitsToMeters > 0) { return false; }
	FString Avatars;
	const EUnityClipAvatar Avatar = ResolveClipAvatar(Context, ResolveModel(Context, Target, Clip), Clip, Avatars);
	return Avatar == EUnityClipAvatar::None || Avatar == EUnityClipAvatar::Generic;
}

UAnimationAsset* CreateUnityAnimationAsset(FlilToonUnityPackageImportContext& Context, const FUnityAnimationClipData& Clip,
	USkeletalMesh* PreviewMesh, int32& OutUnresolvedMorphCount, TArray<FString>& OutUnresolvedBindings)
{
	return BuildUnityAnimationAsset(Context, Clip, PreviewMesh, OutUnresolvedMorphCount, OutUnresolvedBindings, nullptr);
}

UAnimSequence* CreateUnityStateMirrorAnimation(FlilToonUnityPackageImportContext& Context, const FUnityAnimationClipData& Clip,
	USkeletalMesh* PreviewMesh, TArray<FString>& OutUnresolvedBindings)
{
	int32 UnresolvedMorphCount = 0;
	return Cast<UAnimSequence>(BuildUnityAnimationAsset(Context, Clip, PreviewMesh, UnresolvedMorphCount, OutUnresolvedBindings, nullptr, true));
}

UAnimSequence* CreateUnityAdditiveLayerAnimation(FlilToonUnityPackageImportContext& Context, const FUnityAnimationClipData& Clip,
	USkeletalMesh* PreviewMesh, TArray<FString>& OutUnresolvedBindings, bool bStateMirror)
{
	// Unity subtracts the clip start unless an Additive Reference Pose names a clip; then that clip's raw curves
	// at the reference time, which may lie outside its interval. FBX clips name a frame of their take.
	FUnityAdditiveReference Additive;
	Additive.Time = Clip.StartTime;
	if (Clip.bHasAdditiveReferencePose && !Clip.FbxAdditiveReferencePose.IsEmpty()) { Additive.bFbxPose = true; }
	else if (Clip.bHasAdditiveReferencePose && Clip.AdditiveReferencePoseClip.IsValid())
	{
		const FUnityObjectRefLite& Ref = Clip.AdditiveReferencePoseClip;
		const auto* Reference = Context.UnityAnimationClips.FindByPredicate([&](const FUnityAnimationClipData& Candidate)
		{
			return Candidate.Source && Candidate.Source->UnityGuid.Equals(Ref.Guid, ESearchCase::IgnoreCase) && Candidate.FileId == Ref.FileId;
		});
		// A missing reference is not replaced by a guess (Unity itself would fall back to the clip start).
		if (!Reference) { OutUnresolvedBindings.AddUnique(FString::Printf(TEXT("Unresolved additive reference pose clip: %s:%lld"), *Ref.Guid, Ref.FileId)); return nullptr; }
		if (Reference->bHasUnsupportedSerializedData) { OutUnresolvedBindings.AddUnique(TEXT("The additive reference pose clip contains unsupported serialized animation data: ") + Reference->Name); }
		Additive.Clip = Reference == &Clip ? nullptr : Reference;
		Additive.Time = Clip.AdditiveReferencePoseTime;
	}
	int32 UnresolvedMorphCount = 0;
	return Cast<UAnimSequence>(BuildUnityAnimationAsset(Context, Clip, PreviewMesh, UnresolvedMorphCount, OutUnresolvedBindings, &Additive, bStateMirror));
}
