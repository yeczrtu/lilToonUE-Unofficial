#include "UnityStateTargetBuilder.h"
#include "UnityAnimationReferenceResolver.h"
#include "UnityPrefabEffectiveState.h"
#include "UnityMaterialSlotResolverShared.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/Skeleton.h"
#include "Engine/Blueprint.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SCS_Node.h"
#include "Components/SceneComponent.h"
#include "lilToonUnityPackageImportData.h"
#include "lilToonMaterialInstance.h"
#include "lilToonUnityAnimatorComponent.h"

using namespace UE::lilToon::UnityPackage::Private;

bool CanBindUnityStateWrite(const FlilToonUnityStateWrite& Write, const FlilToonUnityStateTarget& Target)
{
	if (Write.ScriptFileId != 0 || !Write.ScriptGuid.IsEmpty()) { return false; }
	if (Write.Kind == ElilToonUnityStateWriteKind::GameObjectActive)
	{
		return Target.Hierarchy.ContainsByPredicate([&](const auto& Node) { return Node.Path.Equals(Write.Path, ESearchCase::CaseSensitive); });
	}
	if (!Write.Path.Equals(Target.Path, ESearchCase::CaseSensitive) || Write.ClassId != Target.ClassId) { return false; }
	if (Write.Kind == ElilToonUnityStateWriteKind::LocalTransform) { return !Write.bUnityLocalTransform || Target.bHasTransformMapping; }
	if (Write.Kind == ElilToonUnityStateWriteKind::MaterialParameters || Write.Kind == ElilToonUnityStateWriteKind::MaterialReference)
	{
		if (Write.MaterialIndex == INDEX_NONE && Write.Kind == ElilToonUnityStateWriteKind::MaterialParameters)
		{
			return !Target.MaterialSlots.IsEmpty() && !Target.MaterialSlots.Contains(INDEX_NONE);
		}
		return Target.MaterialSlots.IsValidIndex(Write.MaterialIndex) && Target.MaterialSlots[Write.MaterialIndex] != INDEX_NONE;
	}
	return true;
}

void FinalizeUnityStatePresetBindings(FlilToonUnityPackageImportContext& Context, const TArray<UBlueprint*>& Blueprints)
{
	TArray<const UlilToonUnityStateComponent*> Components;
	for (const auto* Blueprint : Blueprints)
	{
		if (!Blueprint || !Blueprint->SimpleConstructionScript) { continue; }
		for (const auto* Node : Blueprint->SimpleConstructionScript->GetAllNodes())
		{
			if (const auto* Component = Cast<UlilToonUnityStateComponent>(Node->ComponentTemplate)) { Components.Add(Component); }
		}
	}
	for (const auto& Pair : Context.ImportedAssetsByGuid)
	{
		auto* Preset = Cast<UlilToonUnityStatePreset>(Pair.Value);
		if (!Preset) { continue; }
		for (const auto& Write : Preset->Writes)
		{
			const bool bResolved = Components.ContainsByPredicate([&](const auto* Component)
			{
				if (!Preset->TargetPrefabGuids.IsEmpty() && !Preset->TargetPrefabGuids.Contains(Component->SourcePrefabGuid)) { return false; }
				return Component->Targets.ContainsByPredicate([&](const auto& Target) { return CanBindUnityStateWrite(Write, Target); });
			});
			if (!bResolved)
			{
				Preset->UnconvertedBindings.AddUnique(FString::Printf(TEXT("No exact receiving component binding: %s [%d] %s"), *Write.Path, Write.ClassId, *Write.Property));
			}
		}
		if (Context.Report)
		{
			for (auto& Summary : Context.Report->AnimationSummaries)
			{
				if (Summary.UnityGuid != Preset->UnityGuid || Summary.UnityFileId != Preset->UnityFileId) { continue; }
				for (const auto& Unresolved : Preset->UnconvertedBindings) { Summary.UnresolvedBindings.AddUnique(Unresolved); }
				Summary.bConversionComplete &= Summary.UnresolvedBindings.IsEmpty();
			}
		}
		Preset->MarkPackageDirty();
	}
	for (const auto* Blueprint : Blueprints)
	{
		if (!Blueprint || !Blueprint->SimpleConstructionScript) { continue; }
		for (const auto* Node : Blueprint->SimpleConstructionScript->GetAllNodes())
		{
			const auto* Animator = Cast<UlilToonUnityAnimatorComponent>(Node->ComponentTemplate); if (!Animator) { continue; }
			const UlilToonUnityStateComponent* Receiver = nullptr;
			for (const auto* StateNode : Blueprint->SimpleConstructionScript->GetAllNodes())
			{
				if (StateNode->GetVariableName() == Animator->StateComponentName) { Receiver = Cast<UlilToonUnityStateComponent>(StateNode->ComponentTemplate); break; }
			}
			for (const auto& Controller : Animator->AvailableControllers)
			{
				if (!Controller) { continue; }
				TArray<FlilToonUnityStateWrite> Channels; for (const auto& Property : Controller->PropertyBindings) { Channels.Add(Property.Target); }
				for (auto& Channel : Channels)
				{
					if (!Animator->SourceAnimatorPath.IsEmpty()) { Channel.Path = Channel.Path.IsEmpty() ? Animator->SourceAnimatorPath : Animator->SourceAnimatorPath + TEXT("/") + Channel.Path; }
					if (!Receiver || !Receiver->Targets.ContainsByPredicate([&](const auto& Target) { return CanBindUnityStateWrite(Channel, Target); }))
					{
						Controller->Unresolved.AddUnique(FString::Printf(TEXT("No exact property target in prefab %s: %s [%d] %s"), *Animator->SourcePrefabGuid, *Channel.Path, Channel.ClassId, *Channel.Property));
					}
				}
				if (Context.Report)
				{
					for (auto& Summary : Context.Report->AnimatorSummaries)
					{
						if (Summary.UnityGuid == Controller->Source.Guid && Summary.UnityFileId == Controller->Source.FileId && Summary.TargetSkeleton == FSoftObjectPath(Controller->Skeleton))
						{
							Summary.Unresolved = Controller->Unresolved; Summary.bConversionComplete = Summary.Unresolved.IsEmpty();
						}
					}
				}
				Controller->MarkPackageDirty();
			}
		}
	}
}

namespace
{
FString ObjectPath(FString Path)
{
	for (const TCHAR* Suffix : {TEXT("/GameObject"), TEXT("/Transform"), TEXT("/SkinnedMeshRenderer"), TEXT("/MeshRenderer"), TEXT("/Animator")}) { Path.RemoveFromEnd(Suffix); }
	return Path;
}

const FUnityPrefabObjectAliasData* FindGameObject(const FlilToonUnityPackageImportContext& Context,
	const FString& AssetGuid, const FUnityObjectRefLite& Object, const FString& Instance)
{
	const FUnityPrefabObjectAliasData* Found = nullptr;
	for (const auto& Alias : Context.PrefabObjectAliases)
	{
		if (Alias.AssetGuid != AssetGuid || Alias.Kind != EUnityPrefabObjectKind::GameObject || Alias.bAmbiguous ||
			Alias.CanonicalGuid != Object.Guid || Alias.CanonicalFileId != Object.FileId || Alias.PrefabInstanceIdentity != Instance) { continue; }
		if (Found && (Found->Path != Alias.Path || Found->bActive != Alias.bActive)) { return nullptr; }
		Found = &Alias;
	}
	return Found;
}

bool SetHierarchy(const FlilToonUnityPackageImportContext& Context, const FUnityPrefabObjectAliasData& Renderer,
	FlilToonUnityStateTarget& Target)
{
	const auto* Node = FindGameObject(Context, Renderer.AssetGuid, Renderer.CanonicalGameObject, Renderer.PrefabInstanceIdentity);
	TSet<const FUnityPrefabObjectAliasData*> Visited;
	TArray<const FUnityPrefabObjectAliasData*> Nodes;
	while (Node)
	{
		if (Visited.Contains(Node) || !Node->bCanonicalParentResolved) { return false; }
		Visited.Add(Node); Nodes.Add(Node);
		if (!Node->CanonicalParentGameObject.IsValid()) { break; }
		Node = FindGameObject(Context, Renderer.AssetGuid, Node->CanonicalParentGameObject, Node->CanonicalParentPrefabInstanceIdentity);
		if (!Node) { return false; }
	}
	if (Nodes.IsEmpty()) { return false; }
	const bool bEffectivePath = Renderer.bHasHierarchyPath && !Nodes.ContainsByPredicate([](const auto* Ancestor) { return !Ancestor->bHasHierarchyPath; });
	const FString Root = bEffectivePath ? Nodes.Last()->HierarchyPath : ObjectPath(Nodes.Last()->Path);
	auto Relative = [&](const FUnityPrefabObjectAliasData& Alias)
	{
		FString Path = bEffectivePath ? Alias.HierarchyPath : ObjectPath(Alias.Path);
		if (Path.Equals(Root, ESearchCase::CaseSensitive)) { return FString(); }
		Path.RemoveFromStart(Root + TEXT("/")); return Path;
	};
	Target.Path = Relative(Renderer);
	for (const auto* Ancestor : Nodes)
	{
		auto& Out = Target.Hierarchy.AddDefaulted_GetRef(); Out.Path = Relative(*Ancestor); Out.bInitiallyActive = Ancestor->bActive;
	}
	return true;
}
}

void AppendUnitySkeletalStateTargets(FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers, USkeletalMesh* Mesh,
	FName ComponentName, TArray<FlilToonUnityStateTarget>& OutTargets)
{
	if (!Mesh) { return; }
	const FString Guid = FindSkeletalMeshUnityGuid(Context, Mesh);
	FUnityCombinedModelPrefabPlacementState Placement;
	const auto Resolution = ResolveUnityCombinedModelPrefabPlacementState(Context, Renderers, Guid, Placement);
	TMap<int64, FlilToonUnityStateTarget> Targets;
	TMap<FString, const FUnityPrefabRendererData*> Direct;
	if (Resolution == EUnityCombinedModelPrefabPlacementResolution::Missing)
	{
		TArray<const FUnityPrefabRendererData*> Rows;
		for (const auto* Renderer : Renderers) { if (Renderer && !Renderer->bSynthesizedFromModelPrefab) { Rows.Add(Renderer); } }
		if (!BuildExactDirectRenderersByMeshUid(Context, Rows, Guid, Direct)) { return; }
	}
	if (Resolution == EUnityCombinedModelPrefabPlacementResolution::Ambiguous) { return; }
	for (int32 Slot = 0; Slot < Mesh->GetMaterials().Num(); ++Slot)
	{
		const auto Provenance = FindExactFbxMaterialProvenanceForSkeletalIndex(Context, Guid, Mesh, Slot);
		if (!Provenance) { continue; }
		const FUnityFbxMaterialInfo* Material = nullptr;
		bool bUnique = true;
		for (int32 Raw : *Provenance.RawIndices)
		{
			const auto& Candidate = Provenance.MaterialMap->NodeMaterials[Raw];
			if (Material && (Material->RendererFileId != Candidate.RendererFileId || Material->UnityMaterialIndex != Candidate.UnityMaterialIndex)) { bUnique = false; break; }
			Material = &Candidate;
		}
		if (!Material || !bUnique || Material->UnityMaterialIndex < 0) { continue; }
		const FUnityPrefabObjectAliasData* Alias = nullptr;
		if (Resolution == EUnityCombinedModelPrefabPlacementResolution::Unique) { Alias = Placement.FindRendererAlias(Material->RendererFileId); }
		else if (const auto* Renderer = Direct.FindRef(Material->MeshUid))
		{
			for (const auto& Candidate : Context.PrefabObjectAliases)
			{
				if (Candidate.Kind == EUnityPrefabObjectKind::Renderer && !Candidate.bAmbiguous && Renderer->Source &&
					Candidate.AssetGuid == Renderer->Source->UnityGuid && Candidate.LocalFileId == Renderer->UnityFileId)
				{
					if (Alias && Alias->Path != Candidate.Path) { Alias = nullptr; break; } Alias = &Candidate;
				}
			}
		}
		if (!Alias) { continue; }
		auto* Target = Targets.Find(Material->RendererFileId);
		if (!Target)
		{
			FlilToonUnityStateTarget NewTarget;
			NewTarget.ClassId = Alias->Path.EndsWith(TEXT("/MeshRenderer")) ? 23 : 137;
			NewTarget.ComponentName = ComponentName; NewTarget.SourceGuid = Alias->CanonicalGuid; NewTarget.SourceFileId = Alias->CanonicalFileId;
			NewTarget.bInitiallyRendererEnabled = Alias->bRendererEnabled;
			NewTarget.InitialVisibilityMaterial = Context.InvisibleMaterial;
			if (!SetHierarchy(Context, *Alias, NewTarget)) { continue; }
			Target = &Targets.Add(Material->RendererFileId, MoveTemp(NewTarget));
		}
		while (Target->MaterialSlots.Num() <= Material->UnityMaterialIndex) { Target->MaterialSlots.Add(INDEX_NONE); }
		Target->MaterialSlots[Material->UnityMaterialIndex] = Slot; Target->VisibilityMaterialSlots.AddUnique(Slot);
		bool bHasSerialized = false; int32 Index = INDEX_NONE; FString Label;
		UMaterialInterface* VisibleMaterial = ResolveExactSkeletalRendererMaterial(Context, MakeExactSkeletalRendererMaterialState(Alias), Material, bHasSerialized, Index, Label);
		if (!bHasSerialized) { VisibleMaterial = Mesh->GetMaterials()[Slot].MaterialInterface; }
		Target->VisibleMaterials.Add(Slot, VisibleMaterial);
	}
	for (auto& Pair : Targets) { OutTargets.Add(MoveTemp(Pair.Value)); }
}

void AppendUnityAnimatorRootTransformTarget(const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer, const FUnityAnimationAnimatorOwner& Owner,
	FName ComponentName, const FTransform& ComponentTransform, TArray<FlilToonUnityStateTarget>& OutTargets)
{
	// The native primary component is the Actor root. It represents the whole
	// Prefab only when the Animator is on the proven outermost GameObject.
	if (!Renderer.Source || !Owner.RootPath.IsEmpty()) { return; }
	const FUnityPrefabObjectAliasData* Animator = nullptr;
	for (const auto& Alias : Context.PrefabObjectAliases)
	{
		if (Alias.AssetGuid != Renderer.Source->UnityGuid || Alias.Kind != EUnityPrefabObjectKind::Animator || Alias.bAmbiguous ||
			Alias.CanonicalGuid != Owner.Animator.Guid || Alias.CanonicalFileId != Owner.Animator.FileId || Alias.PrefabInstanceIdentity != Owner.InstanceIdentity) { continue; }
		if (Animator && (Animator->CanonicalGameObject.Guid != Alias.CanonicalGameObject.Guid || Animator->CanonicalGameObject.FileId != Alias.CanonicalGameObject.FileId)) { return; }
		Animator = &Alias;
	}
	if (!Animator) { return; }
	const auto* Root = FindGameObject(Context, Animator->AssetGuid, Animator->CanonicalGameObject, Animator->PrefabInstanceIdentity);
	if (!Root || !Root->bCanonicalParentResolved || Root->CanonicalParentGameObject.IsValid()) { return; }
	const FUnityPrefabObjectAliasData* Transform = nullptr;
	for (const auto& Alias : Context.PrefabObjectAliases)
	{
		if (Alias.AssetGuid != Animator->AssetGuid || Alias.Kind != EUnityPrefabObjectKind::Transform || Alias.bAmbiguous ||
			Alias.CanonicalGameObject.Guid != Animator->CanonicalGameObject.Guid || Alias.CanonicalGameObject.FileId != Animator->CanonicalGameObject.FileId || Alias.PrefabInstanceIdentity != Animator->PrefabInstanceIdentity || !Alias.bHasSourceLocalTransform) { continue; }
		if (Transform && (Transform->CanonicalGuid != Alias.CanonicalGuid || Transform->CanonicalFileId != Alias.CanonicalFileId)) { return; }
		Transform = &Alias;
	}
	if (!Transform) { return; }
	auto Mapping = Transform->SourceToUnrealLocalMapping;
	double Units = 1;
	if (Mapping.bValid)
	{
		const auto* SourceUnits = Context.ModelUnitScaleToCentimetersByGuid.Find(Transform->CanonicalGuid);
		if (!SourceUnits || *SourceUnits <= UE_SMALL_NUMBER) { return; }
		Units = *SourceUnits;
	}
	else
	{
		const auto* ModelMapping = Context.ModelComponentLocalTransformMappingsByGuid.Find(Renderer.Mesh.Guid);
		if (!ModelMapping || ModelMapping->Resolution != EUnityLocalTransformMappingResolution::Unique) { return; }
		Mapping = ModelMapping->Mapping;
	}
	if (!Mapping.bValid) { return; }
	FVector Position = Transform->SourceLocalPosition, Scale = Transform->SourceLocalScale;
	FVector4 Rotation = Transform->SourceLocalRotation;
	const auto& Override = Transform->TransformOverride;
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		if (Override.LocalPositionMask & (1 << Axis)) { Position[Axis] = Override.LocalPosition[Axis]; }
		if (Override.LocalScaleMask & (1 << Axis)) { Scale[Axis] = Override.LocalScale[Axis]; }
	}
	for (int32 Axis = 0; Axis < 4; ++Axis) { if (Override.LocalRotationMask & (1 << Axis)) { Rotation[Axis] = Override.LocalRotation[Axis]; } }
	FQuat Quaternion(Rotation.X, Rotation.Y, Rotation.Z, Rotation.W); if (Quaternion.SizeSquared() <= UE_SMALL_NUMBER) { return; }
	FlilToonUnityStateTarget Target;
	Target.ClassId = 4; Target.ComponentName = ComponentName; Target.SourceGuid = Transform->CanonicalGuid; Target.SourceFileId = Transform->CanonicalFileId;
	Target.UnityReferenceTransform = FTransform(Quaternion.GetNormalized(), Position, Scale); Target.ComponentReferenceTransform = ComponentTransform;
	Target.PositionFromUnityX = Mapping.PositionFromUnityX * (100 / Units);
	Target.PositionFromUnityY = Mapping.PositionFromUnityY * (100 / Units);
	Target.PositionFromUnityZ = Mapping.PositionFromUnityZ * (100 / Units);
	Target.RotationBasis = Mapping.RotationBasis; Target.ScaleComponentFromUnity = Mapping.ScaleComponentFromUnity; Target.bHasTransformMapping = true;
	OutTargets.Add(MoveTemp(Target));
}

void AppendUnityComponentTransformTarget(const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer, FName ComponentName, const FTransform& ComponentTransform,
	TArray<FlilToonUnityStateTarget>& OutTargets)
{
	if (!Renderer.Source || !Renderer.bHasLocalTransform) { return; }
	const FUnityPrefabObjectAliasData* RendererAlias = nullptr;
	for (const auto& Alias : Context.PrefabObjectAliases)
	{
		if (Alias.AssetGuid == Renderer.Source->UnityGuid && Alias.Kind == EUnityPrefabObjectKind::Renderer &&
			Alias.LocalFileId == Renderer.UnityFileId && !Alias.bAmbiguous) { RendererAlias = &Alias; break; }
	}
	if (!RendererAlias) { return; }
	FlilToonUnityStateTarget Target;
	if (!SetHierarchy(Context, *RendererAlias, Target)) { return; }
	const auto* Child = Context.ModelComponentLocalTransformMappingsByGuid.Find(Renderer.Mesh.Guid);
	if (!Child || Child->Resolution != EUnityLocalTransformMappingResolution::Unique || !Child->Mapping.bValid) { return; }
	FUnityToUnrealLocalTransformMapping ParentMapping = Child->Mapping;
	double Units = 1.0;
	if (Renderer.bHasPrefabAttachmentTransform)
	{
		// Reject flattened chains: the authored local binding must be this component's parent-relative transform.
		if (!Renderer.LocalPosition.Equals(Renderer.PrefabAttachmentPosition, 1e-6) || !Renderer.LocalScale.Equals(Renderer.PrefabAttachmentScale, 1e-6) ||
			!Renderer.LocalRotation.Equals(Renderer.PrefabAttachmentRotation, 1e-6)) { return; }
		const auto* Sources = Context.ModelSourceTransformsByGuid.Find(Renderer.PrefabAttachmentSourceObject.Guid);
		const auto* Source = Sources ? Sources->Find(Renderer.PrefabAttachmentSourceObject.FileId) : nullptr;
		const auto* Settings = Context.ModelImportSettingsByGuid.Find(Renderer.PrefabAttachmentSourceObject.Guid);
		const auto* SourceUnits = Context.ModelUnitScaleToCentimetersByGuid.Find(Renderer.PrefabAttachmentSourceObject.Guid);
		if (!Source || !SourceUnits || *SourceUnits <= UE_SMALL_NUMBER) { return; }
		ParentMapping = Settings && Settings->bBakeAxisConversion ? Source->BakedToUnrealLocalMapping : Source->UnbakedToUnrealLocalMapping;
		Units = *SourceUnits;
	}
	else if (Target.Hierarchy.Num() > 2) { return; }
	if (!ParentMapping.bValid) { return; }
	Target.ClassId = 4; Target.ComponentName = ComponentName;
	Target.SourceGuid = Renderer.Source->UnityGuid; Target.SourceFileId = Renderer.TransformFileId;
	Target.UnityReferenceTransform = FTransform(FQuat(Renderer.LocalRotation.X, Renderer.LocalRotation.Y, Renderer.LocalRotation.Z, Renderer.LocalRotation.W), Renderer.LocalPosition, Renderer.LocalScale);
	Target.ComponentReferenceTransform = ComponentTransform;
	Target.PositionFromUnityX = ParentMapping.PositionFromUnityX * (100.0 / Units);
	Target.PositionFromUnityY = ParentMapping.PositionFromUnityY * (100.0 / Units);
	Target.PositionFromUnityZ = ParentMapping.PositionFromUnityZ * (100.0 / Units);
	Target.RotationBasis = ParentMapping.RotationBasis;
	Target.ScaleComponentFromUnity = Child->Mapping.ScaleComponentFromUnity;
	Target.bHasTransformMapping = true;
	Target.Hierarchy.Reset(); // Transform bindings do not participate in Renderer visibility aggregation.
	if (!OutTargets.ContainsByPredicate([&](const auto& Existing) { return Existing.ClassId == Target.ClassId && Existing.ComponentName == Target.ComponentName && Existing.Path == Target.Path; })) { OutTargets.Add(MoveTemp(Target)); }
}

void AppendUnitySceneTransformHierarchy(const FlilToonUnityPackageImportContext& Context,
	UBlueprint* Blueprint, USceneComponent* RootComponent, const FString& PrefabGuid,
	const TSet<FString>& RequestedPaths, TArray<FlilToonUnityStateTarget>& OutTargets)
{
	if (!Blueprint || !Blueprint->SimpleConstructionScript || !RootComponent || RequestedPaths.IsEmpty()) { return; }
	const auto* RootTarget = OutTargets.FindByPredicate([&](const auto& T) { return T.ClassId == 4 && T.Path.IsEmpty() && T.ComponentName == RootComponent->GetFName() && T.bHasTransformMapping; });
	if (!RootTarget) { return; }
	const auto Mapping = *RootTarget;
	auto* SCS = Blueprint->SimpleConstructionScript.Get();
	TLilToonAnimatorNameMap<const FUnityPrefabObjectAliasData*> Sources;
	TSet<FString> Ambiguous;
	for (const auto& Alias : Context.PrefabObjectAliases)
	{
		if (Alias.AssetGuid != PrefabGuid || Alias.Kind != EUnityPrefabObjectKind::Transform || Alias.bAmbiguous) { continue; }
		FlilToonUnityStateTarget Address; if (!SetHierarchy(Context, Alias, Address)) { continue; }
		if (const auto* Existing = Sources.Find(Address.Path))
		{
			if ((*Existing)->CanonicalGuid != Alias.CanonicalGuid || (*Existing)->CanonicalFileId != Alias.CanonicalFileId || (*Existing)->PrefabInstanceIdentity != Alias.PrefabInstanceIdentity) { Ambiguous.Add(Address.Path); }
		}
		else { Sources.Add(Address.Path, &Alias); }
	}
	TMap<FName, USCS_Node*> Nodes;
	for (auto* Node : SCS->GetAllNodes()) { if (Cast<USceneComponent>(Node->ComponentTemplate)) { Nodes.Add(Node->GetVariableName(), Node); } }
	TLilToonAnimatorNameMap<USceneComponent*> Components;
	TLilToonAnimatorNameMap<FName> ComponentNames;
	TLilToonAnimatorNameMap<TArray<USCS_Node*>> RendererNodes;
	TMap<FName, FTransform> RendererOffsets;
	TSet<FName> RendererComponents;
	for (const auto& Target : OutTargets)
	{
		if (Target.ClassId != 23 && Target.ClassId != 137) { continue; }
		RendererComponents.Add(Target.ComponentName);
		auto* Node = Nodes.FindRef(Target.ComponentName);
		if (!Node) { continue; }
		RendererNodes.FindOrAdd(Target.Path).AddUnique(Node);
		const FUnityPrefabRendererData* Renderer = nullptr;
		for (const auto& Alias : Context.PrefabObjectAliases)
		{
			if (Alias.AssetGuid != PrefabGuid || Alias.Kind != EUnityPrefabObjectKind::Renderer || Alias.bAmbiguous || Alias.CanonicalGuid != Target.SourceGuid || Alias.CanonicalFileId != Target.SourceFileId) { continue; }
			FlilToonUnityStateTarget Address;
			if (!SetHierarchy(Context, Alias, Address) || !Address.Path.Equals(Target.Path, ESearchCase::CaseSensitive)) { continue; }
			for (const auto& Candidate : Context.PrefabRenderers)
			{
				if (Candidate.Source && Candidate.Source->UnityGuid == PrefabGuid && Candidate.UnityFileId == Alias.LocalFileId) { Renderer = &Candidate; break; }
			}
		}
		if (!Renderer) { continue; }
		const auto* Child = Context.ModelComponentLocalTransformMappingsByGuid.Find(Renderer->Mesh.Guid);
		const auto* Units = Context.ModelUnitScaleToCentimetersByGuid.Find(Renderer->Mesh.Guid);
		if (!Child || Child->Resolution != EUnityLocalTransformMappingResolution::Unique || !Child->Mapping.bValid || !Units || !FMath::IsFinite(*Units) || *Units <= UE_SMALL_NUMBER) { continue; }
		RendererOffsets.Add(Target.ComponentName, FTransform((Mapping.RotationBasis * Child->Mapping.RotationBasis.Inverse()).GetNormalized(), FVector::ZeroVector, FVector(1.0 / *Units)));
	}
	Components.Add(TEXT(""), RootComponent); ComponentNames.Add(TEXT(""), RootComponent->GetFName());
	for (const auto& Target : OutTargets)
	{
		if (Target.ClassId != 4 || RendererComponents.Contains(Target.ComponentName)) { continue; }
		if (auto* Node = Nodes.FindRef(Target.ComponentName)) { Components.Add(Target.Path, CastChecked<USceneComponent>(Node->ComponentTemplate)); ComponentNames.Add(Target.Path, Target.ComponentName); }
	}
	auto ParentPath = [](const FString& Path) { int32 Slash; return Path.FindLastChar(TEXT('/'), Slash) ? Path.Left(Slash) : FString(); };
	auto SourceTransform = [](const FUnityPrefabObjectAliasData& Source)
	{
		FVector P = Source.SourceLocalPosition, S = Source.SourceLocalScale; FVector4 Q = Source.SourceLocalRotation;
		for (int32 I = 0; I < 3; ++I) { if (Source.TransformOverride.LocalPositionMask & (1 << I)) { P[I] = Source.TransformOverride.LocalPosition[I]; } if (Source.TransformOverride.LocalScaleMask & (1 << I)) { S[I] = Source.TransformOverride.LocalScale[I]; } }
		for (int32 I = 0; I < 4; ++I) { if (Source.TransformOverride.LocalRotationMask & (1 << I)) { Q[I] = Source.TransformOverride.LocalRotation[I]; } }
		return FTransform(FQuat(Q.X, Q.Y, Q.Z, Q.W).GetNormalized(), P, S);
	};
	TArray<FString> Requests = RequestedPaths.Array(); Requests.Sort();
	for (const auto& Requested : Requests)
	{
		if (Requested.IsEmpty() || OutTargets.ContainsByPredicate([&](const auto& T) { return T.ClassId == 4 && T.Path.Equals(Requested, ESearchCase::CaseSensitive) && T.bHasTransformMapping && !RendererComponents.Contains(T.ComponentName); })) { continue; }
		TSet<FString> Required; Required.Add(Requested); bool bValid = true;
		for (const auto& Target : OutTargets)
		{
			if (Target.ClassId != 23 && Target.ClassId != 137) { continue; }
			if (!Target.Path.Equals(Requested, ESearchCase::CaseSensitive) && !Target.Path.StartsWith(Requested + TEXT("/"), ESearchCase::CaseSensitive)) { continue; }
			// A combined primary mesh cannot be reparented for just one Renderer.
			if (!Nodes.Contains(Target.ComponentName)) { bValid = false; break; }
			for (const auto& Other : OutTargets)
			{
				if ((Other.ClassId == 23 || Other.ClassId == 137) && Other.ComponentName == Target.ComponentName && !Other.Path.Equals(Target.Path, ESearchCase::CaseSensitive)) { bValid = false; break; }
			}
			Required.Add(Target.Path);
		}
		if (!bValid) { continue; }
		for (const FString Path : Required.Array())
		{
			for (FString Parent = ParentPath(Path); !Parent.IsEmpty(); Parent = ParentPath(Parent)) { Required.Add(Parent); }
		}
		TArray<FString> Ordered = Required.Array(); Ordered.Sort([](const auto& A, const auto& B) { return A.Len() == B.Len() ? A < B : A.Len() < B.Len(); });
		for (const auto& Path : Ordered)
		{
			const auto* Source = Sources.FindRef(Path);
			if (!Source || Ambiguous.Contains(Path) || !Source->bHasSourceLocalTransform || !Source->ImportedJointUid.IsEmpty()) { bValid = false; break; }
			FVector4 Rotation = Source->SourceLocalRotation;
			for (int32 Axis = 0; Axis < 4; ++Axis) { if (Source->TransformOverride.LocalRotationMask & (1 << Axis)) { Rotation[Axis] = Source->TransformOverride.LocalRotation[Axis]; } }
			const FQuat Quaternion(Rotation.X, Rotation.Y, Rotation.Z, Rotation.W);
			if (Quaternion.ContainsNaN() || Quaternion.SizeSquared() <= UE_SMALL_NUMBER) { bValid = false; break; }
			const auto Local = SourceTransform(*Source);
			if (Local.ContainsNaN()) { bValid = false; break; }
			if (const auto* Attached = RendererNodes.Find(Path)) { for (auto* Node : *Attached) { if (!RendererOffsets.Contains(Node->GetVariableName())) { bValid = false; break; } } }
		}
		if (!bValid) { continue; }
		for (const auto& Path : Ordered)
		{
			const auto* Source = Sources.FindRef(Path); const auto UnityLocal = SourceTransform(*Source);
			const FString Parent = ParentPath(Path); auto* ParentComponent = Components.FindRef(Parent); check(ParentComponent);
			USceneComponent* Component = Components.FindRef(Path); USCS_Node* Node = Component ? Nodes.FindRef(ComponentNames.FindRef(Path)) : nullptr;
			if (Component) { SCS->RemoveNode(Node, false); }
			else
			{
				Node = SCS->CreateNode(USceneComponent::StaticClass(), FName(*(TEXT("UnityTransform_") + Source->Name)));
				Component = CastChecked<USceneComponent>(Node->ComponentTemplate);
			}
			const auto P = UnityLocal.GetTranslation(), Scale = UnityLocal.GetScale3D(); FVector UnrealScale;
			for (int32 I = 0; I < 3; ++I) { UnrealScale[I] = Scale[Mapping.ScaleComponentFromUnity[I]]; }
			const FTransform Local((Mapping.RotationBasis * UnityLocal.GetRotation() * Mapping.RotationBasis.Inverse()).GetNormalized(), Mapping.PositionFromUnityX * P.X + Mapping.PositionFromUnityY * P.Y + Mapping.PositionFromUnityZ * P.Z, UnrealScale);
			if (auto* ParentNode = Nodes.FindRef(ComponentNames.FindRef(Parent))) { ParentNode->AddChildNode(Node); }
			else { Node->SetParent(ParentComponent); SCS->AddNode(Node); }
			Node->AttachToName = NAME_None; Component->SetupAttachment(ParentComponent); Component->SetRelativeTransform(Local);
			// Keep the Unity Transform separate from the imported mesh coordinate
			// frame. Children then inherit the authored hierarchy, while each mesh
			// retains its own proven FBX basis and unit compensation.
			if (const auto* Attached = RendererNodes.Find(Path))
			{
				for (auto* RendererNode : *Attached)
				{
					SCS->RemoveNode(RendererNode, false); Node->AddChildNode(RendererNode);
					RendererNode->AttachToName = NAME_None;
					auto* RendererComponent = CastChecked<USceneComponent>(RendererNode->ComponentTemplate);
					RendererComponent->SetupAttachment(Component);
					RendererComponent->SetRelativeTransform(RendererOffsets.FindChecked(RendererNode->GetVariableName()));
				}
			}
			Nodes.Add(Node->GetVariableName(), Node); Components.Add(Path, Component); ComponentNames.Add(Path, Node->GetVariableName());
			auto Target = Mapping; Target.Path = Path; Target.ComponentName = Node->GetVariableName(); Target.SourceGuid = Source->CanonicalGuid; Target.SourceFileId = Source->CanonicalFileId;
			Target.UnityReferenceTransform = UnityLocal; Target.ComponentReferenceTransform = Local; Target.Hierarchy.Reset();
			Target.ScaleFromUnity = FVector::OneVector;
			if (auto* Existing = OutTargets.FindByPredicate([&](const auto& T) { return T.ClassId == 4 && T.Path.Equals(Path, ESearchCase::CaseSensitive); })) { *Existing = MoveTemp(Target); }
			else { OutTargets.Add(MoveTemp(Target)); }
		}
	}
}

void AppendUnityStaticStateTarget(const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer, FName ComponentName, const TArray<UMaterialInterface*>& Materials,
	TArray<FlilToonUnityStateTarget>& OutTargets)
{
	if (!Renderer.Source) { return; }
	const FUnityPrefabObjectAliasData* Found = nullptr;
	for (const auto& Alias : Context.PrefabObjectAliases)
	{
		if (Alias.AssetGuid != Renderer.Source->UnityGuid || Alias.Kind != EUnityPrefabObjectKind::Renderer ||
			Alias.LocalFileId != Renderer.UnityFileId || Alias.bAmbiguous) { continue; }
		if (Found) { return; } Found = &Alias;
	}
	if (!Found) { return; }
	FlilToonUnityStateTarget Target;
	if (!SetHierarchy(Context, *Found, Target)) { return; }
	Target.ComponentName = ComponentName; Target.ClassId = 23;
	Target.SourceGuid = Found->CanonicalGuid; Target.SourceFileId = Found->CanonicalFileId;
	Target.bInitiallyRendererEnabled = Found->bRendererEnabled; Target.InitialVisibilityMaterial = Context.InvisibleMaterial;
	// Static components are created per Renderer. Their ordinary material slots
	// follow the same Unity array order used by ResolveStaticMeshMaterials.
	for (int32 Slot = 0; Slot < Materials.Num(); ++Slot) { Target.MaterialSlots.Add(Slot); Target.VisibleMaterials.Add(Slot, Materials[Slot]); }
	OutTargets.Add(MoveTemp(Target));
}
