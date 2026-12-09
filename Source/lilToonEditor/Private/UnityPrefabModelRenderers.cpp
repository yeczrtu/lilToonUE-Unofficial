#include "UnityPrefabParser.h"

#include "UnityFbxAssetImporter.h"
#include "UnityModelMetaParser.h"
#include "UnityPackageArchiveReader.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPrefabEffectiveState.h"
#include "UnityYamlPrimitives.h"
#include "Misc/Paths.h"

#include <initializer_list>

#include "UnityPrefabInternal.h"

void InitializeUnityModelPrefabRootTransformIdentity(
	FUnityPrefabRendererData& Renderer,
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabVariantData& Variant)
{
	int64 RootTransformFileId = 0;
	if (!FindUnityModelPrefabRootTransformTarget(Context, Variant.SourcePrefabGuid, RootTransformFileId))
	{
		return;
	}
	Renderer.PrefabRootTransformFileId = RootTransformFileId;
	Renderer.bHasPrefabRootDefaultTransform = true;
	Renderer.PrefabRootDefaultPosition = FVector::ZeroVector;
	Renderer.PrefabRootDefaultRotation = FVector4(0.0, 0.0, 0.0, 1.0);
	Renderer.PrefabRootDefaultScale = FVector::OneVector;
	AddUnityPrefabTargetKey(
		Renderer.PrefabRootTransformTargetKeys,
		Variant.SourcePrefabGuid,
		RootTransformFileId);
}

FString ResolveUnityModelPrefabAnimatorAvatarGuid(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabVariantData& Variant)
{
	// A locally serialized hierarchy-root Animator belongs to the outer prefab
	// and is the prefab-wide primary signal. A nested model's 9500000 override
	// must not replace it.
	if (Variant.bHasLocalRootAnimatorAvatar)
	{
		return Variant.AnimatorAvatarGuid;
	}

	if (const FUnityModelImportSettings* Settings = Context.ModelImportSettingsByGuid.Find(Variant.SourcePrefabGuid))
	{
		const bool bCreatesAvatarFromThisModel =
			Settings->bHasAvatarSetup
				? Settings->AvatarSetup == 1
				: Settings->bHasAnimationType && Settings->AnimationType == 3;
		if (bCreatesAvatarFromThisModel)
		{
			return Variant.SourcePrefabGuid;
		}
	}
	return FString();
}

void ApplyUnityModelPrefabRootAnimatorIdentity(
	FUnityPrefabRendererData& Renderer,
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabVariantData& Variant,
	const FUnityPackageFileEntry& Entry)
{
	Renderer.AnimatorAvatarGuid = ResolveUnityModelPrefabAnimatorAvatarGuid(Context, Variant);
	if (Variant.bHasLocalRootAnimatorAvatar)
	{
		Renderer.RootAnimatorComponentFileId = Variant.LocalRootAnimatorComponentFileId;
		AddUnityPrefabTargetKey(
			Renderer.RootAnimatorTargetKeys,
			Entry.UnityGuid,
			Variant.LocalRootAnimatorComponentFileId);
		return;
	}

	Renderer.RootAnimatorComponentFileId = UnityImportedModelAnimatorComponentFileId;
	AddUnityPrefabTargetKey(
		Renderer.RootAnimatorTargetKeys,
		Variant.SourcePrefabGuid,
		UnityImportedModelAnimatorComponentFileId);
	AddUnityPrefabTargetKey(
		Renderer.RootAnimatorTargetKeys,
		Entry.UnityGuid,
		UnityImportedModelAnimatorComponentFileId);
}

bool SynthesizeUnityModelPrefabRendererForVariant(
	FlilToonUnityPackageImportContext& Context,
	FUnityPackageFileEntry& Entry,
	const FUnityPrefabVariantData& Variant,
	bool bPrefabHasAvatarDescriptor)
{
	const FString PrefabInstanceIdentity = AppendUnityPrefabInstanceIdentity(
		FString(),
		Entry.UnityGuid,
		Variant.PrefabInstanceFileId);
	if (Variant.Source != &Entry ||
		Variant.PrefabInstanceFileId == 0 ||
		PrefabInstanceIdentity.IsEmpty() ||
		!IsUnityModelSourceGuidForPrefabSynthesis(Context, Variant.SourcePrefabGuid))
	{
		return false;
	}

	FUnityPrefabRendererData Renderer;
	Renderer.Source = &Entry;
	Renderer.Name = Variant.Name.IsEmpty() ? FPaths::GetBaseFilename(Entry.UnityPath) : Variant.Name;
	Renderer.RendererPath = Renderer.Name;
	Renderer.UnityFileId = Variant.PrefabInstanceFileId;
	Renderer.Mesh.Guid = Variant.SourcePrefabGuid;
	Renderer.Mesh.Type = 3;
	Renderer.CorrespondingSourceObject.Guid = Variant.SourcePrefabGuid;
	Renderer.PrefabInstanceIdentity = PrefabInstanceIdentity;
	InitializeUnityModelPrefabRootTransformIdentity(Renderer, Context, Variant);
	ApplyUnityModelPrefabRootAnimatorIdentity(Renderer, Context, Variant, Entry);
	Renderer.bSkinned = true;
	Renderer.bPrefabHasAvatarDescriptor = bPrefabHasAvatarDescriptor;
	// This row is the placement-level state carrier for the whole imported FBX.
	// It must coexist with stripped Renderer rows: those rows identify individual
	// FBX nodes, while suppressing the carrier lets one node's active/enabled state
	// hide the combined SkeletalMesh component. SynthesizeUnityModelPrefabRenderers()
	// already guarantees one carrier per model GUID and placement identity.
	Renderer.bSynthesizedFromModelPrefab = true;
	Renderer.Score = 90 + Variant.OrderedMaterialOverrides.Num();
	if (bPrefabHasAvatarDescriptor)
	{
		Renderer.Score += 25;
	}

	const FUnityPrefabRendererData SourceRenderer = Renderer;
	ApplyUnityPrefabInstanceTransform(Variant, SourceRenderer, Renderer);

	Context.PrefabRenderers.Add(MoveTemp(Renderer));
	return true;
}

void SynthesizeUnityModelRendererMeshOverrides(FlilToonUnityPackageImportContext& Context)
{
	TArray<FUnityPrefabRendererData> Added;
	for (const FUnityPrefabRendererData& Carrier : Context.PrefabRenderers)
	{
		FUnityCombinedModelPrefabPlacementState Placement;
		if (!Carrier.bSynthesizedFromModelPrefab ||
			!BuildUnityCombinedModelPrefabPlacementState(Context, &Carrier, Placement))
		{
			continue;
		}
		const FString& ModelGuid = Placement.ModelGuid;
		for (const FUnityPrefabObjectAliasData* Alias : Placement.GetRendererAliases())
		{
			if (!Alias || Alias->bRemoved || !Alias->bSourceMeshReplaced || !Alias->MeshReference.IsValid())
			{
				// None draws nothing; the placed model already hides the node's own geometry.
				continue;
			}
			const TMap<int64, FUnityModelRendererSourceIdentity>* Identities =
				Context.ModelRendererSourceIdentitiesByGuid.Find(ModelGuid);
			const FUnityModelRendererSourceIdentity* Own = Identities ? Identities->Find(Alias->CanonicalFileId) : nullptr;

			// The node Renderer's final m_Materials: the model's own Material
			// subassets for the node's submeshes, then the Prefab differences.
			const TMap<int64, int32>* BaselineSizes =
				Context.ModelRendererMaterialArrayBaselineSizesByGuid.Find(ModelGuid);
			const int32 BaselineSize = BaselineSizes ? BaselineSizes->FindRef(Alias->CanonicalFileId) : 0;
			TArray<FUnityObjectRefLite> Defaults;
			Defaults.SetNum(BaselineSize);
			if (const FUnityFbxMaterialMap* MaterialMap = FindOrBuildUnityFbxMaterialMap(Context, ModelGuid))
			{
				for (const FUnityFbxMaterialInfo& Row : MaterialMap->NodeMaterials)
				{
					if (Row.RendererFileId == Alias->CanonicalFileId &&
						Defaults.IsValidIndex(Row.UnityMaterialIndex) &&
						!Row.MaterialName.IsEmpty())
					{
						Defaults[Row.UnityMaterialIndex] = FUnityObjectRefLite{
							MakeUnityModelImporterLocalFileId(
							TEXT("Material"),
							MakeUnityModelImporterMaterialName(Row.MaterialName)),
							ModelGuid,
							3};
					}
				}
			}
			const int32 Size = Alias->bHasMaterialArraySizeOverride
				? FMath::Clamp(Alias->MaterialArraySizeOverride, 0, MaxUnityPrefabRendererArraySize)
				: BaselineSize;
			TArray<FUnityObjectRefLite> Materials;
			Materials.SetNum(Size);
			for (int32 Index = 0; Index < Size; ++Index)
			{
				if (const FUnityObjectRefLite* Override = Alias->MaterialOverrides.Find(Index))
				{
					Materials[Index] = *Override;
				}
				else if (const int32* CopiedFrom = Alias->MaterialCopiedSourceIndices.Find(Index))
				{
					Materials[Index] = Defaults.IsValidIndex(*CopiedFrom) ? Defaults[*CopiedFrom] : FUnityObjectRefLite();
				}
				else if (Defaults.IsValidIndex(Index))
				{
					Materials[Index] = Defaults[Index];
				}
			}

			// Placement, transform and source follow the carrier; the identity and
			// state are the node Renderer's own.
			FUnityPrefabRendererData Row = Carrier;
			Row.bSynthesizedFromModelPrefab = false;
			Row.bModelPrefabRendererSection = false;
			FString NodeName = Alias->Name;
			if (NodeName.IsEmpty())
			{
				// The ModelImporter path ends in the component type: <node>/SkinnedMeshRenderer.
				TArray<FString> PathParts;
				Alias->Path.ParseIntoArray(PathParts, TEXT("/"), true);
				NodeName = PathParts.Num() >= 2 ? PathParts[PathParts.Num() - 2] : FString::Printf(TEXT("Renderer%lld"), Alias->CanonicalFileId);
			}
			Row.Name = NodeName;
			Row.RendererPath = Carrier.RendererPath + TEXT("/") + NodeName;
			Row.UnityFileId = Alias->LocalFileId;
			Row.GameObjectFileId = 0;
			Row.TransformFileId = 0;
			Row.CorrespondingSourceObject = FUnityObjectRefLite();
			Row.CanonicalSourceObject = FUnityObjectRefLite();
			Row.Mesh = Alias->MeshReference;
			Row.bSkinned = !Own || Own->bSkinned;
			Row.Bones.Reset();
			Row.RootBone = FUnityObjectRefLite();
			Row.Materials = Materials;
			Row.BaselineMaterials = Materials;
			Row.bHasSerializedMaterials = true;
			Row.SerializedMaterialIndices.Reset();
			for (int32 Index = 0; Index < Size; ++Index)
			{
				Row.SerializedMaterialIndices.Add(Index);
			}
			Row.EffectiveMaterialOverrides.Reset();
			Row.EffectiveMaterialCopiedSourceIndices.Reset();
			Row.bHasEffectiveMaterialArraySizeOverride = false;
			Row.BlendShapeWeights.Reset();
			Row.BaselineBlendShapeWeights.Reset();
			Row.bHasSerializedBlendShapeWeights = false;
			Row.AnimatorAvatarGuid.Reset();
			Row.RootAnimatorComponentFileId = 0;
			Row.RootAnimatorTargetKeys.Reset();
			Row.bActive = Alias->bHasResolvedHierarchyActive ? Alias->bHierarchyActive : Carrier.bActive;
			Row.bRendererEnabled = Alias->bRendererEnabled;
			Row.bHasBaselineRendererState = true;
			Row.bBaselineActive = Row.bActive;
			Row.bBaselineRendererEnabled = Row.bRendererEnabled;
			Row.bHasResolvedFinalVisibility = true;
			Row.Score = Carrier.Score - 1;
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Info,
				TEXT("UnityModelRendererMeshOverridden"),
				FString::Printf(
					TEXT("%s: the model Renderer '%s' draws mesh %s:%lld instead of its node's own mesh; it gets a component of its own."),
					*Carrier.RendererPath,
					*Row.RendererPath,
					*Row.Mesh.Guid,
					Row.Mesh.FileId),
				Carrier.Source ? Carrier.Source->UnityGuid : FString(),
				Carrier.Source ? Carrier.Source->UnityPath : FString());
			Added.Add(MoveTemp(Row));
		}
	}
	Context.PrefabRenderers.Append(MoveTemp(Added));
}

void SynthesizeUnityModelPrefabRenderers(FlilToonUnityPackageImportContext& Context)
{
	TSet<FString> SynthesizedRendererKeys;
	TSet<const FUnityPackageFileEntry*> PrefabsWithAvatarDescriptor;
	auto MakeSynthesizedRendererKey = [](
		const FString& AssetGuid,
		const FString& MeshGuid,
		const FString& InstanceIdentity)
	{
		return AssetGuid.ToLower() + TEXT("|") + MeshGuid.ToLower() +
			TEXT("|") + InstanceIdentity.ToLower();
	};
	for (const FUnityPrefabRendererData& Renderer : Context.PrefabRenderers)
	{
		if (Renderer.Source && Renderer.bPrefabHasAvatarDescriptor)
		{
			PrefabsWithAvatarDescriptor.Add(Renderer.Source);
		}
		if (Renderer.bSynthesizedFromModelPrefab && Renderer.Source)
		{
			SynthesizedRendererKeys.Add(MakeSynthesizedRendererKey(
				Renderer.Source->UnityGuid,
				Renderer.Mesh.Guid,
				Renderer.PrefabInstanceIdentity));
		}
	}

	for (const FUnityPrefabVariantData& Variant : Context.PrefabVariants)
	{
		if (!Variant.Source)
		{
			continue;
		}

		const FString InstanceIdentity = AppendUnityPrefabInstanceIdentity(
			FString(),
			Variant.Source->UnityGuid,
			Variant.PrefabInstanceFileId);
		const FString RendererKey = MakeSynthesizedRendererKey(
			Variant.Source->UnityGuid,
			Variant.SourcePrefabGuid,
			InstanceIdentity);
		if (SynthesizedRendererKeys.Contains(RendererKey))
		{
			continue;
		}

		if (SynthesizeUnityModelPrefabRendererForVariant(
			Context,
			*Variant.Source,
			Variant,
			PrefabsWithAvatarDescriptor.Contains(Variant.Source)))
		{
			SynthesizedRendererKeys.Add(RendererKey);
		}
	}
}
