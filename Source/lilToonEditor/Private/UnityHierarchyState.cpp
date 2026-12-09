#include "UnityHierarchyState.h"
#include "UnityPackageImportContext.h"
#include "UnityPrefabParser.h"
#include "UnityYamlRecord.h"
#include "UnitySceneLights.h"
#include "UnitySecondaryMotionSchema.h"

namespace
{
FUnityYamlRecord Record(const FString& Block)
{
	TSharedPtr<TArray<FString>> Lines = MakeShared<TArray<FString>>();
	SplitUnityYamlLogicalLines(Block, *Lines);
	return {Lines, 0, Lines->Num(), 2, false};
}

FUnityObjectRefLite ReadRef(const FUnityYamlRecord& R, const TCHAR* Property = nullptr)
{
	const int32 Start = Property ? R.Find(Property) : R.Begin;
	if (Start == INDEX_NONE || Start >= R.End) { return {}; }
	FString Text = R.Text(Start);
	for (int32 I = Start + 1; Text.Contains(TEXT("{")) && !Text.Contains(TEXT("}")) && I < R.End; ++I)
	{
		Text += R.Text(I);
	}
	return ParseUnityObjectRef(Text);
}

void Qualify(FUnityObjectRefLite& Ref, const FString& Guid)
{
	if (Ref.FileId && Ref.Guid.IsEmpty()) { Ref.Guid = Guid; }
}

template <typename ValueType>
const ValueType* FindByGuid(const TMap<FString, ValueType>& Map, const FString& Guid)
{
	if (const ValueType* Exact = Map.Find(Guid)) { return Exact; }
	for (const auto& Pair : Map)
	{
		if (Pair.Key.Equals(Guid, ESearchCase::IgnoreCase)) { return &Pair.Value; }
	}
	return nullptr;
}

/**
 * A ModelPrefab node Renderer draws the mesh its final m_Mesh names. When a
 * Prefab modification (or a removed MeshFilter) makes that None or another
 * mesh, the node's own geometry in the imported model is not drawn.
 */
void MarkUnityModelRendererMeshReplacement(const FlilToonUnityPackageImportContext& Context, FUnityPrefabObjectAliasData& Alias)
{
	Alias.bSourceMeshReplaced = false;
	if (!Alias.bHasMeshReference || Alias.CanonicalFileId == 0 || Alias.CanonicalGuid.IsEmpty())
	{
		return;
	}
	const auto* Identities = FindByGuid(Context.ModelRendererSourceIdentitiesByGuid, Alias.CanonicalGuid);
	const FUnityModelRendererSourceIdentity* Own = Identities ? Identities->Find(Alias.CanonicalFileId) : nullptr;
	if (!Own || Own->bAmbiguous || Own->MeshUid.IsEmpty())
	{
		// Not a model node Renderer (or its own mesh is unknown).
		return;
	}
	if (!Alias.MeshReference.IsValid())
	{
		Alias.bSourceMeshReplaced = true;
		return;
	}
	if (!Alias.MeshReference.Guid.Equals(Alias.CanonicalGuid, ESearchCase::IgnoreCase))
	{
		Alias.bSourceMeshReplaced = true;
		return;
	}
	const auto* MeshUids = FindByGuid(Context.ModelMeshUidsBySubassetFileId, Alias.CanonicalGuid);
	const FString* Referenced = MeshUids ? MeshUids->Find(Alias.MeshReference.FileId) : nullptr;
	// An unresolved fileID keeps the node's geometry rather than hiding it on a guess.
	Alias.bSourceMeshReplaced = Referenced && !Referenced->Equals(Own->MeshUid, ESearchCase::CaseSensitive);
}
}

FString UnityHierarchyObjectKey(const FString& AssetGuid, const FUnityObjectRefLite& Object, const FString& Instance)
{
	return AssetGuid + TEXT("|") + MakeUnityPrefabTargetKey(Object) + TEXT("|") + Instance;
}

void CaptureUnityHierarchyReferences(FUnityPrefabObjectAliasData& Object, const FString& Block)
{
	if (Object.Kind == EUnityPrefabObjectKind::Light) { CaptureUnityLightProperties(Object, Block); }
	const auto R = Record(Block);
	Object.bHasMeshReference = R.Find(TEXT("m_Mesh")) != INDEX_NONE;
	if (Object.bHasMeshReference) { Object.MeshReference = ReadRef(R, TEXT("m_Mesh")); Qualify(Object.MeshReference, Object.AssetGuid); }
	Object.bHasBoneReferences = R.Find(TEXT("m_Bones")) != INDEX_NONE;
	for (const auto& Item : R.Array(TEXT("m_Bones")))
	{
		auto Ref = ReadRef(Item); Qualify(Ref, Object.AssetGuid); Object.BoneReferences.Add(Ref);
	}
	Object.bHasRootBoneReference = R.Find(TEXT("m_RootBone")) != INDEX_NONE;
	if (Object.bHasRootBoneReference) { Object.RootBoneReference = ReadRef(R, TEXT("m_RootBone")); Qualify(Object.RootBoneReference, Object.AssetGuid); }
}

void CaptureUnityPrefabStructuralOverrides(FUnityPrefabVariantData& Variant, const FString& Block)
{
	const auto R = Record(Block).Child(TEXT("m_Modification"));
	for (const TCHAR* Key : {TEXT("m_RemovedGameObjects"), TEXT("m_RemovedComponents")})
	{
		for (const auto& Item : R.Array(Key))
		{
			auto Ref = ReadRef(Item); Qualify(Ref, Variant.SourcePrefabGuid); Variant.RemovedObjects.Add(Ref);
		}
	}
	for (const auto& Item : R.Array(TEXT("m_Modifications")))
	{
		const FString Property = Item.Get(TEXT("propertyPath"));
		if (IsUnityLightProperty(Property))
		{
			auto& Override = Variant.LightOverrides.AddDefaulted_GetRef();
			Override.Target = ReadRef(Item, TEXT("target")); Qualify(Override.Target, Variant.SourcePrefabGuid);
			Override.Property = Property;
			Override.Value = Property == TEXT("m_Cookie") || Property == TEXT("m_Flare")
				? Item.Get(TEXT("objectReference")) : Item.Get(TEXT("value"));
		}
		if (IsUnitySecondaryMotionPropertyPath(Property))
		{
			auto& Override = Variant.SecondaryMotionOverrides.AddDefaulted_GetRef();
			Override.Target = ReadRef(Item, TEXT("target")); Qualify(Override.Target, Variant.SourcePrefabGuid);
			Override.Property = Property;
			Override.Value = Item.Get(TEXT("value"));
			Override.Reference = ReadRef(Item, TEXT("objectReference"));
			Qualify(Override.Reference, Variant.Source->UnityGuid);
		}
		if (Property != TEXT("m_Mesh") && Property != TEXT("m_RootBone") &&
			Property != TEXT("m_Bones.Array.size") && !Property.StartsWith(TEXT("m_Bones.Array.data["))) { continue; }
		auto& Override = Variant.ReferenceOverrides.AddDefaulted_GetRef();
		Override.Target = ReadRef(Item, TEXT("target")); Qualify(Override.Target, Variant.SourcePrefabGuid);
		Override.Property = Property;
		Override.Reference = ReadRef(Item, TEXT("objectReference"));
		Qualify(Override.Reference, Variant.Source->UnityGuid);
		Override.ArraySize = Item.Int(TEXT("value"), -1);
	}
}

void ApplyUnityPrefabStructuralOverrides(const FUnityPrefabVariantData& Variant,
	const TArray<FUnityPrefabObjectAliasData>& Sources, int32 SourceIndex, FUnityPrefabObjectAliasData& Alias)
{
	// Prefer the immediate source address; inherited addresses are accepted only
	// when they identify a single object inside this placed source.
	auto ResolvesToThis = [&](const FUnityObjectRefLite& Target)
	{
		const FString Key = MakeUnityPrefabTargetKey(Target);
		int32 Match = INDEX_NONE;
		for (int32 I = 0; I < Sources.Num(); ++I)
		{
			if (Target.Guid == Variant.SourcePrefabGuid && Sources[I].LocalFileId == Target.FileId) { return I == SourceIndex; }
			if (Sources[I].TargetKeys.Contains(Key))
			{
				if (Match != INDEX_NONE) { return false; }
				Match = I;
			}
		}
		return Match == SourceIndex;
	};
	for (const auto& Ref : Variant.RemovedObjects) { if (ResolvesToThis(Ref)) { Alias.bRemoved = true; } }
	if (Alias.Kind == EUnityPrefabObjectKind::Light)
	{
		for (const auto& Override : Variant.LightOverrides)
		{
			if (ResolvesToThis(Override.Target)) { Alias.LightProperties.Add(Override.Property, Override.Value); }
		}
	}
	if (Alias.SecondaryMotion.bPresent)
	{
		// Most retained modifications target other objects; check the cheap address match first.
		const auto& Source = Sources[SourceIndex];
		for (const auto& Override : Variant.SecondaryMotionOverrides)
		{
			const bool bAddressed = (Override.Target.Guid == Variant.SourcePrefabGuid && Source.LocalFileId == Override.Target.FileId) ||
				Source.TargetKeys.Contains(MakeUnityPrefabTargetKey(Override.Target));
			if (bAddressed && ResolvesToThis(Override.Target)) { ApplyUnitySecondaryMotionOverride(Alias.SecondaryMotion, Override); }
		}
	}
	for (const auto& Override : Variant.ReferenceOverrides)
	{
		if (!ResolvesToThis(Override.Target)) { continue; }
		if (Override.Property == TEXT("m_Mesh")) { Alias.bHasMeshReference = true; Alias.MeshReference = Override.Reference; }
		else if (Override.Property == TEXT("m_RootBone")) { Alias.bHasRootBoneReference = true; Alias.RootBoneReference = Override.Reference; }
		else if (Override.Property == TEXT("m_Bones.Array.size"))
		{
			// Keep the renderer so mesh binding reports the malformed skin instead
			// of silently treating invalid input as a user-authored deletion.
			if (Override.ArraySize < 0 || Override.ArraySize > 65535)
			{
				Alias.bHasBoneReferences = true; Alias.BoneReferences.Reset(); continue;
			}
			const auto Last = Alias.BoneReferences.IsEmpty() ? FUnityObjectRefLite() : Alias.BoneReferences.Last();
			const int32 OldSize = Alias.BoneReferences.Num();
			Alias.BoneReferences.SetNum(Override.ArraySize); Alias.bHasBoneReferences = true;
			for (int32 I = OldSize; I < Override.ArraySize; ++I) { Alias.BoneReferences[I] = Last; }
		}
		else
		{
			const int32 Index = ParseUnityArrayDataIndex(Override.Property);
			if (Alias.BoneReferences.IsValidIndex(Index)) { Alias.BoneReferences[Index] = Override.Reference; Alias.bHasBoneReferences = true; }
		}
	}
}

void RemapUnityHierarchyReferences(FUnityPrefabObjectAliasData& Alias, const FString& SourceGuid,
	const FString& DestinationGuid, const TMap<int64, int64>& LocalIds)
{
	auto Remap = [&](FUnityObjectRefLite& Ref)
	{
		if (Ref.Guid == SourceGuid && Ref.FileId)
		{
			// Only hierarchy objects are remapped; an embedded Mesh subasset stays
			// in its owning asset namespace when it is absent from LocalIds.
			if (const int64* Id = LocalIds.Find(Ref.FileId)) { Ref.Guid = DestinationGuid; Ref.FileId = *Id; }
		}
	};
	Remap(Alias.MeshReference); Remap(Alias.RootBoneReference);
	for (auto& Ref : Alias.BoneReferences) { Remap(Ref); }
	Alias.SecondaryMotion.Fields.ForEachReference(Remap);
}

void FinalizeUnityHierarchyState(FlilToonUnityPackageImportContext& Context)
{
	auto& Objects = Context.PrefabObjectAliases;
	TMap<FString, int32> LocalGameObjects;
	for (int32 I = 0; I < Objects.Num(); ++I)
	{
		const auto& A = Objects[I];
		if (!A.bAmbiguous && A.Kind == EUnityPrefabObjectKind::GameObject) { LocalGameObjects.Add(MakeUnityPrefabTargetKey(A.AssetGuid, A.LocalFileId), I); }
	}
	// Added components may name a stripped owning GameObject. Resolve that
	// serialized address before joining canonical hierarchy identities.
	for (auto& A : Objects)
	{
		auto ResolveOwner = [&](FUnityObjectRefLite& Ref, FString& Instance)
		{
			TSet<FString> Seen;
			while (Ref.IsValid())
			{
				const FString Address = MakeUnityPrefabTargetKey(Ref);
				if (Seen.Contains(Address)) { A.bAmbiguous = true; break; } Seen.Add(Address);
				const int32* Index = LocalGameObjects.Find(Address); if (!Index) { break; }
				const auto& Owner = Objects[*Index];
				if (Owner.CanonicalGameObject.Guid == Ref.Guid && Owner.CanonicalGameObject.FileId == Ref.FileId) { break; }
				if (Ref.Guid == A.AssetGuid) { Instance = Owner.PrefabInstanceIdentity; }
				else if (!Owner.PrefabInstanceIdentity.IsEmpty()) { Instance = Owner.PrefabInstanceIdentity + (Instance.IsEmpty() ? FString() : TEXT(">") + Instance); }
				Ref = Owner.CanonicalGameObject;
			}
		};
		if (A.Kind != EUnityPrefabObjectKind::GameObject) { ResolveOwner(A.CanonicalGameObject, A.PrefabInstanceIdentity); }
		else { ResolveOwner(A.CanonicalParentGameObject, A.CanonicalParentPrefabInstanceIdentity); }
	}
	TMap<FString, int32> GameObjects, Transforms, Filters;
	TSet<FString> AmbiguousTransforms;
	for (int32 I = 0; I < Objects.Num(); ++I)
	{
		const auto& A = Objects[I];
		if (A.bAmbiguous) { continue; }
		const FString Key = UnityHierarchyObjectKey(A.AssetGuid, A.CanonicalGameObject, A.PrefabInstanceIdentity);
		if (A.Kind == EUnityPrefabObjectKind::GameObject) { GameObjects.Add(Key, I); }
		else if (A.Kind == EUnityPrefabObjectKind::Transform)
		{
			if (Transforms.Contains(Key)) { AmbiguousTransforms.Add(Key); }
			else { Transforms.Add(Key, I); }
		}
		else if (A.Kind == EUnityPrefabObjectKind::MeshFilter) { Filters.Add(Key, I); }
	}
	TArray<uint8> Status; Status.SetNumZeroed(Objects.Num());
	TFunction<bool(int32, int32)> Removed = [&](int32 Index, int32 Depth)
	{
		auto& A = Objects[Index];
		if (Status[Index] == 2) { return A.bRemoved; }
		if (Status[Index] == 1 || Depth > 512) { A.bRemoved = true; return true; }
		Status[Index] = 1;
		const bool bGO = A.Kind == EUnityPrefabObjectKind::GameObject;
		const auto Ref = bGO ? A.CanonicalParentGameObject : A.CanonicalGameObject;
		const FString Instance = bGO ? A.CanonicalParentPrefabInstanceIdentity : A.PrefabInstanceIdentity;
		if (const int32* Parent = GameObjects.Find(UnityHierarchyObjectKey(A.AssetGuid, Ref, Instance)))
		{
			A.bRemoved |= Removed(*Parent, Depth + 1);
		}
		Status[Index] = 2;
		return A.bRemoved;
	};
	for (int32 I = 0; I < Objects.Num(); ++I)
	{
		auto& A = Objects[I]; Removed(I, 0);
		if (A.bRemoved)
		{
			A.bActive = false; A.bHasActiveOverride = true; A.bHasPrefabActiveOverride = true;
			A.bRendererEnabled = false; A.bHasRendererEnabledOverride = true; A.bHasPrefabRendererEnabledOverride = true;
		}
		if (A.Kind == EUnityPrefabObjectKind::Transform)
		{
			const FString Key = UnityHierarchyObjectKey(A.AssetGuid, A.CanonicalGameObject, A.PrefabInstanceIdentity);
			if (const int32* GO = GameObjects.Find(Key))
			{
				const auto& G = Objects[*GO];
				const FString ParentKey = UnityHierarchyObjectKey(A.AssetGuid, G.CanonicalParentGameObject, G.CanonicalParentPrefabInstanceIdentity);
				const int32* Parent = Transforms.Find(ParentKey);
				A.bHasSerializedParentTransform = G.bCanonicalParentResolved && (!G.CanonicalParentGameObject.IsValid() || (Parent && !AmbiguousTransforms.Contains(ParentKey)));
				A.SerializedParentTransformFileId = Parent && A.bHasSerializedParentTransform ? Objects[*Parent].LocalFileId : 0;
				A.PlacementParentTransformFileId = 0;
				if (A.Name.IsEmpty()) { A.Name = G.Name; }
			}
		}
		else if (A.Kind == EUnityPrefabObjectKind::Renderer && !A.bHasMeshReference)
		{
			if (const int32* Filter = Filters.Find(UnityHierarchyObjectKey(A.AssetGuid, A.CanonicalGameObject, A.PrefabInstanceIdentity)))
			{
				const auto& F = Objects[*Filter];
				A.bHasMeshReference = F.bHasMeshReference; A.MeshReference = F.bRemoved ? FUnityObjectRefLite() : F.MeshReference;
			}
		}
		if (A.Kind == EUnityPrefabObjectKind::Renderer && !A.bAmbiguous)
		{
			MarkUnityModelRendererMeshReplacement(Context, A);
		}
	}
}

void ApplyUnityHierarchyStateToRenderers(FlilToonUnityPackageImportContext& Context)
{
	TMap<FString, const FUnityPrefabObjectAliasData*> ById, Transforms;
	for (const auto& A : Context.PrefabObjectAliases)
	{
		if (A.bAmbiguous) { continue; }
		ById.Add(MakeUnityPrefabTargetKey(A.AssetGuid, A.LocalFileId), &A);
		if (A.Kind == EUnityPrefabObjectKind::Transform)
		{
			Transforms.Add(UnityHierarchyObjectKey(A.AssetGuid, A.CanonicalGameObject, A.PrefabInstanceIdentity), &A);
		}
	}
	for (auto& R : Context.PrefabRenderers)
	{
		if (!R.Source || R.bSynthesizedFromModelPrefab) { continue; }
		const auto* const* Found = ById.Find(MakeUnityPrefabTargetKey(R.Source->UnityGuid, R.UnityFileId));
		if (!Found || (*Found)->Kind != EUnityPrefabObjectKind::Renderer) { continue; }
		const auto& A = **Found;
		R.bRemoved = A.bRemoved;
		if (R.bRemoved)
		{
			R.bHasResolvedFinalVisibility = true;
		}
		R.PrefabInstanceIdentity = A.PrefabInstanceIdentity;
		if (A.bHasResolvedHierarchyActive) { R.bActive = A.bHierarchyActive; }
		R.bRendererEnabled = A.bRendererEnabled;
		if (A.bHasMeshReference) { R.Mesh = A.MeshReference; }
		if (A.bHasBoneReferences) { R.Bones = A.BoneReferences; }
		if (A.bHasRootBoneReference) { R.RootBone = A.RootBoneReference; }
		if (const auto* const* Transform = Transforms.Find(UnityHierarchyObjectKey(A.AssetGuid, A.CanonicalGameObject, A.PrefabInstanceIdentity)))
		{
			R.TransformFileId = (*Transform)->LocalFileId;
		}
	}
	// A combined FBX still needs the removed section's identity to mask its
	// triangles. Removing that inventory row would restore the mesh baseline.
	Context.PrefabRenderers.RemoveAll([](const auto& R) { return R.bRemoved && !R.bModelPrefabRendererSection; });
	SynthesizeUnityModelRendererMeshOverrides(Context);
}
