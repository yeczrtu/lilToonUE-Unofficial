#include "UnitySecondaryMotionResolver.h"

#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "lilToonUnityPackageImporterPrefabInternal.h"
#include "ReferenceSkeleton.h"
#include "UnityHierarchyState.h"
#include "UnityImportedReferencePose.h"
#include "UnityPrefabParser.h"
#include "UnitySecondaryMotionMapping.h"
#include "UnitySecondaryMotionSchema.h"

using UE::lilToon::UnityPackage::Private::FindBestSkeletalMesh;
using UE::lilToon::UnityPackage::Private::FindUnityGuidMapValue;

namespace
{
using ESeverity = ElilToonUnityPackageDiagnosticSeverity;

/** A Transform resolved to a bone of an imported skeletal mesh. */
struct FBoneBinding
{
	FName Bone;
	USkeletalMesh* Mesh = nullptr;
	FUnityToUnrealLocalTransformMapping Mapping;
	bool IsValid() const { return !Bone.IsNone() && Mesh && Mesh->GetSkeleton(); }
};

struct FHierarchyRegistry;

/**
 * Transform hierarchy of one prefab asset after Prefab composition.
 *
 * Geometry is computed relative to the nearest bone: bone frames, lengths and scales come from
 * the imported reference skeleton, and only the helper GameObjects between a bone and a
 * collider or endpoint need serialized local poses. FBX nodes that are not joints (for example
 * the armature node) carry no local pose in the import metadata, so prefab-root world poses are
 * not required anywhere.
 */
class FAssetHierarchy
{
public:
	FAssetHierarchy(FHierarchyRegistry& InRegistry, FlilToonUnityPackageImportContext& InContext, const FString& InAssetGuid,
		const TArray<USkeletalMesh*>& InPrefabMeshes, const TArray<const FUnityPrefabRendererData*>& Renderers)
		: Registry(InRegistry), Context(InContext), AssetGuid(InAssetGuid), PrefabMeshes(InPrefabMeshes)
	{
		for (const FUnityPrefabObjectAliasData& Alias : Context.PrefabObjectAliases)
		{
			if (Alias.bAmbiguous || Alias.bRemoved || Alias.Kind != EUnityPrefabObjectKind::Transform || !Alias.AssetGuid.Equals(AssetGuid, ESearchCase::IgnoreCase)) { continue; }
			Transforms.Add(Alias.LocalFileId, &Alias);
			TransformsByOwner.Add(UnityHierarchyObjectKey(Alias.AssetGuid, Alias.CanonicalGameObject, Alias.PrefabInstanceIdentity), Alias.LocalFileId);
		}
		for (const TPair<int64, const FUnityPrefabObjectAliasData*>& Pair : Transforms)
		{
			const int64 ParentId = Parent(Pair.Key);
			if (ParentId) { Children.FindOrAdd(ParentId).Add(Pair.Key); }
		}
		for (TPair<int64, TArray<int64>>& Pair : Children) { Pair.Value.Sort(); }
		// Unpacked prefabs keep no FBX identity on their Transforms; the skin of each renderer
		// still names the FBX joints exactly.
		for (const FUnityPrefabRendererData* Renderer : Renderers)
		{
			// Renderers placed from an FBX keep its identity; only unpacked ones need the skin.
			if (Renderer->CanonicalSourceObject.Guid.Equals(Renderer->Mesh.Guid, ESearchCase::IgnoreCase)) { continue; }
			FString Failure;
			for (const FUnitySerializedSkinBoneBinding& Binding : ResolveUnitySerializedSkinBones(Context, *Renderer, Failure, true))
			{
				if (Binding.Source && Binding.Placed && Binding.Placed->AssetGuid.Equals(AssetGuid, ESearchCase::IgnoreCase) && Transforms.Contains(Binding.Placed->LocalFileId))
				{
					SkinSources.FindOrAdd(Binding.Placed->LocalFileId, Binding.Source);
				}
			}
			if (!Failure.IsEmpty()) { SkinFailures.AddUnique(Failure); }
		}
	}

	const FUnityPrefabObjectAliasData* Find(int64 FileId) const
	{
		const FUnityPrefabObjectAliasData* const* Found = Transforms.Find(FileId);
		return Found ? *Found : nullptr;
	}

	int64 Parent(int64 FileId) const
	{
		const FUnityPrefabObjectAliasData* Alias = Find(FileId);
		if (!Alias) { return 0; }
		const int64 ParentId = Alias->PlacementParentTransformFileId ? Alias->PlacementParentTransformFileId : Alias->SerializedParentTransformFileId;
		return Transforms.Contains(ParentId) ? ParentId : 0;
	}

	const TArray<int64>& ChildrenOf(int64 FileId) const
	{
		static const TArray<int64> None;
		const TArray<int64>* Found = Children.Find(FileId);
		return Found ? *Found : None;
	}

	/** Transform of the GameObject that owns Component. */
	int64 OwnerTransform(const FUnityPrefabObjectAliasData& Component) const
	{
		const int64* Found = TransformsByOwner.Find(UnityHierarchyObjectKey(Component.AssetGuid, Component.CanonicalGameObject, Component.PrefabInstanceIdentity));
		return Found ? *Found : 0;
	}

	/** A serialized Transform reference in this asset's namespace; 0 when absent or foreign. */
	int64 Resolve(const FUnityObjectRefLite& Reference) const
	{
		if (Reference.FileId == 0 || !Reference.Guid.Equals(AssetGuid, ESearchCase::IgnoreCase) || !Transforms.Contains(Reference.FileId)) { return 0; }
		return Reference.FileId;
	}

	FString Name(int64 FileId) const
	{
		const FUnityPrefabObjectAliasData* Alias = Find(FileId);
		return Alias && !Alias->Name.IsEmpty() ? Alias->Name : FString::Printf(TEXT("Transform_%lld"), FileId);
	}

	FString Path(int64 FileId) const
	{
		TArray<FString> Names;
		for (int64 Id = FileId; Id && Names.Num() < 512; Id = Parent(Id)) { Names.Insert(Name(Id), 0); }
		return FString::Join(Names, TEXT("/"));
	}

	/** Pose of FileId in Ancestor's local space (Unity units), from serialized local poses. */
	bool RelativeTo(int64 FileId, int64 Ancestor, FMatrix& OutRelative, FString* OutFailure = nullptr) const
	{
		OutRelative = FMatrix::Identity;
		int32 Guard = 0;
		for (int64 Id = FileId; Id != Ancestor; Id = Parent(Id))
		{
			const FUnityPrefabObjectAliasData* Alias = Find(Id);
			FMatrix Local;
			if (!Id || !Alias || ++Guard > 512 || !LocalMatrix(*Alias, Local))
			{
				if (OutFailure) { *OutFailure = Id ? Name(Id) + TEXT(" has no serialized local pose") : TEXT("the Transform is not below the bone"); }
				return false;
			}
			OutRelative = OutRelative * Local;
		}
		return true;
	}

	/** The Transform's bone in the first skeleton that has it (see Bindings). */
	FBoneBinding Bone(int64 FileId)
	{
		const TArray<FBoneBinding>& All = Bindings(FileId);
		return All.IsEmpty() ? FBoneBinding() : All[0];
	}

	/** The Transform's bone in Skeleton; invalid when that skeleton does not have it. */
	FBoneBinding BoneOn(int64 FileId, const USkeleton* Skeleton)
	{
		const FBoneBinding* Found = Bindings(FileId).FindByPredicate([Skeleton](const FBoneBinding& Binding) { return Binding.Mesh->GetSkeleton() == Skeleton; });
		return Found ? *Found : FBoneBinding();
	}

	/**
	 * The Transform's bone in every skeleton that has it, one binding per skeleton, meshes rendered
	 * by this asset first. FBX meshes of one model share a skeleton; each Unity YAML mesh has its
	 * own, holding the bones its renderer skins.
	 */
	const TArray<FBoneBinding>& Bindings(int64 FileId)
	{
		if (const TArray<FBoneBinding>* Cached = BoneBindings.Find(FileId)) { return *Cached; }
		TArray<FBoneBinding> Found;
		auto Add = [&Found](const FBoneBinding& Binding)
		{
			if (Binding.IsValid() && !Found.ContainsByPredicate([&Binding](const FBoneBinding& Other) { return Other.Mesh->GetSkeleton() == Binding.Mesh->GetSkeleton(); }))
			{
				Found.Add(Binding);
			}
		};
		for (const FBoneBinding& Binding : ModelBindings(FileId)) { Add(Binding); }
		for (USkeletalMesh* Mesh : PrefabMeshes)
		{
			const FUnitySerializedMeshBones* MeshBones = Context.SerializedMeshBones.Find(Mesh);
			const FName* Name = MeshBones && MeshBones->SourceGuid.Equals(AssetGuid, ESearchCase::IgnoreCase) ? MeshBones->BoneNames.Find(FileId) : nullptr;
			if (Name && Mesh->GetRefSkeleton().FindBoneIndex(*Name) != INDEX_NONE)
			{
				// YAML mesh bones are the Unity Transforms converted with the importer's fixed axes (Z, X, Y).
				FBoneBinding Binding;
				Binding.Bone = *Name;
				Binding.Mesh = Mesh;
				Binding.Mapping.PositionFromUnityX = FVector(0.0, 1.0, 0.0);
				Binding.Mapping.PositionFromUnityY = FVector(0.0, 0.0, 1.0);
				Binding.Mapping.PositionFromUnityZ = FVector(1.0, 0.0, 0.0);
				Binding.Mapping.bValid = true;
				Add(Binding);
			}
		}
		Found.StableSort([this](const FBoneBinding& A, const FBoneBinding& B) { return PrefabMeshes.Contains(A.Mesh) && !PrefabMeshes.Contains(B.Mesh); });
		return BoneBindings.Add(FileId, MoveTemp(Found));
	}

	/** Bindings through the FBX joint identity, one per skeleton among the candidate meshes. */
	TArray<FBoneBinding> ModelBindings(int64 FileId)
	{
		TArray<FBoneBinding> Result;
		FBoneBinding Binding;
		const FUnityPrefabObjectAliasData* Alias = ModelSource(FileId);
		const TMap<int64, FUnityModelSourceTransformData>* Sources = Alias ? FindUnityGuidMapValue(Context.ModelSourceTransformsByGuid, Alias->CanonicalGuid) : nullptr;
		const FUnityModelSourceTransformData* Source = Sources ? Sources->Find(Alias->CanonicalFileId) : nullptr;
		if (Source && !Source->ImportedJointUid.IsEmpty())
		{
			TArray<USkeletalMesh*> Candidates = PrefabMeshes;
			if (const TArray<USkeletalMesh*>* ModelMeshes = FindUnityGuidMapValue(Context.SkeletalMeshesByGuid, Alias->CanonicalGuid))
			{
				TArray<USkeletalMesh*> Sorted = *ModelMeshes;
				Sorted.Remove(nullptr);
				Sorted.Sort([](const USkeletalMesh& A, const USkeletalMesh& B) { return A.GetPathName() < B.GetPathName(); });
				for (USkeletalMesh* Mesh : Sorted) { Candidates.AddUnique(Mesh); }
			}
			for (USkeletalMesh* Mesh : Candidates)
			{
				const FName Name = ResolveUnityImportedBoneNameBySourceIdentity(Context, Mesh, Alias->CanonicalGuid, *Source);
				if (Name.IsNone() || Mesh->GetRefSkeleton().FindBoneIndex(Name) == INDEX_NONE) { continue; }
				const FUnityModelImportSettings* Settings = FindUnityGuidMapValue(Context.ModelImportSettingsByGuid, Alias->CanonicalGuid);
				const bool bBaked = Settings && Settings->bHasBakeAxisConversion && Settings->bBakeAxisConversion;
				Binding.Mapping = bBaked ? Source->BakedToUnrealLocalMapping : Source->UnbakedToUnrealLocalMapping;
				if (!Binding.Mapping.bValid) { break; }
				Binding.Bone = Name;
				Binding.Mesh = Mesh;
				Result.Add(Binding);
			}
		}
		return Result;
	}

	/**
	 * The FBX model Transform this prefab Transform comes from: its own canonical identity, the
	 * renderer skin of an unpacked prefab, or the same-named child of a resolved parent (joints
	 * that no skin references, such as chain ends).
	 */
	const FUnityPrefabObjectAliasData* ModelSource(int64 FileId)
	{
		if (const FUnityPrefabObjectAliasData* const* Cached = ModelSources.Find(FileId)) { return *Cached; }
		ModelSources.Add(FileId, nullptr);
		const FUnityPrefabObjectAliasData* Alias = Find(FileId);
		const FUnityPrefabObjectAliasData* Result = nullptr;
		const TMap<int64, FUnityModelSourceTransformData>* Own = Alias ? FindUnityGuidMapValue(Context.ModelSourceTransformsByGuid, Alias->CanonicalGuid) : nullptr;
		if (Own && Own->Contains(Alias->CanonicalFileId)) { Result = Alias; }
		else if (const FUnityPrefabObjectAliasData* const* Skin = SkinSources.Find(FileId)) { Result = *Skin; }
		else if (Alias && !Alias->CanonicalGuid.IsEmpty() && !Alias->CanonicalGuid.Equals(AssetGuid, ESearchCase::IgnoreCase))
		{
			// A variant of an unpacked prefab: its Transforms resolve where they were serialized.
			Result = SourceModel(Alias->CanonicalGuid, Alias->CanonicalFileId);
		}
		else if (Alias && Parent(FileId))
		{
			const FUnityPrefabObjectAliasData* ParentSource = ModelSource(Parent(FileId));
			if (ParentSource && ParentSource != Find(Parent(FileId))) { Result = ModelChild(*ParentSource, Alias->Name); }
		}
		ModelSources.Add(FileId, Result);
		return Result;
	}

	const FUnityPrefabObjectAliasData* SourceModel(const FString& SourceAssetGuid, int64 SourceFileId);

	/** Nearest Transform at or above FileId that is a bone. */
	int64 BoneAncestor(int64 FileId)
	{
		for (int64 Id = FileId; Id; Id = Parent(Id))
		{
			if (Bone(Id).IsValid()) { return Id; }
		}
		return 0;
	}

	/** Reference-pose component-space transform of a bound bone (cm). */
	FTransform BoneComponent(const FBoneBinding& Binding)
	{
		if (!Binding.IsValid()) { return FTransform::Identity; }
		TArray<FTransform>* Pose = ComponentPoses.Find(Binding.Mesh);
		if (!Pose)
		{
			const FReferenceSkeleton& Reference = Binding.Mesh->GetRefSkeleton();
			const TArray<FTransform>& Locals = Reference.GetRefBonePose();
			Pose = &ComponentPoses.Add(Binding.Mesh);
			Pose->SetNum(Locals.Num());
			for (int32 Index = 0; Index < Locals.Num(); ++Index)
			{
				const int32 ParentIndex = Reference.GetParentIndex(Index);
				(*Pose)[Index] = ParentIndex == INDEX_NONE ? Locals[Index] : Locals[Index] * (*Pose)[ParentIndex];
			}
		}
		const int32 Index = Binding.Mesh->GetRefSkeleton().FindBoneIndex(Binding.Bone);
		return Pose->IsValidIndex(Index) ? (*Pose)[Index] : FTransform::Identity;
	}

	FTransform BoneComponent(int64 BoneId) { return BoneComponent(Bone(BoneId)); }

	/**
	 * Centimetres per unit of the bone's Unity local space, measured from the skeleton: the UE
	 * distance to a child bone over that child's Unity local position. The UE bone scale cannot
	 * be used directly because FBX imports may fold unit conversion into it (scale 100 armatures).
	 */
	double BoneUnitCm(int64 BoneId)
	{
		if (const double* Cached = UnitCm.Find(BoneId)) { return *Cached; }
		auto Ratio = [this](int64 Parent, int64 Child, double& OutRatio)
		{
			const FBoneBinding ParentBone = Bone(Parent), ChildBone = Bone(Child);
			const FUnityPrefabObjectAliasData* ChildAlias = Find(Child);
			FMatrix Local;
			if (!ParentBone.IsValid() || !ChildBone.IsValid() || ChildBone.Mesh != ParentBone.Mesh || !ChildAlias || !LocalMatrix(*ChildAlias, Local)) { return false; }
			const double Unity = Local.GetOrigin().Size();
			const double Unreal = FVector::Dist(BoneComponent(ChildBone).GetLocation(), BoneComponent(ParentBone).GetLocation());
			if (Unity < UE_KINDA_SMALL_NUMBER || Unreal < UE_KINDA_SMALL_NUMBER) { return false; }
			OutRatio = Unreal / Unity;
			return true;
		};
		double Sum = 0.0, Sample = 0.0;
		int32 Count = 0;
		for (const int64 Child : ChildrenOf(BoneId)) { if (Ratio(BoneId, Child, Sample)) { Sum += Sample; ++Count; } }
		// A leaf shares its parent's units.
		double Result = Count > 0 ? Sum / Count : (Parent(BoneId) && Ratio(Parent(BoneId), BoneId, Sample) ? Sample : 100.0);
		UnitCm.Add(BoneId, Result);
		return Result;
	}

	/** A point in the bone's Unity local space, in the bone's unscaled UE frame (cm). */
	FVector ToBoneLocal(int64 BoneId, const FVector& UnityLocalPoint)
	{
		return MapVector(Bone(BoneId).Mapping, UnityLocalPoint) * BoneUnitCm(BoneId);
	}

	FVector DirectionToBoneLocal(int64 BoneId, const FVector& UnityLocalDirection)
	{
		return MapVector(Bone(BoneId).Mapping, UnityLocalDirection).GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
	}

	/** Largest absolute Unity lossy scale of a Transform (world metres per local unit), through its nearest bone. */
	float LossyScale(int64 FileId)
	{
		const int64 BoneId = BoneAncestor(FileId);
		FMatrix Relative;
		if (BoneId && RelativeTo(FileId, BoneId, Relative))
		{
			return static_cast<float>(BoneUnitCm(BoneId) / 100.0 * Relative.GetScaleVector().GetAbsMax());
		}
		// Helper GameObjects outside the armature: compose from the prefab root.
		return RelativeTo(FileId, 0, Relative) ? static_cast<float>(Relative.GetScaleVector().GetAbsMax()) : 1.f;
	}

private:
	/** The unique child named Name below a Transform of an FBX model's own hierarchy. */
	const FUnityPrefabObjectAliasData* ModelChild(const FUnityPrefabObjectAliasData& ParentSource, const FString& Name)
	{
		const FString Model = ParentSource.AssetGuid.ToLower();
		if (!IndexedModels.Contains(Model))
		{
			IndexedModels.Add(Model);
			for (const FUnityPrefabObjectAliasData& Alias : Context.PrefabObjectAliases)
			{
				if (Alias.Kind != EUnityPrefabObjectKind::Transform || Alias.bAmbiguous || !Alias.AssetGuid.Equals(Model, ESearchCase::IgnoreCase)) { continue; }
				const int64 ParentId = Alias.PlacementParentTransformFileId ? Alias.PlacementParentTransformFileId : Alias.SerializedParentTransformFileId;
				ModelChildren.FindOrAdd(Model + TEXT("|") + LexToString(ParentId)).Add(&Alias);
			}
		}
		const TArray<const FUnityPrefabObjectAliasData*>* Siblings = ModelChildren.Find(Model + TEXT("|") + LexToString(ParentSource.LocalFileId));
		if (!Siblings) { return nullptr; }
		const FUnityPrefabObjectAliasData* Found = nullptr;
		for (const FUnityPrefabObjectAliasData* Child : *Siblings)
		{
			if (Child->Name != Name) { continue; }
			if (Found) { return nullptr; }
			Found = Child;
		}
		return Found;
	}

	static FVector MapVector(const FUnityToUnrealLocalTransformMapping& Mapping, const FVector& Unity)
	{
		return Mapping.PositionFromUnityX * Unity.X + Mapping.PositionFromUnityY * Unity.Y + Mapping.PositionFromUnityZ * Unity.Z;
	}

	static bool LocalMatrix(const FUnityPrefabObjectAliasData& Alias, FMatrix& OutLocal)
	{
		if (!Alias.bHasSourceLocalTransform) { return false; }
		FVector Position = Alias.SourceLocalPosition, Scale = Alias.SourceLocalScale;
		FVector4 Rotation = Alias.SourceLocalRotation;
		const FUnityPrefabTransformOverrideData& Override = Alias.TransformOverride;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			if (Override.LocalPositionMask & (1 << Axis)) { Position[Axis] = Override.LocalPosition[Axis]; }
			if (Override.LocalScaleMask & (1 << Axis)) { Scale[Axis] = Override.LocalScale[Axis]; }
		}
		for (int32 Axis = 0; Axis < 4; ++Axis) { if (Override.LocalRotationMask & (1 << Axis)) { Rotation[Axis] = Override.LocalRotation[Axis]; } }
		const FQuat Quat(Rotation.X, Rotation.Y, Rotation.Z, Rotation.W);
		if (Position.ContainsNaN() || Scale.ContainsNaN() || Quat.ContainsNaN() || Quat.SizeSquared() < UE_SMALL_NUMBER) { return false; }
		OutLocal = FTransform(Quat.GetNormalized(), Position, Scale).ToMatrixWithScale();
		return true;
	}

	FHierarchyRegistry& Registry;
	FlilToonUnityPackageImportContext& Context;
	FString AssetGuid;
	TArray<USkeletalMesh*> PrefabMeshes;
	TMap<int64, const FUnityPrefabObjectAliasData*> Transforms;
	TMap<FString, int64> TransformsByOwner;
	TMap<int64, TArray<int64>> Children;
	TMap<int64, TArray<FBoneBinding>> BoneBindings;
	TMap<int64, double> UnitCm;
	TMap<int64, const FUnityPrefabObjectAliasData*> SkinSources;
public:
	TArray<FString> SkinFailures;
private:
	TMap<int64, const FUnityPrefabObjectAliasData*> ModelSources;
	TMap<FString, TArray<const FUnityPrefabObjectAliasData*>> ModelChildren;
	TSet<FString> IndexedModels;
	TMap<const USkeletalMesh*, TArray<FTransform>> ComponentPoses;
};

/** One hierarchy per asset, shared so that variants can resolve through their source prefabs. */
struct FHierarchyRegistry
{
	FlilToonUnityPackageImportContext& Context;
	const TMap<FString, TArray<USkeletalMesh*>>& MeshesByPrefab;
	const TMap<FString, TArray<const FUnityPrefabRendererData*>>& RenderersByPrefab;
	TMap<FString, TUniquePtr<FAssetHierarchy>> Hierarchies;

	FAssetHierarchy& Get(const FString& Guid)
	{
		const FString Key = Guid.ToLower();
		if (TUniquePtr<FAssetHierarchy>* Found = Hierarchies.Find(Key)) { return **Found; }
		static const TArray<USkeletalMesh*> NoMeshes;
		static const TArray<const FUnityPrefabRendererData*> NoRenderers;
		const TArray<USkeletalMesh*>* Meshes = MeshesByPrefab.Find(Key);
		const TArray<const FUnityPrefabRendererData*>* Renderers = RenderersByPrefab.Find(Key);
		return *Hierarchies.Add(Key, MakeUnique<FAssetHierarchy>(*this, Context, Key, Meshes ? *Meshes : NoMeshes, Renderers ? *Renderers : NoRenderers));
	}
};

const FUnityPrefabObjectAliasData* FAssetHierarchy::SourceModel(const FString& SourceAssetGuid, int64 SourceFileId)
{
	FAssetHierarchy& Source = Registry.Get(SourceAssetGuid);
	return &Source != this && Source.Find(SourceFileId) ? Source.ModelSource(SourceFileId) : nullptr;
}

bool IsChainComponent(EUnitySecondaryMotionComponent Type)
{
	return Type == EUnitySecondaryMotionComponent::PhysBone || Type == EUnitySecondaryMotionComponent::DynamicBone;
}

/**
 * Resolves the components of one prefab or Scene into plans, one per skeleton. Prefabs and Scenes
 * are handled alike, and nothing depends on where the GameObjects sit: chains are bound through
 * the identity of their bones (PlanFor).
 */
class FPrefabResolver
{
public:
	FPrefabResolver(FlilToonUnityPackageImportContext& InContext, const FUnityPackageFileEntry& InEntry, const TArray<USkeletalMesh*>& InMeshes,
		FHierarchyRegistry& InRegistry, TArray<FUnitySecondaryMotionMessage>& InMessages)
		: Context(InContext), Entry(InEntry), Hierarchy(InRegistry.Get(InEntry.UnityGuid)), Meshes(InMeshes), Messages(InMessages)
	{
		for (const FUnityPrefabObjectAliasData& Alias : Context.PrefabObjectAliases)
		{
			if (Alias.SecondaryMotion.bPresent && !Alias.bAmbiguous && !Alias.bRemoved && Alias.AssetGuid.Equals(Entry.UnityGuid, ESearchCase::IgnoreCase))
			{
				Components.Add(Alias.LocalFileId, &Alias);
			}
		}
	}

	void Run(TArray<FUnitySecondaryMotionPlan>& OutPlans)
	{
		TArray<int64> Ids;
		Components.GenerateKeyArray(Ids);
		// Deterministic order: hierarchy path, then fileID.
		Ids.Sort([this](int64 A, int64 B)
		{
			const FString PathA = ComponentPath(*Components[A]), PathB = ComponentPath(*Components[B]);
			return PathA != PathB ? PathA < PathB : A < B;
		});
		for (int64 Id : Ids)
		{
			const FUnityPrefabObjectAliasData& Alias = *Components[Id];
			if (IsChainComponent(Alias.SecondaryMotion.Type)) { ResolveChainComponent(Alias); }
		}
		for (TUniquePtr<FUnitySecondaryMotionPlan>& Plan : PlanStorage)
		{
			if (!Plan->Chains.IsEmpty()) { OutPlans.Add(MoveTemp(*Plan)); }
		}
		// A partial skin match only matters when it left a chain root without a bone.
		if (bAnyRootUnresolved)
		{
			for (const FString& Failure : Hierarchy.SkinFailures)
			{
				Message(ESeverity::Info, TEXT("SecondaryMotionSkinPartial"), TEXT("Part of the unpacked renderer skins could not be matched to FBX joints: ") + Failure);
			}
		}
	}

private:
	void Message(ESeverity Severity, const TCHAR* Code, const FString& Text)
	{
		Messages.Add({Severity, Code, Text, Entry.UnityGuid, Entry.UnityPath});
	}

	FString ComponentPath(const FUnityPrefabObjectAliasData& Alias) const
	{
		const int64 Owner = Hierarchy.OwnerTransform(Alias);
		return Owner ? Hierarchy.Path(Owner) : FString::Printf(TEXT("<component %lld>"), Alias.LocalFileId);
	}

	FString Describe(const FUnityPrefabObjectAliasData& Alias) const
	{
		return FString::Printf(TEXT("%s on %s"), GetUnitySecondaryMotionComponentName(Alias.SecondaryMotion.Type), *ComponentPath(Alias));
	}

	/** A mesh of this source uses Skeleton. */
	bool Renders(const USkeleton* Skeleton) const
	{
		return Meshes.ContainsByPredicate([Skeleton](const USkeletalMesh* Mesh) { return Mesh && Mesh->GetSkeleton() == Skeleton; });
	}

	/**
	 * The plan for Skeleton: one per source and skeleton. Every chain on a skeleton's bones goes to
	 * the same plan, whatever lies between the GameObjects: one model's bones may be held by several
	 * hierarchies merged by bone name at build time (Modular Avatar parts), and copies of one model
	 * share the mesh assets, which carry a single post-process AnimBP anyway.
	 */
	FUnitySecondaryMotionPlan& PlanFor(USkeleton* Skeleton)
	{
		if (FUnitySecondaryMotionPlan* const* Existing = Plans.Find(Skeleton)) { return **Existing; }
		// Stable addresses: chains, sources and colliders keep pointers to their plan.
		FUnitySecondaryMotionPlan& Plan = *PlanStorage.Add_GetRef(MakeUnique<FUnitySecondaryMotionPlan>());
		Plans.Add(Skeleton, &Plan);
		Plan.PrefabGuid = Entry.UnityGuid;
		Plan.PrefabPath = Entry.UnityPath;
		Plan.Skeleton = Skeleton;
		for (USkeletalMesh* Mesh : Meshes) { if (Mesh && Mesh->GetSkeleton() == Skeleton) { Plan.Meshes.AddUnique(Mesh); } }
		return Plan;
	}

	int32 SourceIndex(FUnitySecondaryMotionPlan& Plan, const FUnityPrefabObjectAliasData& Alias)
	{
		TMap<const FUnityPrefabObjectAliasData*, int32>& Indices = SourceIndices.FindOrAdd(&Plan);
		if (const int32* Found = Indices.Find(&Alias)) { return *Found; }
		FlilToonSecondaryMotionSource& Source = Plan.Sources.AddDefaulted_GetRef();
		Source.Kind = ToSecondaryMotionSourceKind(Alias.SecondaryMotion.Type);
		Source.ScriptGuid = Alias.SecondaryMotion.Script.Guid;
		Source.ScriptFileId = Alias.SecondaryMotion.Script.FileId;
		Source.AssetGuid = Alias.AssetGuid;
		Source.ComponentFileId = Alias.LocalFileId;
		Source.ComponentPath = ComponentPath(Alias);
		Alias.SecondaryMotion.Fields.ExportRaw(Source.RawProperties, Source.RawReferences);
		return Indices.Add(&Alias, Plan.Sources.Num() - 1);
	}

	void AddUnsupported(FUnitySecondaryMotionPlan& Plan, int32 Source, const FString& Reason)
	{
		FlilToonSecondaryMotionUnsupported& Item = Plan.Unsupported.AddDefaulted_GetRef();
		Item.SourceIndex = Source;
		Item.Reason = Reason;
	}

	bool IsActive(const FUnityPrefabObjectAliasData& Alias) const
	{
		return Alias.SecondaryMotion.IsEnabled() && (!Alias.bHasResolvedHierarchyActive || Alias.bHierarchyActive);
	}

	TArray<int64> RootTransforms(const FUnityPrefabObjectAliasData& Alias, int64 Owner)
	{
		const FUnitySerializedFieldMap& F = Alias.SecondaryMotion.Fields;
		TArray<int64> Roots;
		switch (Alias.SecondaryMotion.Type)
		{
		case EUnitySecondaryMotionComponent::PhysBone:
			// An unset rootTransform means the component's own Transform.
			Roots.Add(F.GetReference(TEXT("rootTransform")).FileId ? Hierarchy.Resolve(F.GetReference(TEXT("rootTransform"))) : Owner);
			break;
		case EUnitySecondaryMotionComponent::DynamicBone:
			if (F.GetReference(TEXT("m_Root")).FileId) { Roots.Add(Hierarchy.Resolve(F.GetReference(TEXT("m_Root")))); }
			for (const FUnityObjectRefLite& Reference : F.GetReferenceArray(TEXT("m_Roots"))) { if (Reference.FileId) { Roots.AddUnique(Hierarchy.Resolve(Reference)); } }
			break;
		default:
			break;
		}
		return Roots;
	}

	TSet<int64> Exclusions(const FUnityPrefabObjectAliasData& Alias)
	{
		const TCHAR* Field = Alias.SecondaryMotion.Type == EUnitySecondaryMotionComponent::PhysBone ? TEXT("ignoreTransforms")
			: Alias.SecondaryMotion.Type == EUnitySecondaryMotionComponent::DynamicBone ? TEXT("m_Exclusions") : nullptr;
		TSet<int64> Result;
		if (Field) { for (const FUnityObjectRefLite& Reference : Alias.SecondaryMotion.Fields.GetReferenceArray(Field)) { if (const int64 Id = Hierarchy.Resolve(Reference)) { Result.Add(Id); } } }
		return Result;
	}

	void ResolveChainComponent(const FUnityPrefabObjectAliasData& Alias)
	{
		const FUnitySecondaryMotionComponentData& Data = Alias.SecondaryMotion;
		const FString Label = Describe(Alias);
		for (const FString& Problem : Data.Unresolved) { Message(ESeverity::Warning, TEXT("SecondaryMotionOverrideInvalid"), Label + TEXT(": ") + Problem); }
		if (Data.bIdentifiedBySignature) { Message(ESeverity::Info, TEXT("SecondaryMotionIdentifiedBySignature"), Label + TEXT(" was recognized by its field names.")); }
		if (!IsActive(Alias))
		{
			Message(ESeverity::Info, TEXT("SecondaryMotionComponentDisabled"), Label + TEXT(" is disabled or inactive and was skipped."));
			return;
		}
		const int64 Owner = Hierarchy.OwnerTransform(Alias);
		const TSet<int64> Excluded = Exclusions(Alias);
		int32 RootOrdinal = 0;
		for (const int64 Root : RootTransforms(Alias, Owner))
		{
			++RootOrdinal;
			if (Root && Root == Owner && Hierarchy.Bindings(Root).IsEmpty() && Data.Type == EUnitySecondaryMotionComponent::PhysBone)
			{
				// An empty rootTransform on a helper GameObject moves nothing in Unity either.
				Message(ESeverity::Info, TEXT("SecondaryMotionChainEmpty"), Label + TEXT(": rootTransform is empty and its own GameObject is not a bone."));
				continue;
			}
			if (!Root || Hierarchy.Bindings(Root).IsEmpty())
			{
				bAnyRootUnresolved = true;
				Message(ESeverity::Warning, TEXT("SecondaryMotionRootUnresolved"),
					FString::Printf(TEXT("%s: root %s is not an imported skeleton bone; the chain was skipped."), *Label, Root ? *Hierarchy.Path(Root) : TEXT("<missing>")));
				continue;
			}
			// A chain moves its bones in every skeleton that has them and that a mesh of this source
			// uses: Unity YAML meshes each have their own skeleton. When no such mesh has them, the
			// setup is still kept for the first skeleton that does.
			TArray<USkeleton*> Skeletons;
			for (const FBoneBinding& Binding : Hierarchy.Bindings(Root))
			{
				if (Renders(Binding.Mesh->GetSkeleton())) { Skeletons.Add(Binding.Mesh->GetSkeleton()); }
			}
			if (Skeletons.IsEmpty()) { Skeletons.Add(Hierarchy.Bone(Root).Mesh->GetSkeleton()); }
			bool bBuilt = false;
			for (USkeleton* Skeleton : Skeletons)
			{
				FUnitySecondaryMotionPlan& Plan = PlanFor(Skeleton);
				const int32 ChainIndex = BuildChain(Plan, Alias, Root, Excluded, RootOrdinal, Skeletons.Num() == 1);
				if (ChainIndex != INDEX_NONE) { bBuilt = true; }
			}
			if (!bBuilt && Skeletons.Num() > 1)
			{
				Message(ESeverity::Info, TEXT("SecondaryMotionChainEmpty"), FString::Printf(TEXT("%s: root %s has no bones to simulate in any mesh."), *Label, *Hierarchy.Path(Root)));
			}
		}
	}

	int32 BuildChain(FUnitySecondaryMotionPlan& Plan, const FUnityPrefabObjectAliasData& Alias, int64 Root, const TSet<int64>& Excluded, int32 RootOrdinal,
		bool bReportEmpty)
	{
		const FUnitySecondaryMotionComponentData& Data = Alias.SecondaryMotion;
		const FString Label = Describe(Alias);
		USkeleton* Skeleton = Plan.Skeleton;
		TMap<FName, TPair<FName, int64>>& SimulatedBy = SimulatedBones.FindOrAdd(&Plan);
		const FName RootBone = Hierarchy.BoneOn(Root, Skeleton).Bone;
		if (const TPair<FName, int64>* Owner = SimulatedBy.Find(RootBone))
		{
			if (Owner->Value != Root)
			{
				// The same bone on another Transform: another copy of the model, or a part merged by bone name.
				Message(ESeverity::Info, TEXT("SecondaryMotionChainDuplicate"),
					FString::Printf(TEXT("%s: bone %s is already set up by chain %s from another Transform of the same bone (another copy of the model, or a part merged by bone name); the first setup is kept."),
						*Label, *RootBone.ToString(), *Owner->Key.ToString()));
			}
			else
			{
				Message(ESeverity::Warning, TEXT("SecondaryMotionChainOverlap"),
					FString::Printf(TEXT("%s: root %s is already simulated by chain %s; the nested chain was skipped."), *Label, *RootBone.ToString(), *Owner->Key.ToString()));
			}
			++Plan.SkippedComponents;
			return INDEX_NONE;
		}

		const int64 OwnerTransform = Hierarchy.OwnerTransform(Alias);
		FString ChainName = Hierarchy.Name(OwnerTransform ? OwnerTransform : Root);
		if (RootOrdinal > 1 || Data.Type != EUnitySecondaryMotionComponent::PhysBone) { ChainName += TEXT("_") + RootBone.ToString(); }
		const FString BaseName = ChainName;
		for (int32 Suffix = 2; Plan.Chains.ContainsByPredicate([&ChainName](const FlilToonSecondaryMotionChain& C) { return C.Name == FName(*ChainName); }); ++Suffix)
		{
			ChainName = FString::Printf(TEXT("%s_%d"), *BaseName, Suffix);
		}

		// Depth-first walk below the root. Transforms that are not bones of this skeleton end the
		// branch: a chain can only move bones that the mesh has.
		struct FElement { FName Bone; FName Parent; int32 Depth; float LengthCm; FVector TipOffsetCm; bool bTip; int64 Node; };
		TArray<FElement> Elements;
		Elements.Add({RootBone, NAME_None, 0, 0.f, FVector::ZeroVector, false, Root});
		int32 Overlapped = 0, Duplicated = 0;
		// Node is the Transform being visited; BoneNode is the nearest bone at or above it.
		TFunction<bool(int64, int64, FName, int32, float)> Walk = [&](int64 Node, int64 BoneNode, FName BoneName, int32 Depth, float Length)
		{
			const FTransform BonePose = Hierarchy.BoneComponent(Hierarchy.BoneOn(BoneNode, Skeleton));
			bool bFoundBone = false;
			for (const int64 Child : Hierarchy.ChildrenOf(Node))
			{
				if (Excluded.Contains(Child)) { continue; }
				const FBoneBinding Binding = Hierarchy.BoneOn(Child, Skeleton);
				if (!Binding.IsValid())
				{
					// A bone of other skeletons only ends the branch here.
					if (!Hierarchy.Bindings(Child).IsEmpty()) { continue; }
					// Helper GameObjects and non-joint nodes: bones below them still belong to the chain.
					bFoundBone |= Walk(Child, BoneNode, BoneName, Depth, Length);
					continue;
				}
				if (const TPair<FName, int64>* Owner = SimulatedBy.Find(Binding.Bone)) { ++(Owner->Value == Child ? Overlapped : Duplicated); continue; }
				const float ChildLength = Length + static_cast<float>(FVector::Dist(Hierarchy.BoneComponent(Binding).GetLocation(), BonePose.GetLocation()));
				Elements.Add({Binding.Bone, BoneName, Depth + 1, ChildLength, FVector::ZeroVector, false, Child});
				bFoundBone = true;
				Walk(Child, Child, Binding.Bone, Depth + 1, ChildLength);
			}
			FVector TipOffset;
			// A leaf bone, including a childless root, extends to its endpoint so that it can rotate.
			if (Node == BoneNode && !bFoundBone && TipOffsetCm(Data, Node, TipOffset))
			{
				Elements.Add({FName(BoneName.ToString() + TEXT("_tip")), BoneName, Depth + 1, Length + static_cast<float>(TipOffset.Size()), TipOffset, true, 0});
			}
			return bFoundBone;
		};
		Walk(Root, Root, RootBone, 0, 0.f);
		if (Overlapped > 0)
		{
			Message(ESeverity::Warning, TEXT("SecondaryMotionChainOverlap"),
				FString::Printf(TEXT("%s: %d bone(s) already simulated by an earlier chain were left out."), *Label, Overlapped));
		}
		if (Duplicated > 0)
		{
			Message(ESeverity::Info, TEXT("SecondaryMotionChainDuplicate"),
				FString::Printf(TEXT("%s: %d bone(s) are already set up from another Transform of the same bone (another copy of the model, or a part merged by bone name); the first setup is kept."), *Label, Duplicated));
		}
		if (Elements.Num() < 2)
		{
			if (!bReportEmpty) { return INDEX_NONE; }
			if (Duplicated == 0) { Message(ESeverity::Info, TEXT("SecondaryMotionChainEmpty"), FString::Printf(TEXT("%s: root %s has no bones to simulate."), *Label, *RootBone.ToString())); }
			++Plan.SkippedComponents;
			return INDEX_NONE;
		}

		int32 MaxDepth = 0;
		float MaxLength = 0.f;
		for (const FElement& Element : Elements) { MaxDepth = FMath::Max(MaxDepth, Element.Depth); MaxLength = FMath::Max(MaxLength, Element.LengthCm); }
		FlilToonSecondaryMotionChain& Chain = Plan.Chains.AddDefaulted_GetRef();
		const int32 ChainIndex = Plan.Chains.Num() - 1;
		Chain.Name = FName(*ChainName);
		Chain.RootBone = RootBone;
		Chain.SourceIndex = SourceIndex(Plan, Alias);
		for (const int64 Id : Excluded) { if (Hierarchy.BoneOn(Id, Skeleton).IsValid()) { Chain.ExcludedBones.AddUnique(Hierarchy.BoneOn(Id, Skeleton).Bone); } }
		FUnitySecondaryMotionChainShape Shape;
		TMap<FName, float> Lengths;
		for (const FElement& Element : Elements)
		{
			FlilToonSecondaryMotionChainBone& Bone = Chain.Bones.AddDefaulted_GetRef();
			Bone.Bone = Element.Bone;
			Bone.Parent = Element.Parent;
			Bone.NormalizedDepth = MaxDepth > 0 ? static_cast<float>(Element.Depth) / MaxDepth : 0.f;
			Bone.NormalizedLength = MaxLength > UE_SMALL_NUMBER ? Element.LengthCm / MaxLength : Bone.NormalizedDepth;
			Bone.bVirtualTip = Element.bTip;
			Bone.TipOffsetCm = Element.TipOffsetCm;
			Lengths.Add(Element.Bone, Element.LengthCm);
			Shape.SegmentLengthCm.Add(Element.Parent.IsNone() ? 0.f : Element.LengthCm - Lengths.FindRef(Element.Parent));
			if (!Element.bTip && !Element.Parent.IsNone()) { SimulatedBy.Add(Element.Bone, {Chain.Name, Element.Node}); }
		}
		Shape.Bones = Chain.Bones;
		Shape.SourceScale = SourceScale(Alias, Root);
		TArray<FString> Unsupported;
		MapUnitySecondaryMotionParameters(Alias.SecondaryMotion, Shape, Chain.Parameters, Unsupported);
		for (const FString& Reason : Unsupported) { AddUnsupported(Plan, Chain.SourceIndex, Reason); }
		ResolveChainColliders(Plan, Alias, Chain);
		return ChainIndex;
	}

	float SourceScale(const FUnityPrefabObjectAliasData& Alias, int64 Root)
	{
		// PhysBone radii follow the root Transform; DynamicBone radii follow the component.
		const int64 Owner = Hierarchy.OwnerTransform(Alias);
		return Hierarchy.LossyScale(Alias.SecondaryMotion.Type == EUnitySecondaryMotionComponent::PhysBone || !Owner ? Root : Owner);
	}

	/** Endpoint beyond a leaf bone, in the leaf's unscaled UE frame. */
	bool TipOffsetCm(const FUnitySecondaryMotionComponentData& Data, int64 Leaf, FVector& OutOffset)
	{
		const FUnitySerializedFieldMap& F = Data.Fields;
		if (Data.Type == EUnitySecondaryMotionComponent::PhysBone)
		{
			const FVector Endpoint = F.GetVector(TEXT("endpointPosition"));
			if (Endpoint.IsNearlyZero()) { return false; }
			OutOffset = Hierarchy.ToBoneLocal(Leaf, Endpoint);
			return true;
		}
		if (Data.Type == EUnitySecondaryMotionComponent::DynamicBone)
		{
			const float EndLength = F.GetFloat(TEXT("m_EndLength"));
			const int64 Parent = Hierarchy.Parent(Leaf);
			if (EndLength > 0.f && Parent && Hierarchy.Bone(Parent).IsValid())
			{
				const FTransform LeafPose = Hierarchy.BoneComponent(Leaf);
				const FVector Extension = (LeafPose.GetLocation() - Hierarchy.BoneComponent(Parent).GetLocation()) * EndLength;
				OutOffset = LeafPose.GetRotation().UnrotateVector(Extension);
				return true;
			}
			const FVector Offset = F.GetVector(TEXT("m_EndOffset"));
			if (Offset.IsNearlyZero()) { return false; }
			OutOffset = Hierarchy.ToBoneLocal(Leaf, Offset);
			return true;
		}
		return false;
	}

	void ResolveChainColliders(FUnitySecondaryMotionPlan& Plan, const FUnityPrefabObjectAliasData& Alias, FlilToonSecondaryMotionChain& Chain)
	{
		const FUnitySerializedFieldMap& F = Alias.SecondaryMotion.Fields;
		TArray<FUnityObjectRefLite> References;
		switch (Alias.SecondaryMotion.Type)
		{
		case EUnitySecondaryMotionComponent::PhysBone:
			Chain.bAllowCollision = F.GetInt(TEXT("allowCollision"), 1) != 0;
			References = F.GetReferenceArray(TEXT("colliders"));
			break;
		case EUnitySecondaryMotionComponent::DynamicBone:
			References = F.GetReferenceArray(TEXT("m_Colliders"));
			break;
		default:
			break;
		}
		for (const FUnityObjectRefLite& Reference : References)
		{
			if (Reference.FileId == 0) { continue; }
			const FUnityPrefabObjectAliasData* const* Collider = Reference.Guid.Equals(Entry.UnityGuid, ESearchCase::IgnoreCase) ? Components.Find(Reference.FileId) : nullptr;
			if (!Collider)
			{
				Message(ESeverity::Warning, TEXT("SecondaryMotionColliderUnresolved"), Describe(Alias) + TEXT(": a referenced collider was not found in this prefab."));
				continue;
			}
			const FName Id = ColliderId(Plan, **Collider);
			if (Id.IsNone()) { continue; }
			const FlilToonSecondaryMotionCollider* Resolved = Plan.Colliders.FindByPredicate([Id](const FlilToonSecondaryMotionCollider& C) { return C.Id == Id; });
			(Resolved && Resolved->bInside ? Chain.InsideColliders : Chain.Colliders).AddUnique(Id);
		}
	}

	/** Builds (once per plan) the collider for a collider component; None when it cannot be placed. */
	FName ColliderId(FUnitySecondaryMotionPlan& Plan, const FUnityPrefabObjectAliasData& Alias)
	{
		TMap<const FUnityPrefabObjectAliasData*, FName>& Known = ColliderIds.FindOrAdd(&Plan);
		if (const FName* Found = Known.Find(&Alias)) { return *Found; }
		Known.Add(&Alias, NAME_None);
		const FString Label = Describe(Alias);
		if (!IsActive(Alias))
		{
			Message(ESeverity::Info, TEXT("SecondaryMotionComponentDisabled"), Label + TEXT(" is disabled or inactive and was skipped."));
			return NAME_None;
		}
		const FUnitySerializedFieldMap& F = Alias.SecondaryMotion.Fields;
		const EUnitySecondaryMotionComponent Type = Alias.SecondaryMotion.Type;
		int64 Frame = Hierarchy.OwnerTransform(Alias);
		if (Type == EUnitySecondaryMotionComponent::PhysBoneCollider && F.GetReference(TEXT("rootTransform")).FileId)
		{
			Frame = Hierarchy.Resolve(F.GetReference(TEXT("rootTransform")));
		}
		// Attach to the nearest bone; colliders on helper GameObjects fold into it.
		const int64 BoneTransform = Frame ? Hierarchy.BoneAncestor(Frame) : 0;
		FMatrix Relative;
		FString Failure;
		if (!BoneTransform || !Hierarchy.RelativeTo(Frame, BoneTransform, Relative, &Failure))
		{
			Message(ESeverity::Warning, TEXT("SecondaryMotionColliderUnresolved"),
				FString::Printf(TEXT("%s: %s."), *Label, BoneTransform ? *Failure : TEXT("it is not below an imported skeleton bone")));
			return NAME_None;
		}

		// Shape in the frame Transform's local space (Unity units); axis is the capsule axis or plane normal.
		FlilToonSecondaryMotionCollider Collider;
		FVector Center = FVector::ZeroVector, Axis(0.0, 1.0, 0.0);
		const float Scale = Hierarchy.LossyScale(Frame);
		auto AxisVector = [](int64 Direction) { return Direction == 0 ? FVector(1.0, 0.0, 0.0) : Direction == 2 ? FVector(0.0, 0.0, 1.0) : FVector(0.0, 1.0, 0.0); };
		auto SetCapsule = [&](float Radius, float Height)
		{
			Collider.RadiusCm = Radius * 100.f;
			const float Core = FMath::Max(Height - 2.f * Radius, 0.f);
			Collider.Shape = Core > UE_KINDA_SMALL_NUMBER ? ElilToonSecondaryMotionColliderShape::Capsule : ElilToonSecondaryMotionColliderShape::Sphere;
			Collider.LengthCm = Core * 100.f;
		};
		switch (Type)
		{
		case EUnitySecondaryMotionComponent::PhysBoneCollider:
		{
			const FVector4 Q = F.GetQuaternion(TEXT("rotation"));
			Center = F.GetVector(TEXT("position"));
			Axis = FQuat(Q.X, Q.Y, Q.Z, Q.W).GetNormalized().RotateVector(FVector(0.0, 1.0, 0.0));
			const int64 Shape = F.GetInt(TEXT("shapeType"));
			if (Shape == 2) { Collider.Shape = ElilToonSecondaryMotionColliderShape::Plane; }
			else
			{
				const float Radius = F.GetFloat(TEXT("radius")) * Scale;
				SetCapsule(Radius, Shape == 1 ? F.GetFloat(TEXT("height")) * Scale : 0.f);
				Collider.bInside = F.GetBool(TEXT("insideBounds"));
			}
			break;
		}
		case EUnitySecondaryMotionComponent::DynamicBoneCollider:
		{
			Center = F.GetVector(TEXT("m_Center"));
			Axis = AxisVector(F.GetInt(TEXT("m_Direction"), 1));
			const float Radius = F.GetFloat(TEXT("m_Radius"), 0.5f) * Scale;
			const float Radius2 = F.GetFloat(TEXT("m_Radius2")) * Scale;
			SetCapsule(FMath::Max(Radius, Radius2), F.GetFloat(TEXT("m_Height")) * Scale);
			Collider.RadiusCm = Radius * 100.f;
			if (Radius2 > 0.f && !FMath::IsNearlyEqual(Radius2, Radius)) { Collider.Radius2Cm = Radius2 * 100.f; }
			Collider.bInside = F.GetInt(TEXT("m_Bound")) == 1;
			break;
		}
		case EUnitySecondaryMotionComponent::DynamicBonePlaneCollider:
			Collider.Shape = ElilToonSecondaryMotionColliderShape::Plane;
			Center = F.GetVector(TEXT("m_Center"));
			Axis = AxisVector(F.GetInt(TEXT("m_Direction"), 1)) * (F.GetInt(TEXT("m_Bound")) == 1 ? -1.0 : 1.0);
			break;
		default:
			return NAME_None;
		}

		const FVector LocalCenter = Hierarchy.ToBoneLocal(BoneTransform, Relative.TransformPosition(Center));
		const FVector LocalAxis = Hierarchy.DirectionToBoneLocal(BoneTransform, Relative.TransformVector(Axis));
		FBoneBinding Binding = Hierarchy.BoneOn(BoneTransform, Plan.Skeleton);
		if (!Binding.IsValid()) { Binding = Hierarchy.Bone(BoneTransform); }
		Collider.Bone = Binding.Bone;
		if (Binding.Mesh->GetSkeleton() != Plan.Skeleton)
		{
			// Outfits often collide with the body's armature; reuse the same-named bone.
			if (Plan.Skeleton->GetReferenceSkeleton().FindBoneIndex(Binding.Bone) == INDEX_NONE)
			{
				Message(ESeverity::Warning, TEXT("SecondaryMotionColliderUnresolved"),
					FString::Printf(TEXT("%s: bone %s belongs to another skeleton without a same-named bone here."), *Label, *Binding.Bone.ToString()));
				return NAME_None;
			}
			Message(ESeverity::Info, TEXT("SecondaryMotionColliderRetargeted"),
				FString::Printf(TEXT("%s: attached to same-named bone %s of %s."), *Label, *Binding.Bone.ToString(), *Plan.Skeleton->GetName()));
		}
		Collider.LocalTransform = FTransform(FQuat::FindBetweenNormals(FVector::UpVector, LocalAxis), LocalCenter);
		Collider.SourceIndex = SourceIndex(Plan, Alias);
		const FString Base = Hierarchy.Name(Hierarchy.OwnerTransform(Alias) ? Hierarchy.OwnerTransform(Alias) : Frame);
		FString Name = Base;
		for (int32 Suffix = 2; Plan.Colliders.ContainsByPredicate([&Name](const FlilToonSecondaryMotionCollider& C) { return C.Id == FName(*Name); }); ++Suffix)
		{
			Name = FString::Printf(TEXT("%s_%d"), *Base, Suffix);
		}
		Collider.Id = FName(*Name);
		if (Collider.bInside && Collider.Shape == ElilToonSecondaryMotionColliderShape::Plane) { Collider.bInside = false; }
		if (Collider.LocalTransform.ContainsNaN())
		{
			Message(ESeverity::Warning, TEXT("SecondaryMotionColliderUnresolved"), Label + TEXT(": its placement is not finite."));
			return NAME_None;
		}
		Plan.Colliders.Add(Collider);
		Known.Add(&Alias, Collider.Id);
		return Collider.Id;
	}

	FlilToonUnityPackageImportContext& Context;
	const FUnityPackageFileEntry& Entry;
	FAssetHierarchy& Hierarchy;
	TArray<USkeletalMesh*> Meshes;
	TArray<FUnitySecondaryMotionMessage>& Messages;
	TMap<int64, const FUnityPrefabObjectAliasData*> Components;
	bool bAnyRootUnresolved = false;
	TArray<TUniquePtr<FUnitySecondaryMotionPlan>> PlanStorage;
	TMap<USkeleton*, FUnitySecondaryMotionPlan*> Plans;
	/** Per plan: each simulated bone, the chain that moves it and the Transform it was bound from. */
	TMap<const FUnitySecondaryMotionPlan*, TMap<FName, TPair<FName, int64>>> SimulatedBones;
	TMap<const FUnitySecondaryMotionPlan*, TMap<const FUnityPrefabObjectAliasData*, int32>> SourceIndices;
	TMap<const FUnitySecondaryMotionPlan*, TMap<const FUnityPrefabObjectAliasData*, FName>> ColliderIds;
};
}

void BuildUnitySecondaryMotionPlans(FlilToonUnityPackageImportContext& Context,
	TArray<FUnitySecondaryMotionPlan>& OutPlans, TArray<FUnitySecondaryMotionMessage>& OutMessages)
{
	// Prefabs and Scenes with skinned renderers: a prefab of physics components alone has no
	// skeleton of its own and is resolved where it is placed. Avatars are often set up in a Scene.
	TMap<FString, TArray<USkeletalMesh*>> MeshesByPrefab;
	TMap<FString, TArray<const FUnityPrefabRendererData*>> RenderersByPrefab;
	for (FUnityPrefabRendererData& Renderer : Context.PrefabRenderers)
	{
		if (!Renderer.Source || Renderer.bRemoved || !Renderer.bSkinned) { continue; }
		if (!Renderer.Source->Extension.Equals(TEXT("prefab"), ESearchCase::IgnoreCase) && !Renderer.Source->Extension.Equals(TEXT("unity"), ESearchCase::IgnoreCase)) { continue; }
		RenderersByPrefab.FindOrAdd(Renderer.Source->UnityGuid.ToLower()).Add(&Renderer);
		TArray<USkeletalMesh*>& Meshes = MeshesByPrefab.FindOrAdd(Renderer.Source->UnityGuid.ToLower());
		if (USkeletalMesh* Mesh = FindBestSkeletalMesh(Context, &Renderer)) { Meshes.AddUnique(Mesh); }
	}
	TSet<FString> WithComponents;
	for (const FUnityPrefabObjectAliasData& Alias : Context.PrefabObjectAliases)
	{
		if (Alias.SecondaryMotion.bPresent && !Alias.bRemoved) { WithComponents.Add(Alias.AssetGuid.ToLower()); }
	}
	TArray<FString> Prefabs;
	MeshesByPrefab.GenerateKeyArray(Prefabs);
	Prefabs.Sort();
	for (TPair<FString, TArray<USkeletalMesh*>>& Pair : MeshesByPrefab)
	{
		Pair.Value.Sort([](const USkeletalMesh& A, const USkeletalMesh& B) { return A.GetPathName() < B.GetPathName(); });
	}
	FHierarchyRegistry Registry{Context, MeshesByPrefab, RenderersByPrefab};
	for (const FString& Guid : Prefabs)
	{
		FUnityPackageFileEntry* const* Entry = FindUnityGuidMapValue(Context.EntriesByGuid, Guid);
		if (!Entry || !*Entry || !WithComponents.Contains(Guid)) { continue; }
		FPrefabResolver(Context, **Entry, MeshesByPrefab[Guid], Registry, OutMessages).Run(OutPlans);
	}
}
