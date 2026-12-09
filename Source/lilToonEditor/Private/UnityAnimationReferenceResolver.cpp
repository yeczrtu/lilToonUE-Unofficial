#include "UnityAnimationReferenceResolver.h"
#include "UnityAnimatorParser.h"
#include "UnityImportedReferencePose.h"

#include "UnityPackageArchiveReader.h"
#include "UnityYamlPrimitives.h"
#include "UnityYamlRecord.h"

namespace
{
FString ReferenceKey(const FString& Guid, int64 FileId)
{
	return Guid.ToLower() + TEXT(":") + LexToString(FileId);
}

struct FReferenceNode
{
	FString Key;
	FString Guid;
	TArray<FString> References;
	TMap<FString, FString> ClipOverrides;
	bool bController = false;
	bool bTimeParameter = false;
};

const FUnityPrefabObjectAliasData* FindGameObject(const FlilToonUnityPackageImportContext& Context,
	const FString& AssetGuid, const FUnityObjectRefLite& Object, const FString& Instance, bool bLocal = false)
{
	const FUnityPrefabObjectAliasData* Found = nullptr;
	for (const auto& Alias : Context.PrefabObjectAliases)
	{
		if (Alias.AssetGuid != AssetGuid || Alias.Kind != EUnityPrefabObjectKind::GameObject || Alias.bAmbiguous) { continue; }
		if (bLocal ? Alias.LocalFileId != Object.FileId :
			(Alias.CanonicalGuid != Object.Guid || Alias.CanonicalFileId != Object.FileId || Alias.PrefabInstanceIdentity != Instance)) { continue; }
		if (Found && (Found->CanonicalGuid != Alias.CanonicalGuid || Found->CanonicalFileId != Alias.CanonicalFileId ||
			Found->PrefabInstanceIdentity != Alias.PrefabInstanceIdentity)) { return nullptr; }
		Found = &Alias;
	}
	return Found;
}

const FUnityPrefabObjectAliasData* FindComponentOwner(const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabObjectAliasData& Component)
{
	if (const auto* Exact = FindGameObject(Context, Component.AssetGuid, Component.CanonicalGameObject, Component.PrefabInstanceIdentity)) { return Exact; }
	// A component added onto an inherited GameObject owns an object in a deeper
	// placement than the component itself. Its serialized GameObject reference
	// remains an exact alias address; constrain it to this component's placement.
	const FString Address = ReferenceKey(Component.CanonicalGameObject.Guid, Component.CanonicalGameObject.FileId);
	const FUnityPrefabObjectAliasData* Found = nullptr;
	for (const auto& Object : Context.PrefabObjectAliases)
	{
		if (Object.AssetGuid != Component.AssetGuid || Object.Kind != EUnityPrefabObjectKind::GameObject || Object.bAmbiguous || !Object.TargetKeys.Contains(Address)) { continue; }
		if (!Component.PrefabInstanceIdentity.IsEmpty() && Object.PrefabInstanceIdentity != Component.PrefabInstanceIdentity &&
			!Object.PrefabInstanceIdentity.EndsWith(TEXT(">") + Component.PrefabInstanceIdentity, ESearchCase::CaseSensitive)) { continue; }
		if (Found && (Found->CanonicalGuid != Object.CanonicalGuid || Found->CanonicalFileId != Object.CanonicalFileId || Found->PrefabInstanceIdentity != Object.PrefabInstanceIdentity)) { return nullptr; }
		Found = &Object;
	}
	return Found;
}

int32 DistanceBelowAnimator(const FlilToonUnityPackageImportContext& Context, const FUnityPrefabRendererData& Renderer,
	const FUnityPrefabObjectAliasData& AnimatorObject)
{
	const FUnityPrefabObjectAliasData* Node = nullptr;
	for (const auto& Alias : Context.PrefabObjectAliases)
	{
		if (Alias.AssetGuid == Renderer.Source->UnityGuid && Alias.Kind == EUnityPrefabObjectKind::Renderer &&
			Alias.LocalFileId == Renderer.UnityFileId && !Alias.bAmbiguous)
		{
			Node = FindComponentOwner(Context, Alias); break;
		}
	}
	if (!Node && Renderer.bSynthesizedFromModelPrefab)
	{
		// A combined model placement has no serialized Renderer component. Its
		// canonical model root is the exact owner of the receiving Skeleton.
		for (const auto& Alias : Context.PrefabObjectAliases)
		{
			if (Alias.AssetGuid != Renderer.Source->UnityGuid || Alias.Kind != EUnityPrefabObjectKind::GameObject ||
				Alias.CanonicalGuid != Renderer.Mesh.Guid || Alias.PrefabInstanceIdentity != Renderer.PrefabInstanceIdentity ||
				Alias.bAmbiguous || !Alias.bCanonicalParentResolved) { continue; }
			if (Alias.CanonicalParentGameObject.IsValid() && Alias.CanonicalParentGameObject.Guid == Alias.CanonicalGuid &&
				Alias.CanonicalParentPrefabInstanceIdentity == Alias.PrefabInstanceIdentity) { continue; }
			if (Node && Node->CanonicalFileId != Alias.CanonicalFileId) { return INDEX_NONE; }
			Node = &Alias;
		}
	}
	TSet<const FUnityPrefabObjectAliasData*> Visited;
	int32 Distance = 0;
	while (Node && !Visited.Contains(Node))
	{
		if (Node->CanonicalGuid == AnimatorObject.CanonicalGuid && Node->CanonicalFileId == AnimatorObject.CanonicalFileId &&
			Node->PrefabInstanceIdentity == AnimatorObject.PrefabInstanceIdentity) { return Distance; }
		Visited.Add(Node);
		++Distance;
		if (!Node->bCanonicalParentResolved || !Node->CanonicalParentGameObject.IsValid()) { break; }
		Node = FindGameObject(Context, Node->AssetGuid, Node->CanonicalParentGameObject, Node->CanonicalParentPrefabInstanceIdentity);
	}
	return INDEX_NONE;
}
}

struct FUnityAnimationReferenceResolver::FData
{
	struct FRendererOwner
	{
		const FUnityPrefabRendererData* Renderer = nullptr;
		FUnityAnimationAnimatorOwner Binding;
		FString ModelGuid;
		FString DefaultAvatarGuid;
		FString AnimatorAvatarGuid;
		/** The Avatar of the nearest Animator: its own m_Avatar, or the one it inherits from a model Prefab; empty for none. */
		FString EffectiveAvatarGuid;
		int64 NearestAnimatorId = 0;
		bool bHasUniqueAnimator = false;
		TMap<int64, TArray<FString>> BonePaths;
		TLilToonAnimatorNameMap<TArray<FUnityModelRendererSourceIdentity>> RendererPaths;
	};
	struct FPrefab
	{
		FString Guid;
		FString Path;
		TSet<FString> ControllerReferences;
		TSet<FString> VrcControllerReferences;
		TMap<const FUnityPrefabObjectAliasData*, TSet<FString>> VrcControllersByGameObject;
		TMap<int64, FString> AnimatorControllers;
		TArray<FRendererOwner> Renderers;
		TArray<FString> Unresolved;
	};
	TMap<FString, FReferenceNode> Nodes;
	TArray<FString> Controllers;
	TArray<FPrefab> Prefabs;
	bool bTypedInventory = false;
	TMap<FString, TSet<FString>> ClipControllers;
	TMap<FString, FUnityAnimationIKUsage> ClipIKUsage;
	TMap<FString, TArray<FString>> ControllerDiagnostics;
	TMap<FString, TLilToonAnimatorNameMap<TArray<int64>>> ControllerTransforms;
	TMap<FString, TLilToonAnimatorNameMap<TArray<FUnityModelRendererSourceIdentity>>> ControllerRenderers;
};

FUnityAnimationReferenceResolver::FUnityAnimationReferenceResolver(const FlilToonUnityPackageImportContext& Context)
	: Data(MakeUnique<FData>())
{
	auto& Nodes = Data->Nodes;
	auto& Controllers = Data->Controllers;
	if (Context.UnityAnimatorSources)
	{
		Data->bTypedInventory = true;
		for (const auto& Source : Context.UnityAnimatorSources->Controllers)
		{
			const auto& Definition = Context.UnityAnimatorSources->ResolvedControllers.FindChecked(Source.Source.Key());
			const FString ControllerKey = Source.Source.Key();
			FReferenceNode Node; Node.Key = ControllerKey; Node.Guid = Source.Source.Guid; Node.bController = true;
			Nodes.Add(ControllerKey, MoveTemp(Node)); Controllers.Add(ControllerKey);
			Data->ControllerDiagnostics.Add(ControllerKey, Definition.Unresolved);
			auto RegisterMotion = [&](const FlilToonAnimatorObjectRef& Motion)
			{
				if (Motion.IsValid() && !Context.UnityAnimatorSources->Trees.Contains(Motion.Key()))
				{
					Data->ClipControllers.FindOrAdd(Motion.Key()).Add(ControllerKey);
				}
			};
			for (const auto& State : Definition.States) { RegisterMotion(State.Motion); }
			for (const auto& Tree : Definition.Trees) { for (const auto& Child : Tree.Children) { RegisterMotion(Child.Motion); } }
			for (const auto& Layer : Definition.Layers) { for (const auto& Motion : Layer.SyncedMotions) { RegisterMotion(Motion.Replacement); } }
			// Unity reads saved IK goals only in Foot IK states and IK pass layers: record each clip's states and layers.
			TMap<FString, const FlilToonAnimatorState*> States;
			TMap<FString, const FlilToonAnimatorMachine*> Machines;
			TMap<FString, const FlilToonUnityBlendTree*> Trees;
			for (const auto& S : Definition.States) { States.Add(S.Source.Key(), &S); }
			for (const auto& M : Definition.Machines) { Machines.Add(M.Source.Key(), &M); }
			for (const auto& T : Definition.Trees) { Trees.Add(T.Source.Key(), &T); }
			TSet<FString> Layered, ActiveTrees;
			TFunction<void(const FlilToonAnimatorObjectRef&, const FString&, bool, const FString*)> Use =
				[&](const FlilToonAnimatorObjectRef& Motion, const FString& State, bool bFootIK, const FString* IKPassLayer)
			{
				const FString Key = Motion.Key();
				if (!Motion.IsValid() || ActiveTrees.Contains(Key)) { return; }
				if (const auto* Tree = Trees.FindRef(Key))
				{
					ActiveTrees.Add(Key);
					for (const auto& Child : Tree->Children) { Use(Child.Motion, State, bFootIK, IKPassLayer); }
					ActiveTrees.Remove(Key); return;
				}
				auto& Usage = Data->ClipIKUsage.FindOrAdd(Key);
				if (bFootIK) { Usage.FootIKStates.AddUnique(State); }
				else if (!IKPassLayer) { Usage.ExactStates.AddUnique(State); }
				if (IKPassLayer) { Usage.IKPassLayers.AddUnique(*IKPassLayer); }
			};
			for (const auto& Layer : Definition.Layers)
			{
				const FString LayerName = Definition.Name + TEXT("/") + Layer.Name;
				const FString* IKPassLayer = Layer.bIKPass ? &LayerName : nullptr;
				auto UseState = [&](const FlilToonAnimatorState& State, const FlilToonAnimatorObjectRef& Motion)
				{
					Layered.Add(State.Source.Key()); Use(Motion, LayerName + TEXT("/") + State.Name, State.bFootIK, IKPassLayer);
				};
				if (Layer.SyncedLayerIndex != INDEX_NONE)
				{
					// A synced layer plays the source layer's states, with their Foot IK, its own IK pass and only its override
					// motions: Unity plays nothing for a state without one (m_Motions has no entry for it).
					for (const auto& Motion : Layer.SyncedMotions) { if (const auto* State = States.FindRef(Motion.Original.Key())) { UseState(*State, Motion.Replacement); } }
					continue;
				}
				TSet<FString> SeenMachines;
				TFunction<void(const FlilToonAnimatorObjectRef&)> Walk = [&](const FlilToonAnimatorObjectRef& Id)
				{
					const auto* Machine = Machines.FindRef(Id.Key());
					if (!Machine || SeenMachines.Contains(Id.Key())) { return; }
					SeenMachines.Add(Id.Key());
					for (const auto& Child : Machine->States) { if (const auto* State = States.FindRef(Child.Object.Key())) { UseState(*State, State->Motion); } }
					for (const auto& Child : Machine->Machines) { Walk(Child.Object); }
				};
				Walk(Layer.Machine);
			}
			// A state outside every layer's state machines has no known layer; never count it as exact.
			for (const auto& S : Definition.States) { if (!Layered.Contains(S.Source.Key())) { Use(S.Motion, Definition.Name + TEXT("/") + S.Name, true, nullptr); } }
		}
	}
	for (const auto& Entry : Context.Entries)
	{
		if (Data->bTypedInventory || (Entry.Extension != TEXT("controller") && Entry.Extension != TEXT("overridecontroller"))) { continue; }
		TArray<FString> Blocks;
		BytesToString(Entry.AssetBytes).ParseIntoArray(Blocks, TEXT("--- !u!"), true);
		for (const FString& Block : Blocks)
		{
			const bool bController = HasUnityYamlClass(Block, TEXT("AnimatorController")) || HasUnityYamlClass(Block, TEXT("AnimatorOverrideController"));
			if (!bController && !HasUnityYamlClass(Block, TEXT("AnimatorState")) &&
				!HasUnityYamlClass(Block, TEXT("AnimatorStateMachine")) && !HasUnityYamlClass(Block, TEXT("BlendTree"))) { continue; }
			FReferenceNode Node;
			Node.Guid = Entry.UnityGuid; Node.Key = ReferenceKey(Entry.UnityGuid, ParseUnityBlockFileId(Block)); Node.bController = bController;
			const bool bOverride = HasUnityYamlClass(Block, TEXT("AnimatorOverrideController"));
			FString OriginalClip;
			TArray<FString> Lines; Block.ParseIntoArrayLines(Lines);
			for (const FString& Line : Lines)
			{
				const FString Text = Line.TrimStartAndEnd();
				if (Text.StartsWith(TEXT("m_TimeParameterActive:"))) { Node.bTimeParameter = ParseUnityBoolValue(Text, TEXT("m_TimeParameterActive"), false); }
				if (!Text.Contains(TEXT("{fileID:"))) { continue; }
				const auto Ref = ParseUnityObjectRef(Text);
				if (bOverride)
				{
					if (Text.StartsWith(TEXT("- m_OriginalClip:"))) { OriginalClip = ReferenceKey(Ref.Guid.IsEmpty() ? Entry.UnityGuid : Ref.Guid, Ref.FileId); continue; }
					if (Text.StartsWith(TEXT("m_OverrideClip:")))
					{
						// A null override preserves the original motion.
						if (!OriginalClip.IsEmpty() && Ref.FileId != 0) { Node.ClipOverrides.Add(OriginalClip, ReferenceKey(Ref.Guid.IsEmpty() ? Entry.UnityGuid : Ref.Guid, Ref.FileId)); }
						continue;
					}
					if (!Text.StartsWith(TEXT("m_Controller:"))) { continue; }
				}
				if (Ref.FileId != 0) { Node.References.AddUnique(ReferenceKey(Ref.Guid.IsEmpty() ? Entry.UnityGuid : Ref.Guid, Ref.FileId)); }
			}
			if (bController) { Controllers.Add(Node.Key); }
			Nodes.Add(Node.Key, MoveTemp(Node));
		}
	}
	if (Controllers.IsEmpty()) { return; }
	struct FRemovedComponent { FString Placement; FString Address; };
	TArray<FRemovedComponent> RemovedComponents;
	TMap<FString, TArray<FString>> PrefabBlocks;
	for (const auto& Entry : Context.Entries)
	{
		if (Entry.Extension != TEXT("prefab")) { continue; }
		auto& Blocks = PrefabBlocks.Add(Entry.UnityGuid); BytesToString(Entry.AssetBytes).ParseIntoArray(Blocks, TEXT("--- !u!"), true);
		for (const auto& Block : Blocks)
		{
			if (!HasUnityYamlClass(Block, TEXT("PrefabInstance"))) { continue; }
			FUnityYamlRecord Record; Record.Lines = MakeShared<TArray<FString>>(); Block.ParseIntoArrayLines(*Record.Lines); Record.End = Record.Lines->Num();
			const FString SourceGuid = ParseUnityObjectRef(Record.Get(TEXT("m_SourcePrefab"))).Guid;
			const FString Placement = ReferenceKey(Entry.UnityGuid, ParseUnityBlockFileId(Block));
			for (const auto& Item : Record.Child(TEXT("m_Modification")).Array(TEXT("m_RemovedComponents")))
			{
				const auto Ref = ParseUnityObjectRef(Item.Text(Item.Begin));
				if (Ref.FileId) { RemovedComponents.Add({Placement, ReferenceKey(Ref.Guid.IsEmpty() ? SourceGuid : Ref.Guid, Ref.FileId)}); }
			}
		}
	}
	auto IsRemovedComponent = [&](const FUnityPrefabObjectAliasData& Alias)
	{
		TArray<FString> Placements; Alias.PrefabInstanceIdentity.ParseIntoArray(Placements, TEXT(">"));
		return RemovedComponents.ContainsByPredicate([&](const auto& Removed) { return Placements.Contains(Removed.Placement) && Alias.TargetKeys.Contains(Removed.Address); });
	};
	for (const auto& Entry : Context.Entries)
	{
		if (Entry.Extension != TEXT("prefab")) { continue; }
		FData::FPrefab Prefab; Prefab.Guid = Entry.UnityGuid; Prefab.Path = Entry.UnityPath;
		const auto& Blocks = PrefabBlocks.FindChecked(Entry.UnityGuid);
		for (const auto& Alias : Context.PrefabObjectAliases)
		{
			if (Alias.AssetGuid != Entry.UnityGuid || Alias.bAmbiguous || !Alias.AnimatorDescriptor.bPresent || !Alias.AnimatorDescriptor.bCustomize || IsRemovedComponent(Alias)) { continue; }
			const auto* Object = FindComponentOwner(Context, Alias);
			if (!Object) { continue; }
			auto& References = Prefab.VrcControllersByGameObject.FindOrAdd(Object);
			auto RegisterSlots = [&](const TArray<FUnityAnimatorDescriptorSlot>& Slots)
			{
				for (const auto& Slot : Slots)
				{
					if (Slot.bDefault || !Slot.Controller.IsValid()) { continue; }
					const FString Key = ReferenceKey(Slot.Controller.Guid, Slot.Controller.FileId);
					References.Add(Key); Prefab.VrcControllerReferences.Add(Key);
				}
			};
			RegisterSlots(Alias.AnimatorDescriptor.BaseLayers); RegisterSlots(Alias.AnimatorDescriptor.SpecialLayers);
			for (const auto& Diagnostic : Alias.AnimatorDescriptor.Unresolved) { Prefab.Unresolved.AddUnique(Diagnostic); }
		}
		TMap<int64, FUnityObjectRefLite> AnimatorObjects;
		TMap<int64, FString> AnimatorAvatars;
		TMap<int64, const FUnityPrefabObjectAliasData*> EffectiveAnimatorObjects;
		TMap<int64, FUnityAnimationAnimatorOwner> AnimatorBindings;
		int64 NextPlacementId = MIN_int64;
		for (const auto& Block : Blocks)
		{
			if (!HasUnityYamlClass(Block, TEXT("Animator"))) { continue; }
			const int64 Id = ParseUnityBlockFileId(Block);
			TArray<FString> AnimatorLines; Block.ParseIntoArrayLines(AnimatorLines);
			for (const auto& Line : AnimatorLines)
			{
				const FString Text = Line.TrimStartAndEnd();
				if (Text.StartsWith(TEXT("m_GameObject:"))) { AnimatorObjects.Add(Id, ParseUnityObjectRef(Line)); }
				if (Text.StartsWith(TEXT("m_Avatar:"))) { AnimatorAvatars.Add(Id, ParseUnityObjectRef(Line).Guid); }
				if (Text.StartsWith(TEXT("m_Controller:")))
				{
					const auto Ref = ParseUnityObjectRef(Line);
					Prefab.AnimatorControllers.Add(Id, ReferenceKey(Ref.Guid.IsEmpty() ? Entry.UnityGuid : Ref.Guid, Ref.FileId));
				}
			}
		}
		for (const auto& Alias : Context.PrefabObjectAliases)
		{
			if (Alias.AssetGuid != Entry.UnityGuid || Alias.Kind != EUnityPrefabObjectKind::Animator || Alias.bAmbiguous || IsRemovedComponent(Alias)) { continue; }
			const auto* Object = FindComponentOwner(Context, Alias);
			if (!Object) { continue; }
			int64 PlacementId = Alias.LocalFileId;
			const auto* Existing = AnimatorBindings.Find(PlacementId);
			if (!PlacementId || (Existing &&
				(!(Existing->Animator == FlilToonAnimatorObjectRef{Alias.CanonicalGuid, Alias.CanonicalFileId}) || Existing->InstanceIdentity != Alias.PrefabInstanceIdentity)))
			{
				// Internal lookup token only; source GUID/fileID remains unchanged below.
				while (AnimatorObjects.Contains(NextPlacementId)) { ++NextPlacementId; }
				PlacementId = NextPlacementId++;
			}
			EffectiveAnimatorObjects.Add(PlacementId, Object); AnimatorObjects.Add(PlacementId, Alias.CanonicalGameObject);
			auto& Binding = AnimatorBindings.FindOrAdd(PlacementId);
			Binding.Animator = {Alias.CanonicalGuid, Alias.CanonicalFileId}; Binding.InstanceIdentity = Alias.PrefabInstanceIdentity;
			Binding.bApplyRootMotion = Alias.bAnimatorApplyRootMotion;
			if (Alias.bHasAnimatorAvatarOverride) { AnimatorAvatars.Add(PlacementId, Alias.AnimatorAvatarGuid); }
			if (Alias.bHasAnimatorControllerOverride)
			{
				Prefab.AnimatorControllers.Add(PlacementId, ReferenceKey(Alias.AnimatorController.Guid, Alias.AnimatorController.FileId));
			}
		}
		Prefab.ControllerReferences = Prefab.VrcControllerReferences;
		for (const auto& Controller : Prefab.AnimatorControllers)
		{
			if (const auto* Node = Nodes.Find(Controller.Value); Node && Node->bController) { Prefab.ControllerReferences.Add(Controller.Value); }
		}
		if (Prefab.ControllerReferences.IsEmpty()) { continue; }
		for (const auto& Renderer : Context.PrefabRenderers)
		{
			if (Renderer.Source != &Entry) { continue; }
			auto& Owner = Prefab.Renderers.AddDefaulted_GetRef();
			Owner.Renderer = &Renderer;
			Owner.DefaultAvatarGuid = Renderer.AnimatorAvatarGuid;
			if (Context.SkeletalMeshesByGuid.Contains(Renderer.Mesh.Guid)) { Owner.ModelGuid = Renderer.Mesh.Guid; }
			int32 NearestDistance = MAX_int32, NearestCount = 0;
			for (const auto& Pair : AnimatorObjects)
			{
				const auto* Alias = EffectiveAnimatorObjects.FindRef(Pair.Key);
				if (!Alias) { Alias = FindGameObject(Context, Entry.UnityGuid, Pair.Value, FString(), true); }
				const int32 Distance = Alias ? DistanceBelowAnimator(Context, Renderer, *Alias) : INDEX_NONE;
				if (Distance == INDEX_NONE || Distance > NearestDistance) { continue; }
				if (Distance < NearestDistance) { NearestCount = 0; NearestDistance = Distance; }
				++NearestCount; Owner.NearestAnimatorId = Pair.Key;
			}
			Owner.bHasUniqueAnimator = NearestCount == 1;
			if (Owner.bHasUniqueAnimator)
			{
				const FString* Avatar = AnimatorAvatars.Find(Owner.NearestAnimatorId);
				Owner.AnimatorAvatarGuid = Avatar ? *Avatar : FString();
				// An Animator without a serialized m_Avatar (a model Prefab's) has the Avatar the Renderer resolved, or the
				// copied one when its model copies another model's Avatar.
				Owner.EffectiveAvatarGuid = Avatar ? *Avatar : Owner.DefaultAvatarGuid;
				if (!Avatar && Owner.EffectiveAvatarGuid.IsEmpty())
				{
					const auto* Settings = Context.ModelImportSettingsByGuid.Find(Owner.ModelGuid);
					if (Settings && Settings->AvatarSetup == 2 && Settings->SourceAvatar.IsValid()) { Owner.EffectiveAvatarGuid = Settings->SourceAvatar.Guid; }
				}
				Owner.Binding = AnimatorBindings.FindRef(Owner.NearestAnimatorId);
				if (!Owner.Binding.Animator.IsValid()) { Owner.Binding.Animator = {Entry.UnityGuid, Owner.NearestAnimatorId}; }
				const FString Controller = Prefab.AnimatorControllers.FindRef(Owner.NearestAnimatorId);
				if (Prefab.ControllerReferences.Contains(Controller)) { Owner.Binding.ControllerKeys.Add(Controller); }
				const auto* AnimatorObject = EffectiveAnimatorObjects.FindRef(Owner.NearestAnimatorId);
				if (!AnimatorObject) { AnimatorObject = FindGameObject(Context, Entry.UnityGuid, AnimatorObjects.FindChecked(Owner.NearestAnimatorId), FString(), true); }
				if (AnimatorObject)
				{
					if (Context.Options.bImportUnityAnimationClips)
					{
						FString AnimatorPath = AnimatorObject->bHasHierarchyPath ? AnimatorObject->HierarchyPath : AnimatorObject->Path;
						if (!AnimatorObject->bHasHierarchyPath) { AnimatorPath.RemoveFromEnd(TEXT("/GameObject")); }
						// Renderer components need their own identity: non-bone transforms
						// need not have an imported joint and an Animator can contain several FBXs.
						for (const auto& Alias : Context.PrefabObjectAliases)
						{
							if (Alias.AssetGuid != Entry.UnityGuid || Alias.Kind != EUnityPrefabObjectKind::Renderer || Alias.bAmbiguous) { continue; }
							FUnityModelRendererSourceIdentity Identity;
							if (Alias.CanonicalGuid == Owner.ModelGuid)
							{
								if (const auto* Identities = Context.ModelRendererSourceIdentitiesByGuid.Find(Owner.ModelGuid))
								{
									if (const auto* Exact = Identities->Find(Alias.CanonicalFileId)) { Identity = *Exact; }
								}
							}
							else if (Alias.LocalFileId == Renderer.UnityFileId)
							{
								if (const auto* Meshes = Context.ModelMeshUidsBySubassetFileId.Find(Owner.ModelGuid)) { Identity.MeshUid = Meshes->FindRef(Renderer.Mesh.FileId); }
							}
							if (Identity.bAmbiguous || (Identity.MeshUid.IsEmpty() && Identity.ImportedNodeUid.IsEmpty())) { continue; }
							const auto* Object = FindComponentOwner(Context, Alias);
							if (!Object) { continue; }
							FString Path = Object->bHasHierarchyPath ? Object->HierarchyPath : Object->Path;
							if (!Object->bHasHierarchyPath) { Path.RemoveFromEnd(TEXT("/GameObject")); }
							if (Path.Equals(AnimatorPath, ESearchCase::CaseSensitive)) { Path.Reset(); }
							else if (Path.StartsWith(AnimatorPath + TEXT("/"), ESearchCase::CaseSensitive)) { Path.RightChopInline(AnimatorPath.Len() + 1); }
							else { continue; }
							if (auto* Identities = Owner.RendererPaths.Find(Path)) { Identities->Add(Identity); }
							else { Owner.RendererPaths.Add(Path, TArray<FUnityModelRendererSourceIdentity>{Identity}); }
						}
						for (const auto& Transform : Context.PrefabObjectAliases)
						{
							if (Transform.AssetGuid != Entry.UnityGuid || Transform.CanonicalGuid != Owner.ModelGuid ||
								Transform.Kind != EUnityPrefabObjectKind::Transform || Transform.bAmbiguous) { continue; }
							FString Path = Transform.bHasHierarchyPath ? Transform.HierarchyPath : Transform.Path;
							if (!Transform.bHasHierarchyPath) { Path.RemoveFromEnd(TEXT("/Transform")); }
							if (Path.Equals(AnimatorPath, ESearchCase::CaseSensitive)) { Path.Reset(); }
							else if (Path.StartsWith(AnimatorPath + TEXT("/"), ESearchCase::CaseSensitive)) { Path.RightChopInline(AnimatorPath.Len() + 1); }
							else { continue; }
							Owner.BonePaths.FindOrAdd(Transform.CanonicalFileId).AddUnique(Path);
						}
						if (Owner.BonePaths.IsEmpty() && !Renderer.Bones.IsEmpty())
						{
							// Controller ownership makes this table authoritative for every
							// clip path. One unmatched skin Transform must leave only that
							// path unbound, not discard the exact matches of every other bone.
							FString Failure;
							const auto Bones = ResolveUnitySerializedSkinBones(Context, Renderer, Failure, true);
							for (const auto& Bone : Bones)
							{
								const FString& FullPath = Bone.Placed->bHasHierarchyPath ? Bone.Placed->HierarchyPath : Bone.Placed->Path;
								if (FullPath.StartsWith(AnimatorPath + TEXT("/"), ESearchCase::CaseSensitive))
								{
									Owner.BonePaths.FindOrAdd(Bone.Source->CanonicalFileId).AddUnique(FullPath.RightChop(AnimatorPath.Len() + 1));
								}
							}
							if (!Failure.IsEmpty()) { Prefab.Unresolved.AddUnique(TEXT("Serialized skin hierarchy: ") + Failure); }
						}
					}
					const auto* Root = AnimatorObject; TSet<const FUnityPrefabObjectAliasData*> Visited;
					while (Root && Root->CanonicalParentGameObject.IsValid() && !Visited.Contains(Root))
					{
						Visited.Add(Root); Root = FindGameObject(Context, Entry.UnityGuid, Root->CanonicalParentGameObject, Root->CanonicalParentPrefabInstanceIdentity);
					}
					if (Root && !Root->CanonicalParentGameObject.IsValid())
					{
						FString Path = AnimatorObject->bHasHierarchyPath ? AnimatorObject->HierarchyPath : AnimatorObject->Path;
						FString RootPath = Root->bHasHierarchyPath ? Root->HierarchyPath : Root->Path;
						if (!AnimatorObject->bHasHierarchyPath) { Path.RemoveFromEnd(TEXT("/GameObject")); }
						if (!Root->bHasHierarchyPath) { RootPath.RemoveFromEnd(TEXT("/GameObject")); }
						if (Path.Equals(RootPath, ESearchCase::CaseSensitive)) { Owner.Binding.RootPath.Reset(); }
						else if (Path.StartsWith(RootPath + TEXT("/"), ESearchCase::CaseSensitive)) { Owner.Binding.RootPath = Path.RightChop(RootPath.Len() + 1); }
						else { Owner.bHasUniqueAnimator = false; }
					}
					else { Owner.bHasUniqueAnimator = false; }
				}
				for (const auto& Descriptor : Prefab.VrcControllersByGameObject)
				{
					const auto* DescriptorObject = Descriptor.Key;
					if (AnimatorObject && DescriptorObject && AnimatorObject->CanonicalGuid == DescriptorObject->CanonicalGuid &&
						AnimatorObject->CanonicalFileId == DescriptorObject->CanonicalFileId && AnimatorObject->PrefabInstanceIdentity == DescriptorObject->PrefabInstanceIdentity)
					{
						Owner.Binding.ControllerKeys.Append(Descriptor.Value);
					}
				}
			}
		}
		Data->Prefabs.Add(MoveTemp(Prefab));
	}
	for (const auto& Prefab : Data->Prefabs) for (const auto& Owner : Prefab.Renderers)
	{
		if (!Owner.bHasUniqueAnimator) { continue; }
		for (const auto& Controller : Owner.Binding.ControllerKeys)
		{
			auto& Renderers = Data->ControllerRenderers.FindOrAdd(Controller + TEXT("|") + Owner.ModelGuid);
			for (const auto& Pair : Owner.RendererPaths)
			{
				if (auto* Identities = Renderers.Find(Pair.Key)) { Identities->Append(Pair.Value); }
				else { Renderers.Add(Pair.Key, Pair.Value); }
			}
			auto& Paths = Data->ControllerTransforms.FindOrAdd(Controller + TEXT("|") + Owner.ModelGuid);
			for (const auto& Pair : Owner.BonePaths) for (const auto& Path : Pair.Value)
			{
				if (auto* Ids = Paths.Find(Path)) { Ids->AddUnique(Pair.Key); }
				else { Paths.Add(Path, TArray<int64>{Pair.Key}); }
			}
		}
	}
}

FUnityAnimationReferenceResolver::~FUnityAnimationReferenceResolver() = default;

bool FUnityAnimationReferenceResolver::ResolveClipTransform(const FUnityAnimationClipData& Clip,
	const FString& ModelGuid, const FString& Path, TArray<int64>& OutFileIds) const
{
	OutFileIds.Reset();
	if (!Clip.Source || !Data->bTypedInventory) { return false; }
	const auto* Controllers = Data->ClipControllers.Find(ReferenceKey(Clip.Source->UnityGuid, Clip.FileId));
	if (!Controllers || Controllers->IsEmpty()) { return false; }
	for (const auto& Controller : *Controllers)
	{
		if (const auto* Paths = Data->ControllerTransforms.Find(Controller + TEXT("|") + ModelGuid))
		{
			if (const auto* Ids = Paths->Find(Path)) { for (int64 Id : *Ids) { OutFileIds.AddUnique(Id); } }
		}
	}
	return true;
}

bool FUnityAnimationReferenceResolver::ResolveClipRenderers(const FUnityAnimationClipData& Clip,
	const FString& ModelGuid, const FString& Path, TArray<FUnityModelRendererSourceIdentity>& Out) const
{
	Out.Reset();
	if (!Clip.Source || !Data->bTypedInventory) { return false; }
	const auto* Controllers = Data->ClipControllers.Find(ReferenceKey(Clip.Source->UnityGuid, Clip.FileId));
	if (!Controllers || Controllers->IsEmpty()) { return false; }
	for (const auto& Controller : *Controllers)
	{
		if (const auto* Paths = Data->ControllerRenderers.Find(Controller + TEXT("|") + ModelGuid))
		{
			if (const auto* Identities = Paths->Find(Path)) { Out.Append(*Identities); }
		}
	}
	return true;
}

bool FUnityAnimationReferenceResolver::ResolveAnimatorOwner(const FUnityPrefabRendererData& Renderer, FUnityAnimationAnimatorOwner& Out) const
{
	for (const auto& Prefab : Data->Prefabs)
	{
		for (const auto& Owner : Prefab.Renderers)
		{
			if (Owner.Renderer == &Renderer && Owner.bHasUniqueAnimator) { Out = Owner.Binding; return true; }
		}
	}
	return false;
}

FUnityAnimationReferenceTargets FUnityAnimationReferenceResolver::Resolve(const FUnityAnimationClipData& Clip) const
{
	FUnityAnimationReferenceTargets Result;
	if (!Clip.Source) { return Result; }
	ResolveOwners(CollectControllers(Clip, Result), Result);
	return Result;
}

bool FUnityAnimationReferenceResolver::ResolveClipAnimatorAvatars(const FUnityAnimationClipData& Clip, const FString& ModelGuid, TSet<FString>& OutAvatarGuids) const
{
	OutAvatarGuids.Reset();
	if (!Clip.Source) { return false; }
	FUnityAnimationReferenceTargets Scratch;
	const TSet<FString> Controllers = CollectControllers(Clip, Scratch);
	for (const auto& Prefab : Data->Prefabs)
	{
		for (const auto& Owner : Prefab.Renderers)
		{
			if (!Owner.bHasUniqueAnimator || !Owner.ModelGuid.Equals(ModelGuid, ESearchCase::IgnoreCase)) { continue; }
			bool bPlays = false;
			for (const auto& Key : Owner.Binding.ControllerKeys) { bPlays |= Controllers.Contains(Key); }
			if (bPlays) { OutAvatarGuids.Add(Owner.EffectiveAvatarGuid.ToLower()); }
		}
	}
	return !OutAvatarGuids.IsEmpty();
}

TSet<FString> FUnityAnimationReferenceResolver::CollectControllers(const FUnityAnimationClipData& Clip, FUnityAnimationReferenceTargets& Result) const
{
	const auto& Nodes = Data->Nodes;
	const auto& Controllers = Data->Controllers;
	const FString ClipKey = ReferenceKey(Clip.Source->UnityGuid, Clip.FileId);
	TSet<FString> ReferencingControllers;
	if (Data->bTypedInventory)
	{
		if (const auto* References = Data->ClipControllers.Find(ClipKey))
		{
			ReferencingControllers = *References;
			for (const auto& Controller : *References)
			{
				Result.ReferencePaths.Add(Controller + TEXT(" -> ") + ClipKey);
				// Foot IK / IK pass lines name every such state in the Controller; ResolveIKUsage reports this clip's own use.
				if (const auto* Diagnostics = Data->ControllerDiagnostics.Find(Controller))
				{
					for (const FString& Diagnostic : *Diagnostics)
					{
						if (!Diagnostic.StartsWith(UnityFootIKDiagnostic) && !Diagnostic.StartsWith(UnityIKPassDiagnostic)) { Result.Unresolved.Add(Diagnostic); }
					}
				}
			}
		}
	}
	for (const FString& Controller : Controllers)
	{
		if (Data->bTypedInventory) { break; }
		TSet<FString> Visiting;
		TMap<FString, bool> AcyclicResults;
		uint64 CycleSerial = 0;
		TArray<FString> Paths, Unresolved;
		TFunction<bool(const FString&, const TMap<FString, FString>&)> Visit;
		Visit = [&](const FString& Key, const TMap<FString, FString>& Overrides)
		{
			const auto* Node = Nodes.Find(Key);
			if (!Node)
			{
				const FString* Replacement = Overrides.Find(Key);
				const bool bMatches = (Replacement ? *Replacement : Key) == ClipKey;
				if (bMatches && Replacement) { Paths.AddUnique(Key + TEXT(" -> ") + *Replacement); }
				return bMatches;
			}
			if (Visiting.Contains(Key)) { ++CycleSerial; return false; }
			// Shared state/BlendTree subgraphs need only one visit. Keep cyclic
			// traversal and override environments uncached to preserve their context.
			if (Overrides.IsEmpty())
			{
				if (const bool* Cached = AcyclicResults.Find(Key)) { return *Cached; }
			}
			const uint64 InitialCycleSerial = CycleSerial;
			Visiting.Add(Key);
			TMap<FString, FString> EffectiveOverrides = Overrides;
			for (const auto& Pair : Node->ClipOverrides)
			{
				if (!EffectiveOverrides.Contains(Pair.Key)) { EffectiveOverrides.Add(Pair); }
			}
			bool bFound = false;
			for (const FString& Ref : Node->References)
			{
				if (Visit(Ref, EffectiveOverrides))
				{
					bFound = true; Paths.AddUnique(Key + TEXT(" -> ") + Ref);
				}
			}
			Visiting.Remove(Key);
			if (bFound && Node->bTimeParameter) { Unresolved.AddUnique(TEXT("Controller time-parameter playback is deferred: ") + Key); }
			if (Overrides.IsEmpty() && CycleSerial == InitialCycleSerial) { AcyclicResults.Add(Key, bFound); }
			return bFound;
		};
		if (!Visit(Controller, {})) { continue; }
		ReferencingControllers.Add(Controller);
		for (const auto& Path : Paths) { Result.ReferencePaths.AddUnique(Path); }
		for (const auto& Diagnostic : Unresolved) { Result.Unresolved.AddUnique(Diagnostic); }
	}
	return ReferencingControllers;
}

FUnityAnimationIKUsage FUnityAnimationReferenceResolver::ResolveIKUsage(const FUnityAnimationClipData& Clip) const
{
	FUnityAnimationIKUsage Result;
	if (const auto* Usage = Clip.Source ? Data->ClipIKUsage.Find(ReferenceKey(Clip.Source->UnityGuid, Clip.FileId)) : nullptr) { Result = *Usage; }
	Result.bAnalyzed = Data->bTypedInventory;
	return Result;
}

FUnityAnimationReferenceTargets FUnityAnimationReferenceResolver::ResolveController(const FString& Guid, int64 FileId) const
{
	FUnityAnimationReferenceTargets Result;
	const FString Key = ReferenceKey(Guid, FileId);
	if (const auto* Diagnostics = Data->ControllerDiagnostics.Find(Key)) { Result.Unresolved = *Diagnostics; }
	ResolveOwners({Key}, Result);
	return Result;
}

TMap<int64, TArray<FString>> FUnityAnimationReferenceResolver::ResolveControllerBonePaths(
	const FlilToonAnimatorObjectRef& Controller, const FString& ModelGuid) const
{
	TMap<int64, TArray<FString>> Result;
	for (const auto& Prefab : Data->Prefabs)
	{
		for (const auto& Owner : Prefab.Renderers)
		{
			if (!Owner.bHasUniqueAnimator || Owner.ModelGuid != ModelGuid || !Owner.Binding.ControllerKeys.Contains(Controller.Key())) { continue; }
			for (const auto& Pair : Owner.BonePaths) { for (const auto& Path : Pair.Value) { Result.FindOrAdd(Pair.Key).AddUnique(Path); } }
		}
	}
	return Result;
}

void FUnityAnimationReferenceResolver::ResolveOwners(const TSet<FString>& ReferencingControllers, FUnityAnimationReferenceTargets& Result) const
{
	for (const auto& Prefab : Data->Prefabs)
	{
		bool bReferencesClipController = false;
		for (const auto& Key : Prefab.ControllerReferences) { bReferencesClipController |= ReferencingControllers.Contains(Key); }
		if (!bReferencesClipController) { continue; }
		Result.bHasPrefabOwner = true; Result.PrefabGuids.Add(Prefab.Guid);
		for (const auto& Diagnostic : Prefab.Unresolved) { Result.Unresolved.AddUnique(Diagnostic); }
		TSet<FString> Avatars, Models;
		for (const auto& Owner : Prefab.Renderers)
		{
			bool bMatches = false;
			for (const auto& Key : Owner.Binding.ControllerKeys) { bMatches |= ReferencingControllers.Contains(Key); }
			if (!Owner.bHasUniqueAnimator || !bMatches) { continue; }
			const FString& Avatar = Owner.AnimatorAvatarGuid;
			if (!Avatar.IsEmpty()) { Avatars.Add(Avatar); }
			if (!Owner.ModelGuid.IsEmpty()) { Models.Add(Owner.ModelGuid); }
		}
		if (!Models.IsEmpty())
		{
			// Avatar copies retain the receiving model's Skeleton.
			Result.ModelGuids.Append(Models);
			if (!Avatars.IsEmpty()) { Result.ReferencePaths.AddUnique(Prefab.Guid + TEXT(" -> ") + *Avatars.CreateConstIterator()); }
		}
		else { Result.Unresolved.AddUnique(TEXT("Controller owner has no unique Animator Avatar: ") + Prefab.Path); }
	}
}
