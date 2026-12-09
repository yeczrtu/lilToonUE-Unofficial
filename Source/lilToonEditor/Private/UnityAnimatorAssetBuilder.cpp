#include "UnityAnimatorAssetBuilder.h"
#include "UnityAnimatorImportData.h"
#include "lilToonUnityAnimationImportData.h"
#include "UnityAnimatorParser.h"
#include "UnityAnimatorGraphBuilder.h"
#include "UnityAnimatorPropertyCurves.h"
#include "UnityAnimationReferenceResolver.h"
#include "UnityAnimationCurves.h"
#include "UnityAnimationSequenceBuilder.h"
#include "UnityHumanMuscleSchema.h"
#include "UnityPackageImportContext.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackageImporterLog.h"
#include "UnityPackagePathResolver.h"
#include "lilToonUnityAnimInstance.h"
#include "lilToonUnityPackageImportData.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#include "Animation/BlendSpace1D.h"
#include "Animation/MirrorDataTable.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Factories/AnimBlueprintFactory.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Serialization/MemoryWriter.h"
#include "Misc/SecureHash.h"
#include "Editor.h"

namespace
{
int32 HumanMaskPart(int32 Human)
{
	if (Human >= 24 && Human <= 38) { return 7; }
	if (Human >= 39 && Human <= 53) { return 8; }
	switch (Human)
	{
	case 0: case 7: case 8: case 54: return 1;
	case 9: case 10: case 21: case 22: case 23: return 2;
	case 1: case 3: case 5: case 19: return 3;
	case 2: case 4: case 6: case 20: return 4;
	case 11: case 13: case 15: case 17: return 5;
	case 12: case 14: case 16: case 18: return 6;
	default: return INDEX_NONE;
	}
}

void BuildBoneBindings(FlilToonUnityPackageImportContext& Context, UlilToonUnityController& Controller, FUnityNativeAnimatorBuildData& Data)
{
	Data.Bones.SetNum(Controller.Skeleton->GetReferenceSkeleton().GetNum());
	for (const auto& IdentityPair : Context.ImportedBoneIdentityMapsBySkeletalMesh)
	{
		if (!IdentityPair.Key || IdentityPair.Key->GetSkeleton() != Controller.Skeleton || !IdentityPair.Value.bGraphResolved) { continue; }
		const auto& Identity = IdentityPair.Value;
		const auto* Sources = Context.ModelSourceTransformsByGuid.Find(Identity.SourceGuid);
		if (!Sources) { continue; }
		const auto Paths = Context.AnimationReferenceResolver->ResolveControllerBonePaths(Controller.Source, Identity.SourceGuid);
		for (const auto& Source : *Sources)
		{
			const auto* Binding = Identity.BindingsByImportedNodeUid.Find(Source.Value.ImportedJointUid);
			const auto* RelativePaths = Paths.Find(Source.Key);
			if (!Binding || !RelativePaths) { continue; }
			const int32 SkeletonIndex = Controller.Skeleton->GetReferenceSkeleton().FindBoneIndex(Binding->BoneName);
			if (!Data.Bones.IsValidIndex(SkeletonIndex)) { continue; }
			for (const auto& Path : *RelativePaths) { Data.Bones[SkeletonIndex].AnimatorPaths.AddUnique(Path); }
		}
		const auto* Settings = Context.ModelImportSettingsByGuid.Find(Identity.SourceGuid);
		if (!Settings || Settings->AnimationType != 3) { continue; }
		TSet<FString> AvatarSources; AvatarSources.Add(Identity.SourceGuid);
		while (Settings && Settings->AvatarSetup == 2)
		{
			const FString Guid = Settings->SourceAvatar.Guid.ToLower();
			if (!Settings->SourceAvatar.IsValid() || AvatarSources.Contains(Guid)) { Settings = nullptr; break; }
			AvatarSources.Add(Guid); Settings = Context.ModelImportSettingsByGuid.Find(Guid);
		}
		const auto* Joints = Context.ModelHumanoidSourceJointsByGuid.Find(Identity.SourceGuid);
		if (!Settings || !Joints)
		{
			Controller.Unresolved.AddUnique(TEXT("Avatar assignments unavailable for mask compilation: ") + Identity.SourceGuid); continue;
		}
		for (int32 Human = 0; Human < UE::lilToon::UnityHuman::BoneCount; ++Human)
		{
			const auto* SourceName = Settings->HumanBoneNames.Find(UE::lilToon::UnityHuman::BoneNames[Human]); if (!SourceName) { continue; }
			const FUnityHumanoidSourceJoint* Joint = nullptr; int32 Count = 0;
			for (const auto& Candidate : *Joints) { if (Candidate.Name.Equals(*SourceName, ESearchCase::CaseSensitive)) { Joint = &Candidate; ++Count; } }
			if (Count != 1)
			{
				Controller.Unresolved.AddUnique(TEXT("Ambiguous or missing Avatar bone for mask compilation: ") + *SourceName); continue;
			}
			const auto* Binding = Identity.BindingsByImportedNodeUid.Find(Joint->ImportedJointUid); if (!Binding) { continue; }
			const int32 SkeletonIndex = Controller.Skeleton->GetReferenceSkeleton().FindBoneIndex(Binding->BoneName);
			if (Data.Bones.IsValidIndex(SkeletonIndex)) { Data.Bones[SkeletonIndex].HumanoidPart = HumanMaskPart(Human); }
			if (Data.Bones.IsValidIndex(SkeletonIndex)) { Data.Bones[SkeletonIndex].HumanBone = Human; }
		}
	}
	const bool bHuman = Data.Bones.ContainsByPredicate([](const auto& B) { return B.HumanBone != INDEX_NONE; });
	if (bHuman)
	{
		for (int32 Bone = 0; Bone < Data.Bones.Num(); ++Bone)
		{
			if (Data.Bones[Bone].HumanoidPart != INDEX_NONE) { continue; }
			const int32 Parent = Controller.Skeleton->GetReferenceSkeleton().GetParentIndex(Bone);
			Data.Bones[Bone].HumanoidPart = Parent == INDEX_NONE ? 0 : Data.Bones[Parent].HumanoidPart;
		}
	}
}

EAxis::Type ResolveMirrorAxis(const FlilToonUnityPackageImportContext& Context, const USkeleton* Skeleton)
{
	EAxis::Type Result = EAxis::None;
	for (const auto& Pair : Context.ImportedBoneIdentityMapsBySkeletalMesh)
	{
		if (!Pair.Key || Pair.Key->GetSkeleton() != Skeleton) { continue; }
		const auto* Mapping = Context.ModelComponentLocalTransformMappingsByGuid.Find(Pair.Value.SourceGuid);
		if (!Mapping || Mapping->Resolution != EUnityLocalTransformMappingResolution::Unique) { return EAxis::None; }
		const FVector Axis = Mapping->Mapping.PositionFromUnityX.GetAbs();
		const EAxis::Type Candidate = Axis.Equals(FVector(1,0,0), 1e-6) ? EAxis::X : Axis.Equals(FVector(0,1,0), 1e-6) ? EAxis::Y : Axis.Equals(FVector(0,0,1), 1e-6) ? EAxis::Z : EAxis::None;
		if (Candidate == EAxis::None || (Result != EAxis::None && Result != Candidate)) { return EAxis::None; }
		Result = Candidate;
	}
	return Result;
}

void Publish(FlilToonUnityPackageImportContext& Context, UObject* Object, const FString& Role, const FUnityPackageFileEntry& Source)
{
	FAssetRegistryModule::AssetCreated(Object); Object->MarkPackageDirty();
	AddGeneratedAsset(Context, Role, Source.UnityGuid, Source.UnityPath, Object);
	AddGuidMapping(Context, Source.UnityGuid, Source.UnityPath, Source.AssetHash, Object);
}
UAnimBlueprint* MakeBlueprint(FlilToonUnityPackageImportContext& Context, const FString& SubPath, const FString& Name, USkeleton* Skeleton)
{
	const FString Package = MakeLongPackagePath(Context.DestinationRoot, SubPath, TEXT("ABP_"), Name);
	TStrongObjectPtr<UAnimBlueprintFactory> Factory(NewObject<UAnimBlueprintFactory>()); Factory->ParentClass = UlilToonUnityAnimInstance::StaticClass(); Factory->TargetSkeleton = Skeleton;
	auto* Blueprint = Cast<UAnimBlueprint>(Factory->FactoryCreateNew(UAnimBlueprint::StaticClass(), CreatePackage(*Package), *GetPackageObjectName(Package), RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
	if (Blueprint) { Context.TrackCreatedAsset(Blueprint); } return Blueprint;
}
FString TreeCacheKey(const FUnityNativeAnimatorBuildData& Data, const FlilToonUnityBlendTree& Tree, USkeleton* Skeleton)
{
	TArray<uint8> Bytes; FMemoryWriter Writer(Bytes); auto Copy = Tree; FlilToonUnityBlendTree::StaticStruct()->SerializeBin(Writer, &Copy);
	for (const auto& Child : Tree.Children) { if (const auto* M = Data.Motions.FindByPredicate([&](const auto& Motion) { return Motion.Source == Child.Motion; })) { FString Path = GetPathNameSafe(M->Sequence); Writer << Path; } }
	FSHAHash Hash; FSHA1::HashBuffer(Bytes.GetData(), Bytes.Num(), Hash.Hash); return Tree.Source.Key() + TEXT("|") + Skeleton->GetPathName() + TEXT("|") + Hash.ToString();
}

bool BuildNativeMirrorTable(FlilToonUnityPackageImportContext& Context, FUnityNativeAnimatorBuildData& Data,
	const FUnityPackageFileEntry& Entry, USkeleton* Skeleton, TArray<FString>& Diagnostics)
{
	const FString MirrorPackage = MakeLongPackagePath(Context.DestinationRoot, MakeUnitySourceSubPath(Context, Entry, TEXT("Animations")), TEXT("DT_"), Entry.UnityGuid + TEXT("_Mirror"));
	Data.MirrorTable = NewObject<UMirrorDataTable>(CreatePackage(*MirrorPackage), *GetPackageObjectName(MirrorPackage), RF_Public | RF_Standalone | RF_Transactional); Context.TrackCreatedAsset(Data.MirrorTable);
	Data.MirrorTable->RowStruct = FMirrorTableRow::StaticStruct(); Data.MirrorTable->Skeleton = Skeleton; Data.MirrorTable->MirrorAxis = ResolveMirrorAxis(Context, Skeleton);
	if (Data.MirrorTable->MirrorAxis == EAxis::None) { Diagnostics.Add(TEXT("No unique FBX component basis for native mirroring.")); return false; }
	const auto& Reference = Skeleton->GetReferenceSkeleton();
	const int32 NumBones = Reference.GetNum();
	TArray<FTransform> ComponentPose; ComponentPose.SetNum(NumBones);
	TArray<int32> Partners; Partners.Init(INDEX_NONE, NumBones);
	const int32 Axis = static_cast<int32>(Data.MirrorTable->MirrorAxis.GetValue()) - 1;
	constexpr double PositionTolerance = 0.01; // 0.1 mm in UE component space.
	auto Reflected = [Axis](FVector Position) { Position[Axis] *= -1; return Position; };
	for (int32 Bone = 0; Bone < NumBones; ++Bone)
	{
		const int32 Parent = Reference.GetParentIndex(Bone);
		ComponentPose[Bone] = Parent == INDEX_NONE ? Reference.GetRefBonePose()[Bone] : Reference.GetRefBonePose()[Bone] * ComponentPose[Parent];
		const int32 Human = Data.Bones[Bone].HumanBone;
		if (Human == INDEX_NONE) { continue; }
		FString Name = UE::lilToon::UnityHuman::BoneNames[Human];
		if (Name.StartsWith(TEXT("Left"))) { Name = TEXT("Right") + Name.Mid(4); }
		else if (Name.StartsWith(TEXT("Right"))) { Name = TEXT("Left") + Name.Mid(5); }
		for (int32 Other = 0; Other < NumBones; ++Other)
		{
			if (Data.Bones[Other].HumanBone != INDEX_NONE && Name == UE::lilToon::UnityHuman::BoneNames[Data.Bones[Other].HumanBone]) { Partners[Bone] = Other; break; }
		}
		if (Partners[Bone] == INDEX_NONE) { Diagnostics.AddUnique(TEXT("Missing Avatar counterpart for native mirroring: ") + Name); }
	}
	// Avatar assignments cover neither clothes nor auxiliary bones. Pair these
	// from the imported reference geometry and already resolved parent pairs.
	// Never reflect an off-centre bone onto itself: that moves it to the other
	// side without exchanging its skin weights, deforming the reference mesh.
	auto Candidates = [&](int32 Bone)
	{
		TArray<int32> Result;
		const int32 Parent = Reference.GetParentIndex(Bone);
		if (Parent != INDEX_NONE && Partners[Parent] == INDEX_NONE) { return Result; }
		const int32 OtherParent = Parent == INDEX_NONE ? INDEX_NONE : Partners[Parent];
		for (int32 Other = 0; Other < NumBones; ++Other)
		{
			if (Partners[Other] == INDEX_NONE && Reference.GetParentIndex(Other) == OtherParent &&
				ComponentPose[Other].GetTranslation().Equals(Reflected(ComponentPose[Bone].GetTranslation()), PositionTolerance)) { Result.Add(Other); }
		}
		return Result;
	};
	bool bChanged = true;
	while (bChanged)
	{
		bChanged = false;
		for (int32 Bone = 0; Bone < NumBones; ++Bone)
		{
			if (Partners[Bone] != INDEX_NONE) { continue; }
			const auto Matches = Candidates(Bone);
			if (Matches.Num() != 1) { continue; }
			const int32 Other = Matches[0]; const auto Reverse = Candidates(Other);
			if (Reverse.Num() != 1 || Reverse[0] != Bone) { continue; }
			Partners[Bone] = Other; Partners[Other] = Bone; bChanged = true;
		}
	}
	for (int32 Bone = 0; Bone < NumBones; ++Bone)
	{
		if (Partners[Bone] == INDEX_NONE)
		{
			Diagnostics.AddUnique(TEXT("No unique reference-pose mirror counterpart; local pose is retained under its mirrored parent: ") + Reference.GetBoneName(Bone).ToString()); continue;
		}
		const FName Name = Reference.GetBoneName(Bone);
		FMirrorTableRow Row(Name, Reference.GetBoneName(Partners[Bone]), EMirrorRowType::Bone, true); Data.MirrorTable->AddRow(Name, Row);
	}
	Data.MirrorTable->PostEditChange(); Publish(Context, Data.MirrorTable, TEXT("UnityMirrorTable"), Entry);

	return true;
}

// Clips that additive layers play, through nested machines, BlendTrees and synchronized-layer overrides.
TSet<FString> CollectAdditiveLayerMotions(const FlilToonAnimatorDefinition& Definition)
{
	TSet<FString> Result, Visited, Machines;
	TFunction<void(const FlilToonAnimatorObjectRef&)> AddMotion = [&](const FlilToonAnimatorObjectRef& Ref)
	{
		if (!Ref.IsValid() || Visited.Contains(Ref.Key())) { return; }
		Visited.Add(Ref.Key());
		if (const auto* Tree = Definition.Trees.FindByPredicate([&](const auto& T) { return T.Source == Ref; })) { for (const auto& Child : Tree->Children) { AddMotion(Child.Motion); } }
		else { Result.Add(Ref.Key()); }
	};
	for (int32 LayerIndex = 0; LayerIndex < Definition.Layers.Num(); ++LayerIndex)
	{
		const auto& Layer = Definition.Layers[LayerIndex];
		if (!Layer.bAdditive) { continue; }
		int32 Source = LayerIndex; TSet<int32> Chain;
		while (Definition.Layers.IsValidIndex(Source) && Definition.Layers[Source].SyncedLayerIndex != INDEX_NONE && !Chain.Contains(Source)) { Chain.Add(Source); Source = Definition.Layers[Source].SyncedLayerIndex; }
		if (!Definition.Layers.IsValidIndex(Source)) { continue; }
		Machines.Reset();
		TFunction<void(const FlilToonAnimatorObjectRef&)> Walk = [&](const FlilToonAnimatorObjectRef& MachineRef)
		{
			const auto* Machine = Definition.Machines.FindByPredicate([&](const auto& M) { return M.Source == MachineRef; });
			if (!Machine || Machines.Contains(MachineRef.Key())) { return; }
			Machines.Add(MachineRef.Key());
			for (const auto& Child : Machine->States)
			{
				const auto* State = Definition.States.FindByPredicate([&](const auto& S) { return S.Source == Child.Object; });
				if (!State) { continue; }
				auto Motion = State->Motion;
				for (const auto& Override : Layer.SyncedMotions) { if (Override.Original == State->Source || Override.Original == State->Motion) { Motion = Override.Replacement; break; } }
				AddMotion(Motion);
			}
			for (const auto& Child : Machine->Machines) { Walk(Child.Object); }
		};
		Walk(Definition.Layers[Source].Machine);
	}
	return Result;
}

// Additive layers play a variant per clip holding the clip's change from its Unity reference pose.
// Blocks the Controller, without substituting anything, when a reference clip or a variant cannot be built.
void PrepareAdditiveLayerMotions(FlilToonUnityPackageImportContext& Context, FUnityNativeAnimatorBuildData& Data, USkeleton* Skeleton,
	TFunctionRef<void(const FString&)> Block, TArray<FString>& OutUnresolved)
{
	auto Report = [&](const FlilToonUnityControllerMotion& Variant)
	{
		for (const auto& Reason : Variant.Unresolved) { OutUnresolved.AddUnique(Variant.Source.Key() + TEXT(": ") + Reason); }
	};
	auto FindClip = [&](const FString& Guid, int64 FileId)
	{
		return Context.UnityAnimationClips.FindByPredicate([&](const FUnityAnimationClipData& C) { return C.Source && C.Source->UnityGuid.Equals(Guid, ESearchCase::IgnoreCase) && C.FileId == FileId; });
	};
	const TSet<FString> Keys = CollectAdditiveLayerMotions(Data.Definition);
	for (const auto& Motion : Data.Motions)
	{
		if (!Keys.Contains(Motion.Source.Key())) { continue; }
		// A clip that writes no bone or morph has no pose to subtract from; the layer plays it as it is. Such a clip
		// may still carry a sequence for its Controller timing and properties (shared from an earlier Controller).
		if (!Motion.Sequence || (Motion.WrittenBones.IsEmpty() && Motion.WrittenMorphs.IsEmpty()))
		{
			if (Motion.Properties.ContainsByPredicate([](const auto& Track) { return !Track.Curve.Keys.IsEmpty() && Track.ObjectValues.IsEmpty(); }))
			{
				OutUnresolved.AddUnique(Motion.Source.Key() + TEXT(": Additive layer clip without a pose keeps the absolute values of its numeric properties instead of Unity's change from the reference pose."));
			}
			continue;
		}
		auto& Cached = Context.AnimatorImportData->AdditiveMotions.FindOrAdd(Motion.Source.Key());
		if (const auto* Existing = Cached.FindByPredicate([&](const auto& M) { return M.Skeleton == Skeleton; })) { Data.AdditiveMotions.Add(Existing->Motion); Report(Existing->Motion); continue; }
		const FUnityAnimationClipData* Clip = FindClip(Motion.Source.Guid, Motion.Source.FileId);
		USkeletalMesh* Mesh = Motion.Sequence->GetPreviewMesh();
		if (!Clip || !Mesh) { Block(TEXT("Additive layer motion has no source clip or preview mesh: ") + Motion.Source.Key()); continue; }
		TArray<FString> Unresolved;
		UAnimSequence* Sequence = CreateUnityAdditiveLayerAnimation(Context, *Clip, Mesh, Unresolved);
		if (!Sequence)
		{
			for (const auto& Reason : Unresolved) { Block(Motion.Source.Key() + TEXT(": ") + Reason); }
			if (Unresolved.IsEmpty()) { Block(TEXT("Additive layer motion could not be converted: ") + Motion.Source.Key()); }
			continue;
		}
		FAssetRegistryModule::AssetCreated(Sequence);
		FlilToonUnityControllerMotion Variant = Motion;
		Variant.Sequence = Sequence; Variant.Name = Motion.Name + TEXT("_Additive");
		for (const auto& Reason : Unresolved) { Variant.Unresolved.AddUnique(Reason); }
		// Numeric properties add their change from the reference too; a property the reference lacks counts as 0.
		const FUnityAnimationClipData* Reference = Clip;
		float ReferenceTime = Clip->StartTime;
		if (Clip->bHasAdditiveReferencePose && Clip->FbxAdditiveReferencePose.IsEmpty() && Clip->AdditiveReferencePoseClip.IsValid())
		{
			Reference = FindClip(Clip->AdditiveReferencePoseClip.Guid, Clip->AdditiveReferencePoseClip.FileId);
			ReferenceTime = Clip->AdditiveReferencePoseTime;
		}
		for (auto& Track : Variant.Properties)
		{
			if (Track.Curve.Keys.IsEmpty() || !Track.ObjectValues.IsEmpty()) { continue; }
			if (Track.Binding.Kind == ElilToonUnityStateWriteKind::LocalTransform) { Variant.Unresolved.AddUnique(TEXT("Additive non-bone Transform keeps its absolute value: ") + Track.Binding.Path); continue; }
			const auto* Curve = Reference ? Reference->PropertyCurves.FindByPredicate([&](const FUnityAnimationMorphCurveData& C)
			{
				return C.Path == Track.Binding.Path && C.ClassId == Track.Binding.ClassId && C.Attribute == Track.Binding.Property && C.Script.Guid == Track.Binding.ScriptGuid && C.Script.FileId == Track.Binding.ScriptFileId;
			}) : nullptr;
			const float Value = Curve ? EvaluateUnityAnimationCurve(*Curve, ReferenceTime) : 0.0f;
			for (auto& Key : Track.Curve.Keys) { Key.Value -= Value; }
		}
		Cached.Add({Skeleton, Variant, false});
		Data.AdditiveMotions.Add(Variant);
		Report(Variant);
	}
}

// Clips that mirrored states (Mirror or Mirror parameter) play, through nested machines, BlendTrees and
// synchronized-layer overrides; those of additive layers separately.
void CollectStateMirrorMotions(const FlilToonAnimatorDefinition& Definition, TSet<FString>& OutMotions, TSet<FString>& OutAdditiveMotions)
{
	TSet<FString> Visited[2], Machines;
	for (int32 LayerIndex = 0; LayerIndex < Definition.Layers.Num(); ++LayerIndex)
	{
		const auto& Layer = Definition.Layers[LayerIndex];
		TSet<FString>& Result = Layer.bAdditive ? OutAdditiveMotions : OutMotions;
		TSet<FString>& Seen = Visited[Layer.bAdditive ? 1 : 0];
		TFunction<void(const FlilToonAnimatorObjectRef&)> AddMotion = [&](const FlilToonAnimatorObjectRef& Ref)
		{
			if (!Ref.IsValid() || Seen.Contains(Ref.Key())) { return; }
			Seen.Add(Ref.Key());
			if (const auto* Tree = Definition.Trees.FindByPredicate([&](const auto& T) { return T.Source == Ref; })) { for (const auto& Child : Tree->Children) { AddMotion(Child.Motion); } }
			else { Result.Add(Ref.Key()); }
		};
		int32 Source = LayerIndex; TSet<int32> Chain;
		while (Definition.Layers.IsValidIndex(Source) && Definition.Layers[Source].SyncedLayerIndex != INDEX_NONE && !Chain.Contains(Source)) { Chain.Add(Source); Source = Definition.Layers[Source].SyncedLayerIndex; }
		if (!Definition.Layers.IsValidIndex(Source)) { continue; }
		Machines.Reset();
		TFunction<void(const FlilToonAnimatorObjectRef&)> Walk = [&](const FlilToonAnimatorObjectRef& MachineRef)
		{
			const auto* Machine = Definition.Machines.FindByPredicate([&](const auto& M) { return M.Source == MachineRef; });
			if (!Machine || Machines.Contains(MachineRef.Key())) { return; }
			Machines.Add(MachineRef.Key());
			for (const auto& Child : Machine->States)
			{
				const auto* State = Definition.States.FindByPredicate([&](const auto& S) { return S.Source == Child.Object; });
				if (!State || (!State->bMirror && !State->bMirrorParameter)) { continue; }
				auto Motion = State->Motion;
				for (const auto& Override : Layer.SyncedMotions) { if (Override.Original == State->Source || Override.Original == State->Motion) { Motion = Override.Replacement; break; } }
				AddMotion(Motion);
			}
			for (const auto& Child : Machine->Machines) { Walk(Child.Object); }
		};
		Walk(Definition.Layers[Source].Machine);
	}
}

// Unity plays a mirrored state with the opposite clip Mirror and half a cycle later. Humanoid clips get a variant
// with the opposite Mirror; Unity mirrors nothing else, so other clips play their own sequence. Blocks the Controller,
// without substituting anything, when a variant cannot be built.
void PrepareStateMirrorMotions(FlilToonUnityPackageImportContext& Context, FUnityNativeAnimatorBuildData& Data, USkeleton* Skeleton,
	TFunctionRef<void(const FString&)> Block, TArray<FString>& OutUnresolved)
{
	TSet<FString> Keys, AdditiveKeys;
	CollectStateMirrorMotions(Data.Definition, Keys, AdditiveKeys);
	auto Report = [&](const FlilToonUnityControllerMotion& Variant)
	{
		for (const auto& Reason : Variant.Unresolved) { OutUnresolved.AddUnique(Variant.Source.Key() + TEXT(": ") + Reason); }
	};
	auto Prepare = [&](const TArray<FlilToonUnityControllerMotion>& Motions, const TSet<FString>& Wanted, TMap<FString, TArray<FUnityAnimatorImportedMotion>>& Cache,
		TArray<FlilToonUnityControllerMotion>& Variants, bool bAdditive)
	{
		for (const auto& Motion : Motions)
		{
			if (!Wanted.Contains(Motion.Source.Key())) { continue; }
			// A clip that writes no bone or morph on this Skeleton has nothing to mirror; the state plays it as it is, half
			// a cycle later. Such a clip may still carry a sequence for its Controller timing and properties (shared from an
			// earlier Controller).
			if (!Motion.Sequence || (Motion.WrittenBones.IsEmpty() && Motion.WrittenMorphs.IsEmpty())) { continue; }
			const FUnityAnimationClipData* Clip = Context.UnityAnimationClips.FindByPredicate([&](const FUnityAnimationClipData& C)
			{
				return C.Source && C.Source->UnityGuid.Equals(Motion.Source.Guid, ESearchCase::IgnoreCase) && C.FileId == Motion.Source.FileId;
			});
			if (!Clip) { Block(TEXT("Mirrored state motion has no source clip: ") + Motion.Source.Key()); continue; }
			if (Clip->HumanoidCurvesByAttribute.IsEmpty()) { continue; }
			auto& Cached = Cache.FindOrAdd(Motion.Source.Key());
			if (const auto* Existing = Cached.FindByPredicate([&](const auto& M) { return M.Skeleton == Skeleton; })) { Variants.Add(Existing->Motion); Report(Existing->Motion); continue; }
			USkeletalMesh* Mesh = Motion.Sequence->GetPreviewMesh();
			if (!Mesh) { Block(TEXT("Mirrored state motion has no preview mesh: ") + Motion.Source.Key()); continue; }
			TArray<FString> Unresolved;
			UAnimSequence* Sequence = bAdditive ? CreateUnityAdditiveLayerAnimation(Context, *Clip, Mesh, Unresolved, true) : CreateUnityStateMirrorAnimation(Context, *Clip, Mesh, Unresolved);
			if (!Sequence)
			{
				for (const auto& Reason : Unresolved) { Block(Motion.Source.Key() + TEXT(": ") + Reason); }
				if (Unresolved.IsEmpty()) { Block(TEXT("Mirrored state motion could not be converted: ") + Motion.Source.Key()); }
				continue;
			}
			FAssetRegistryModule::AssetCreated(Sequence);
			FlilToonUnityControllerMotion Variant = Motion;
			Variant.Sequence = Sequence; Variant.Name = Motion.Name + TEXT("_StateMirror");
			for (const auto& Reason : Unresolved) { Variant.Unresolved.AddUnique(Reason); }
			// The variant writes the bones of its own tracks: a mirrored one-hand clip writes the other hand.
			const auto* Info = Cast<UlilToonUnityAnimationImportData>(Sequence->GetAssetUserDataOfClass(UlilToonUnityAnimationImportData::StaticClass()));
			if (!Info || !Sequence->GetSkeleton()) { Block(TEXT("Mirrored state motion has no bone footprint: ") + Motion.Source.Key()); continue; }
			Variant.WrittenBones.Reset(); Variant.WrittenBoneChannels.Reset();
			for (const auto& Pair : Info->BoneChannels)
			{
				const int32 Bone = Sequence->GetSkeleton()->GetReferenceSkeleton().FindBoneIndex(Pair.Key);
				if (Bone != INDEX_NONE) { Variant.WrittenBones.AddUnique(Bone); Variant.WrittenBoneChannels.Add(Bone, Pair.Value); }
			}
			Variant.WrittenMorphs = Info->MorphCurves;
			Cached.Add({Skeleton, Variant, false});
			Variants.Add(Variant);
			Report(Variant);
		}
	};
	Prepare(Data.Motions, Keys, Context.AnimatorImportData->MirrorMotions, Data.MirrorMotions, false);
	Prepare(Data.AdditiveMotions, AdditiveKeys, Context.AnimatorImportData->AdditiveMirrorMotions, Data.AdditiveMirrorMotions, true);
}

bool BuildAvailableUnityBlendSpaces(FlilToonUnityPackageImportContext& Context, FUnityNativeAnimatorBuildData& Data,
	const FUnityPackageFileEntry& ControllerEntry, USkeleton* Skeleton, const TSet<FString>& ReferencedTrees)
{
	for (const auto& Tree : Data.Definition.Trees)
	{
		if (!ReferencedTrees.Contains(Tree.Source.Key()) || Tree.Type == ElilToonUnityBlendType::Direct || Tree.Children.IsEmpty()) { continue; }
		bool bRepresentable = true, bUsableInController = true;
		for (int32 I = 0; I < Tree.Children.Num(); ++I)
		{
			const auto& Child = Tree.Children[I];
			bRepresentable &= FMath::IsFinite(Child.Threshold) && !Child.Position.ContainsNaN() && FMath::IsFinite(Child.TimeScale) && FMath::IsFinite(Child.CycleOffset);
			bUsableInController &= Child.TimeScale > 0 && Child.CycleOffset == 0 && !Child.bMirror;
			bUsableInController &= Data.Motions.ContainsByPredicate([&](const auto& Motion) { return Motion.Source == Child.Motion && Motion.Sequence; });
			for (int32 J = 0; J < I; ++J) { bRepresentable &= Tree.Type == ElilToonUnityBlendType::Simple1D ? Child.Threshold != Tree.Children[J].Threshold : Child.Position != Tree.Children[J].Position; }
		}
		if (!bRepresentable) { continue; }
		const FString CacheKey = TreeCacheKey(Data, Tree, Skeleton);
		if (auto* Cached = Context.AnimatorImportData->BlendSpaces.FindRef(CacheKey).Get())
		{
			const auto* ImportData = Cast<UlilToonUnityBlendSpaceImportData>(Cached->GetAssetUserDataOfClass(UlilToonUnityBlendSpaceImportData::StaticClass()));
			if (bUsableInController && ImportData && ImportData->ConversionNotes.IsEmpty()) { Data.BlendSpaces.Add(Tree.Source.Key(), Cached); }
			continue;
		}
		const auto* Entry = Context.EntriesByGuid.FindRef(Tree.Source.Guid); if (!Entry) { Entry = &ControllerEntry; }
		const FString Package = MakeLongPackagePath(Context.DestinationRoot, MakeUnitySourceSubPath(Context, *Entry, TEXT("Animations")), TEXT("BS_"), Tree.Name);
		auto* Outer = CreatePackage(*Package); const FName Name(*GetPackageObjectName(Package));
		UBlendSpace* Asset = Tree.Type == ElilToonUnityBlendType::Simple1D ? NewObject<UBlendSpace1D>(Outer, Name, RF_Public | RF_Standalone | RF_Transactional) : NewObject<UBlendSpace>(Outer, Name, RF_Public | RF_Standalone | RF_Transactional);
		Context.TrackCreatedAsset(Asset); Asset->SetSkeleton(Skeleton); Asset->MirrorDataTable = Data.MirrorTable; TArray<FString> Diagnostics;
		if (!ConfigureUnityNativeBlendSpace(Asset, Tree, Data.Motions, false, Diagnostics, true)) { return false; }
		if (bUsableInController && Diagnostics.IsEmpty()) { Data.BlendSpaces.Add(Tree.Source.Key(), Asset); }
		auto* ImportData = NewObject<UlilToonUnityBlendSpaceImportData>(Asset); ImportData->SourceTree = Tree; ImportData->ConversionNotes = Diagnostics; Asset->AddAssetUserData(ImportData);
		Context.AnimatorImportData->BlendSpaces.Add(CacheKey, Asset); Publish(Context, Asset, TEXT("UnityBlendSpace"), *Entry);
		if (Context.Report)
		{
			auto& Summary = Context.Report->AnimatorSummaries.AddDefaulted_GetRef(); Summary.UnityGuid = Tree.Source.Guid; Summary.UnityFileId = Tree.Source.FileId; Summary.UnityName = Tree.Name;
			Summary.ConversionKind = TEXT("StandardBlendSpace"); Summary.ConversionResult = Tree.Type == ElilToonUnityBlendType::Simple1D ? TEXT("Supported") : TEXT("UEBehaviorChange");
			Summary.TargetSkeleton = FSoftObjectPath(Skeleton); Summary.GeneratedAssets.Add(FSoftObjectPath(Asset)); Summary.bConversionComplete = true;
			for (const auto& Child : Tree.Children)
			{
				Summary.DependencyClips.AddUnique(Child.Motion.Key());
				if (const auto* Motion = Data.Motions.FindByPredicate([&](const auto& M) { return M.Source == Child.Motion; }))
				{
					for (const auto& Diagnostic : Motion->Unresolved) { Summary.Unresolved.AddUnique(Child.Motion.Key() + TEXT(": ") + Diagnostic); }
				}
			}
			Summary.Unresolved.Append(Diagnostics); Summary.bConversionComplete = Summary.Unresolved.IsEmpty();
			if (!Summary.bConversionComplete) { Summary.ConversionResult = TEXT("Unresolved"); }
			if (Tree.Type != ElilToonUnityBlendType::Simple1D) { Summary.BehaviorChanges.Add(TEXT("2D interpolation uses UE triangulation instead of Unity directional/freeform weights.")); }
		}
	}
	return true;
}
}

bool ImportUnityAnimatorAssets(FlilToonUnityPackageImportContext& Context, FlilToonImportProgress Progress, float WorkBudget)
{
	if (!Context.Options.bImportUnityAnimationClips || !Context.Options.bImportUnityAnimatorGraphs || !Context.UnityAnimatorSources || Context.UnityAnimatorSources->Controllers.IsEmpty())
	{
		return Progress(WorkBudget, NSLOCTEXT("lilToonUE", "SkipAnimatorGraphs", "Skipping Animator graph conversion"));
	}
	if (!Context.AnimatorImportData) { Context.AnimatorImportData = MakeShared<FUnityAnimatorImportData>(); }
	if (!Context.AnimationReferenceResolver) { Context.AnimationReferenceResolver = MakeShared<FUnityAnimationReferenceResolver>(Context); }
	const auto& Inventory = *Context.UnityAnimatorSources;
	for (const auto& Source : Inventory.Controllers)
	{
		if (!Progress(WorkBudget / Inventory.Controllers.Num(), FText::FromString(Source.Name))) { return false; }
		const auto* Entry = Context.EntriesByGuid.FindRef(Source.Source.Guid); if (!Entry) { continue; }
		const auto References = Context.AnimationReferenceResolver->ResolveController(Source.Source.Guid, Source.Source.FileId);
		TArray<USkeleton*> Skeletons;
		for (const auto& Guid : References.ModelGuids) { if (const auto* Meshes = Context.SkeletalMeshesByGuid.Find(Guid)) { for (auto* Mesh : *Meshes) { if (Mesh && Mesh->GetSkeleton()) { Skeletons.AddUnique(Mesh->GetSkeleton()); } } } }
		Skeletons.Sort([](const USkeleton& A, const USkeleton& B) { return A.GetPathName() < B.GetPathName(); });
		if (Skeletons.IsEmpty())
		{
			if (Context.Report) { auto& Summary = Context.Report->AnimatorSummaries.AddDefaulted_GetRef(); Summary.UnityGuid = Source.Source.Guid; Summary.UnityFileId = Source.Source.FileId; Summary.UnityName = Source.Name; Summary.ConversionKind = TEXT("SkippedController"); Summary.ConversionResult = TEXT("Unresolved"); Summary.Unresolved = References.Unresolved; Summary.Unresolved.Add(TEXT("No exact receiving Animator/Skeleton.")); }
			UE_LOG(LoglilToonUnityPackageImporter, Warning, TEXT("AnimBP %s skipped: no exact receiving Animator/Skeleton. See Import Report %s."), *Source.Name, *GetPathNameSafe(Context.Report));
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("UnityAnimatorTarget"), TEXT("No exact receiving Animator/Skeleton: ") + Source.Name, Entry->UnityGuid, Entry->UnityPath); continue;
		}
		for (auto* Skeleton : Skeletons)
		{
			if (!Progress(0, FText::FromString(Source.Name))) { return false; }
			FUnityNativeAnimatorBuildData Data; Data.Definition = Inventory.ResolvedControllers.FindChecked(Source.Source.Key());
			TArray<FString> Unresolved = References.Unresolved; Unresolved.Append(Data.Definition.Unresolved);
			TArray<FString> Blocking;
			TSet<FString> Visited, Active; bool bPlayable = ValidateUnityNativeAnimatorSource(Data.Definition, Blocking);
			Unresolved.Append(Blocking);
			auto Block = [&](const FString& Reason) { bPlayable = false; Blocking.AddUnique(Reason); Unresolved.AddUnique(Reason); };
			TFunction<void(const FlilToonAnimatorObjectRef&)> Gather;
			Gather = [&](const FlilToonAnimatorObjectRef& Ref)
			{
				if (!Ref.IsValid()) { return; }
				if (Active.Contains(Ref.Key())) { Block(TEXT("Cyclic motion dependency: ") + Ref.Key()); return; }
				if (Visited.Contains(Ref.Key())) { return; } Visited.Add(Ref.Key()); Active.Add(Ref.Key());
				if (const auto* Tree = Data.Definition.Trees.FindByPredicate([&](const auto& T) { return T.Source == Ref; })) { for (const auto& Child : Tree->Children) { Gather(Child.Motion); } }
				else
				{
					const auto* Candidates = Context.AnimatorImportData->Motions.Find(Ref.Key());
					const auto* Motion = Candidates ? Candidates->FindByPredicate([&](const auto& M) { return M.Skeleton == Skeleton; }) : nullptr;
					if (!Motion && Candidates) { Motion = Candidates->FindByPredicate([](const auto& M) { return !M.Skeleton; }); }
					if (Motion && !Motion->bUnconvertedPose) { Data.Motions.Add(Motion->Motion); for (const auto& D : Motion->Motion.Unresolved) { Unresolved.AddUnique(Ref.Key() + TEXT(": ") + D); } }
					else { const auto* ClipEntry = Context.EntriesByGuid.FindRef(Ref.Guid); Block(TEXT("Unconverted exact clip dependency: ") + Ref.Key() + (ClipEntry ? TEXT(" (") + ClipEntry->UnityPath + TEXT(")") : TEXT(" (not included in package)"))); }
				}
				Active.Remove(Ref.Key());
			};
			for (const auto& State : Data.Definition.States) { Gather(State.Motion); }
			for (const auto& Layer : Data.Definition.Layers) { for (const auto& Override : Layer.SyncedMotions) { Gather(Override.Replacement); } }
			// A state Mirror plays State Mirror variants; only a BlendTree child Mirror uses UE bone mirroring.
			const bool bNeedsMirror = Data.Definition.Trees.ContainsByPredicate([](const auto& T) { return T.Children.ContainsByPredicate([](const auto& C) { return C.bMirror; }); });
			if (bNeedsMirror && ResolveMirrorAxis(Context, Skeleton) == EAxis::None) { Block(TEXT("No unique FBX component basis for native mirroring.")); }
			// Disabled/failed Controllers still publish standalone trees without
			// constructing playback assets, property clocks, or compiling Blueprints.
			if ((!bPlayable || !Context.Options.bCreateUnityAnimatorBlueprints) && bNeedsMirror && ResolveMirrorAxis(Context, Skeleton) != EAxis::None &&
				Data.Definition.Trees.ContainsByPredicate([&](const auto& Tree) { return Visited.Contains(Tree.Source.Key()) && Tree.Children.ContainsByPredicate([&](const auto& Child) { return Child.bMirror && Data.Motions.ContainsByPredicate([&](const auto& M) { return M.Source == Child.Motion && M.Sequence; }); }); }))
			{
				TStrongObjectPtr<UlilToonUnityController> Bindings(NewObject<UlilToonUnityController>());
				Bindings->Skeleton = Skeleton; BuildBoneBindings(Context, *Bindings, Data);
				if (!BuildNativeMirrorTable(Context, Data, *Entry, Skeleton, Unresolved)) { return false; }
			}
			if ((!bPlayable || !Context.Options.bCreateUnityAnimatorBlueprints) && !BuildAvailableUnityBlendSpaces(Context, Data, *Entry, Skeleton, Visited)) { return false; }
			if (!Context.Options.bCreateUnityAnimatorBlueprints)
			{
				if (Context.Report)
				{
					auto& S = Context.Report->AnimatorSummaries.AddDefaulted_GetRef(); S.UnityGuid = Source.Source.Guid; S.UnityFileId = Source.Source.FileId; S.UnityName = Source.Name;
					S.TargetSkeleton = FSoftObjectPath(Skeleton); S.ConversionKind = TEXT("SkippedController"); S.ConversionResult = TEXT("DisabledByOption");
					S.BehaviorChanges.Add(TEXT("Animator Animation Blueprint generation is disabled in project settings. Standalone animation clips and BlendSpaces are imported independently.")); S.Unresolved = Unresolved;
				}
				continue;
			}
			if (bPlayable) { PrepareAdditiveLayerMotions(Context, Data, Skeleton, Block, Unresolved); }
			if (bPlayable) { PrepareStateMirrorMotions(Context, Data, Skeleton, Block, Unresolved); }
			if (!bPlayable)
			{
				if (Context.Report) { auto& S = Context.Report->AnimatorSummaries.AddDefaulted_GetRef(); S.UnityGuid = Source.Source.Guid; S.UnityFileId = Source.Source.FileId; S.UnityName = Source.Name; S.TargetSkeleton = FSoftObjectPath(Skeleton); S.ConversionKind = TEXT("SkippedController"); S.ConversionResult = TEXT("Unresolved"); S.Unresolved = Unresolved; }
				UE_LOG(LoglilToonUnityPackageImporter, Warning, TEXT("AnimBP %s [%s] skipped: %s (%d blocking issues; see Import Report %s). See Tree entries for editable BlendSpaces."), *Source.Name, *Skeleton->GetName(), Blocking.IsEmpty() ? TEXT("unresolved graph dependency") : *Blocking[0], Blocking.Num(), *GetPathNameSafe(Context.Report));
				AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("UnityAnimatorDependency"), TEXT("Controller skipped because a required graph dependency or setting could not be converted: ") + Source.Name, Entry->UnityGuid, Entry->UnityPath); continue;
			}
			const FString SubPath = MakeUnitySourceSubPath(Context, *Entry, TEXT("Animations"));
			const FString Package = MakeLongPackagePath(Context.DestinationRoot, SubPath, TEXT("DA_"), Source.Name + TEXT("_Controller"));
			auto* Controller = NewObject<UlilToonUnityController>(CreatePackage(*Package), *GetPackageObjectName(Package), RF_Public | RF_Standalone | RF_Transactional);
			Context.TrackCreatedAsset(Controller); Controller->Source = Source.Source; Controller->Skeleton = Skeleton; Controller->TargetPrefabGuids = References.PrefabGuids.Array(); Controller->Unresolved = Unresolved;
			BuildBoneBindings(Context, *Controller, Data);
			if (!BuildUnityAnimatorPropertyCurves(Context, *Controller, Data)) { return false; }
			for (const auto& M : Data.Motions) { for (FName Morph : M.WrittenMorphs) { Controller->ManagedMorphs.AddUnique(Morph); } }
			Controller->BehaviorChanges = {
				TEXT("Pose, curve interpolation, transitions and interruption use native UE evaluation. No Mecanim runtime is installed."),
				TEXT("Write Defaults history is replaced by standard UE pose/curve blending; unauthored TRS channels retain the preceding layer."),
				TEXT("Humanoid blending operates on imported bone rotations, not muscles; known clip conversion precision limits are unchanged."),
				TEXT("Partial rotation coverage removes reference-pose contribution from the native normalized quaternion. Multiple distinct authored rotations mixed with absent tracks are not uniquely recoverable from pose and coverage alone; exact contribution reconstruction is not guaranteed."),
				TEXT("Root motion uses native asset weights and the layer root-bone mask; per-state Write Defaults history does not control root-motion extraction."),
				TEXT("Exit time and normalized transition duration are expressed in UE state elapsed time using the source duration and authored speed. BlendTree duration uses its longest child; parameter-dependent Unity timing differs."),
				TEXT("Any State uses native State Aliases when source priority and timing agree; remaining paths use editable native transitions.")};
			if (Data.Definition.Layers.ContainsByPredicate([](const auto& L) { return L.bAdditive; }))
			{
				Controller->BehaviorChanges.Add(TEXT("Additive layers add each clip's change from its Unity reference pose (clip start or Additive Reference Pose) as Unity composes it; Humanoid changes are bone rotations, not muscles."));
			}
			if (bNeedsMirror)
			{
				if (!BuildNativeMirrorTable(Context, Data, *Entry, Skeleton, Controller->Unresolved)) { return false; }
				Controller->BehaviorChanges.Add(TEXT("A BlendTree child Mirror uses standard UE reference-pose-aware bone mirroring and an editable Mirror Data Table, not Unity's muscle mirror."));
				const bool bMirroredClip = Data.Motions.ContainsByPredicate([](const auto& M)
				{
					const auto* Info = M.Sequence ? Cast<UlilToonUnityAnimationImportData>(M.Sequence->GetAssetUserDataOfClass(UlilToonUnityAnimationImportData::StaticClass())) : nullptr;
					return Info && Info->bSourceMirror;
				});
				if (bMirroredClip) { Controller->BehaviorChanges.Add(TEXT("A clip's own Mirror is baked into its Humanoid sequence; a BlendTree child Mirror over it applies UE bone mirroring instead of undoing Unity's muscle mirror.")); }
			}
			for (const auto& Tree : Data.Definition.Trees)
			{
				if (!Visited.Contains(Tree.Source.Key())) { continue; }
				if (Tree.Type != ElilToonUnityBlendType::Simple1D && Tree.Type != ElilToonUnityBlendType::Direct) { Controller->BehaviorChanges.AddUnique(TEXT("2D interpolation uses UE triangulation instead of Unity directional/freeform weights.")); }
			}
			if (!BuildAvailableUnityBlendSpaces(Context, Data, *Entry, Skeleton, Visited)) { return false; }
			auto* Blueprint = MakeBlueprint(Context, SubPath, Source.Name, Skeleton); TArray<FString> GraphDiagnostics;
			if (!BuildUnityAnimatorGraphs(Blueprint, Controller, Data, GraphDiagnostics))
			{
				for (const auto& D : GraphDiagnostics) { AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Critical, TEXT("UnityAnimatorCompile"), D, Entry->UnityGuid, Entry->UnityPath); } return false;
			}
			auto* Follower = Context.AnimatorImportData->FollowerBlueprints.FindRef(Skeleton->GetPathName()).Get();
			if (!Follower)
			{
				Follower = MakeBlueprint(Context, SubPath, Skeleton->GetName() + TEXT("_CopyPose"), Skeleton);
				if (!BuildUnityAnimatorFollowerGraph(Follower, GraphDiagnostics)) { return false; }
				Context.AnimatorImportData->FollowerBlueprints.Add(Skeleton->GetPathName(), Follower);
				Publish(Context, Follower, TEXT("UnityAnimatorFollower"), *Entry);
			}
			Controller->FollowerAnimationClass = Follower->GeneratedClass;
			Context.AnimatorImportData->Controllers.Add(Controller); Publish(Context, Controller, TEXT("UnityAnimatorController"), *Entry); Publish(Context, Blueprint, TEXT("UnityAnimatorBlueprint"), *Entry);
			if (Context.Report)
			{
				auto& S = Context.Report->AnimatorSummaries.AddDefaulted_GetRef(); S.UnityGuid = Source.Source.Guid; S.UnityFileId = Source.Source.FileId; S.UnityName = Source.Name;
				S.ConversionKind = Source.BaseController.IsValid() ? TEXT("StandardOverrideAnimBP") : TEXT("StandardAnimBP"); S.TargetSkeleton = FSoftObjectPath(Skeleton); S.TargetPrefabGuids = Controller->TargetPrefabGuids;
				S.GraphNodes.Append(Data.SourceNodeMappings);
				S.GeneratedAssets = {FSoftObjectPath(Controller), FSoftObjectPath(Blueprint), FSoftObjectPath(Follower)}; S.Unresolved = Controller->Unresolved; S.BehaviorChanges = Controller->BehaviorChanges;
				for (const auto& State : Controller->States) { S.SourceStates.Add(State.Source.Key()); S.GraphNodes.Add(State.Source.Key() + TEXT(" -> ") + (State.bSelector ? TEXT("Selector/") + State.GraphNodeGuid.ToString() : State.MachineName.ToString() + TEXT("/") + State.StateName.ToString())); }
				for (const auto& Motion : Data.Motions) { S.DependencyClips.Add(Motion.Source.Key()); }
				for (const auto& Tree : Data.Definition.Trees)
				{
					if (!Visited.Contains(Tree.Source.Key())) { continue; }
					const auto* Asset = Data.BlendSpaces.Find(Tree.Source.Key());
					S.GraphNodes.Add(Tree.Source.Key() + TEXT(" -> ") + (Asset ? (*Asset)->GetPathName() : Blueprint->GetPathName() + TEXT(" / ") + Tree.Name + (Tree.Type == ElilToonUnityBlendType::Direct ? TEXT(" [Blend Multi]") : TEXT(" [Blend Space Graph]"))));
				}
				for (const auto& BS : Data.BlendSpaces) { S.GeneratedAssets.Add(FSoftObjectPath(BS.Value)); }
				S.bConversionComplete = S.Unresolved.IsEmpty(); S.ConversionResult = S.Unresolved.IsEmpty() ? TEXT("UEBehaviorChange") : TEXT("Unresolved");
			}
		}
	}
	return true;
}
