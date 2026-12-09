#include "UnityMaterialSlotResolver.h"
#include "UnityModelMaterialDefaults.h"
#include "UnityMaterialSlotResolverInternal.h"
#include "UnityFbxAssetImporter.h"
#include "UnitySerializedMesh.h"
#include "UnityModelMetaParser.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackagePathResolver.h"
#include "UnityPrefabEffectiveState.h"
#include "UnityPrefabParser.h"
#include "UnityToLilToonMaterialTranslator.h"
#include "Algo/Reverse.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Fbx/InterchangeFbxTranslator.h"
#include "InterchangeAssetImportData.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MeshDescription.h"
#include "Misc/Paths.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"
#include "lilToonMaterialDefinition.h"
#include "lilToonMaterialInstance.h"
#include "lilToonUEStandardMaterial.h"
#include "lilToonUnityPackageImportData.h"
#include <initializer_list>

#include "UnityMaterialSlotResolverShared.h"

using namespace UE::lilToon::UnityPackage::Private;

namespace UE::lilToon::UnityPackage::Private
{
template <typename ResolveOwnerType>
UMaterialInterface* ResolveExactSkeletalSlotMaterialConsensus(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	USkeletalMesh* SkeletalMesh,
	int32 SlotIndex,
	const FExactFbxSkeletalSlotProvenance& Provenance,
	const TArray<UMaterialInterface*>& BaselineMaterials,
	ResolveOwnerType&& ResolveOwner,
	bool& bOutHasConsensus)
{
	bOutHasConsensus = false;
	if (!SkeletalMesh || !Provenance ||
		!BaselineMaterials.IsValidIndex(SlotIndex))
	{
		return nullptr;
	}

	UMaterialInterface* ConsensusMaterial = nullptr;
	bool bHasCandidate = false;
	for (const int32 RawIndex : *Provenance.RawIndices)
	{
		const FUnityFbxMaterialInfo& FbxMaterialInfo =
			Provenance.MaterialMap->NodeMaterials[RawIndex];
		const FExactSkeletalRendererMaterialState Owner =
			ResolveOwner(FbxMaterialInfo);
		if (!Owner)
		{
			// A global UE slot affects every LOD occurrence. Missing one owner means
			// that applying another LOD's state would be an unproven cross-LOD edit.
			return nullptr;
		}

		UMaterialInterface* CandidateMaterial = BaselineMaterials[SlotIndex];
		bool bHasSerializedValue = false;
		int32 CanonicalMaterialIndex = INDEX_NONE;
		FString SourceLabel;
		if (UMaterialInterface* ExactMaterial =
			ResolveExactSkeletalRendererMaterial(
				Context,
				Owner,
				&FbxMaterialInfo,
				bHasSerializedValue,
				CanonicalMaterialIndex,
				SourceLabel))
		{
			CandidateMaterial = ExactMaterial;
		}
		else if (bHasSerializedValue)
		{
			if (CanonicalMaterialIndex == INDEX_NONE)
			{
				return nullptr;
			}
			CandidateMaterial = FindCanonicalSkeletalMaterialForRendererIndex(
				Context,
				MeshGuid,
				SkeletalMesh,
				FbxMaterialInfo.RendererFileId,
				CanonicalMaterialIndex,
				BaselineMaterials);
			if (!CandidateMaterial)
			{
				return nullptr;
			}
		}

		if (bHasCandidate && CandidateMaterial != ConsensusMaterial)
		{
			// Unity may legitimately give different LOD Renderers different
			// materials, but one UE global slot cannot represent that split. Keep
			// the imported baseline instead of choosing an arbitrary LOD.
			return nullptr;
		}
		ConsensusMaterial = CandidateMaterial;
		bHasCandidate = true;
	}

	bOutHasConsensus = bHasCandidate;
	return ConsensusMaterial;
}

/**
 * Reads one placement's authored Renderer arrays at the exact Unity submesh
 * index of every row behind a UE slot. All rows must have an owner and agree,
 * because one global slot draws every LOD occurrence.
 */
UMaterialInterface* ResolveDirectRendererSlotMaterial(
	FlilToonUnityPackageImportContext& Context,
	const TMap<FString, const FUnityPrefabRendererData*>& RenderersByMeshUid,
	const FExactFbxSkeletalSlotProvenance& Provenance)
{
	UMaterialInterface* SlotMaterial = nullptr;
	for (const int32 RawIndex : *Provenance.RawIndices)
	{
		const FUnityFbxMaterialInfo& FbxMaterialInfo =
			Provenance.MaterialMap->NodeMaterials[RawIndex];
		const FUnityPrefabRendererData* const* Owner =
			RenderersByMeshUid.Find(FbxMaterialInfo.MeshUid);
		if (!Owner || FbxMaterialInfo.UnityMaterialIndex == INDEX_NONE)
		{
			return nullptr;
		}
		UMaterialInterface* Material = nullptr;
		if (!(*Owner)->Materials.IsValidIndex(FbxMaterialInfo.UnityMaterialIndex))
		{
			// Unity draws submesh i with m_Materials[i] only; without that element
			// the submesh is not drawn.
			Material = GetOrCreateInvisibleMaterial(Context);
		}
		else
		{
			const FUnityObjectRefLite& MaterialRef =
				(*Owner)->Materials[FbxMaterialInfo.UnityMaterialIndex];
			// An explicit None element draws with Unity's missing-material shader.
			Material = MaterialRef.IsValid()
				? static_cast<UMaterialInterface*>(FindImportedMaterialByRef(Context, MaterialRef))
				: UMaterial::GetDefaultMaterial(MD_Surface);
		}
		if (!Material || (SlotMaterial && SlotMaterial != Material))
		{
			return nullptr;
		}
		SlotMaterial = Material;
	}
	return SlotMaterial;
}

/** The Unity submesh index shared by every row behind a slot, if any. */
int32 GetSharedUnityMaterialIndex(const FExactFbxSkeletalSlotProvenance& Provenance)
{
	int32 SharedIndex = INDEX_NONE;
	for (const int32 RawIndex : *Provenance.RawIndices)
	{
		const int32 UnityMaterialIndex =
			Provenance.MaterialMap->NodeMaterials[RawIndex].UnityMaterialIndex;
		if (UnityMaterialIndex == INDEX_NONE ||
			(SharedIndex != INDEX_NONE && SharedIndex != UnityMaterialIndex))
		{
			return INDEX_NONE;
		}
		SharedIndex = UnityMaterialIndex;
	}
	return SharedIndex;
}

}

FString GetPrefabDisplayName(const TArray<FUnityPrefabRendererData*>& Renderers)
{
	for (const FUnityPrefabRendererData* Renderer : Renderers)
	{
		if (Renderer && Renderer->Source)
		{
			return FPaths::GetBaseFilename(Renderer->Source->UnityPath);
		}
	}
	return TEXT("Avatar");
}

FString GetPrefabUnityGuid(const TArray<FUnityPrefabRendererData*>& Renderers)
{
	for (const FUnityPrefabRendererData* Renderer : Renderers)
	{
		if (Renderer && Renderer->Source)
		{
			return Renderer->Source->UnityGuid;
		}
	}
	return FString();
}

FString GetPrefabUnityPath(const TArray<FUnityPrefabRendererData*>& Renderers)
{
	for (const FUnityPrefabRendererData* Renderer : Renderers)
	{
		if (Renderer && Renderer->Source)
		{
			return Renderer->Source->UnityPath;
		}
	}
	return FString();
}

FString GetPrefabAssetHash(const TArray<FUnityPrefabRendererData*>& Renderers)
{
	for (const FUnityPrefabRendererData* Renderer : Renderers)
	{
		if (Renderer && Renderer->Source)
		{
			return Renderer->Source->AssetHash;
		}
	}
	return FString();
}

TArray<UMaterialInterface*> ResolveCanonicalSkeletalMeshAssetMaterials(
	FlilToonUnityPackageImportContext& Context,
	USkeletalMesh* SkeletalMesh)
{
	TArray<UMaterialInterface*> Materials;
	if (!SkeletalMesh)
	{
		return Materials;
	}
	if (const TArray<UMaterialInterface*>* CachedMaterials =
		Context.CanonicalSkeletalMeshAssetMaterials.Find(SkeletalMesh))
	{
		return *CachedMaterials;
	}

	if (Context.SerializedMeshMorphChannels.Contains(SkeletalMesh))
	{
		for (const auto& Renderer : Context.PrefabRenderers)
		{
			if (FindUnitySerializedSkeletalMesh(Context, Renderer) != SkeletalMesh) { continue; }
			for (int32 I = 0; I < SkeletalMesh->GetMaterials().Num(); ++I)
			{
				UMaterialInterface* Material = Renderer.Materials.IsValidIndex(I)
					? FindImportedMaterialByRef(Context, Renderer.Materials[I]) : nullptr;
				Materials.Add(Material ? Material : UMaterial::GetDefaultMaterial(MD_Surface));
			}
			Context.CanonicalSkeletalMeshAssetMaterials.Add(SkeletalMesh, Materials);
			return Materials;
		}
	}

	const FString MeshGuid = FindSkeletalMeshUnityGuid(Context, SkeletalMesh);
	const TArray<FSkeletalMaterial>& SkeletalMaterials = SkeletalMesh->GetMaterials();
	Materials.SetNum(SkeletalMaterials.Num());
	int32 RemapSlotCount = 0;
	int32 RendererSlotCount = 0;
	int32 DisagreeingRendererSlotCount = 0;
	TArray<FString> NameMatchedSlots;
	TArray<FString> UnresolvedSlots;
	for (int32 SlotIndex = 0; SlotIndex < SkeletalMaterials.Num(); ++SlotIndex)
	{
		FString RuleGap;
		// Unity draws a submesh with the Renderer material at its submesh index.
		// Follow the exact FBX provenance there before considering any name.
		if (const FExactFbxSkeletalSlotProvenance Provenance =
			FindExactFbxMaterialProvenanceForSkeletalIndex(
				Context,
				MeshGuid,
				SkeletalMesh,
				SlotIndex,
				false))
		{
			const FUnitySkeletalDefaultMaterial Default =
				ResolveDefaultMaterialForRawRows(
					Context,
					MeshGuid,
					*Provenance.MaterialMap,
					*Provenance.RawIndices);
			if (Default.Material)
			{
				Materials[SlotIndex] = Default.Material;
				if (Default.Source ==
					EUnitySkeletalDefaultMaterialSource::ModelRemapExact)
				{
					++RemapSlotCount;
				}
				else
				{
					++RendererSlotCount;
					DisagreeingRendererSlotCount +=
						Default.bRendererVotesDisagree ? 1 : 0;
					ReportUnityMaterialSlotGuessed(
						Context,
						SkeletalMesh->GetName() + TEXT(" (asset default)"),
						SkeletalMaterials[SlotIndex].MaterialSlotName.ToString(),
						Default.Material,
						Default.bRendererVotesDisagree
							? TEXT("the most common material among the Prefab Renderers that draw this submesh (they differ)")
							: TEXT("the material the Prefab Renderers that draw this submesh use"),
						Default.Detail,
						MeshGuid,
						FString(),
						SkeletalMesh);
				}
				continue;
			}
			RuleGap = Default.Detail;
		}

		TArray<FString> SlotNames;
		SlotNames.Add(SkeletalMaterials[SlotIndex].MaterialSlotName.ToString());
#if WITH_EDITORONLY_DATA
		SlotNames.Add(SkeletalMaterials[SlotIndex].ImportedMaterialSlotName.ToString());
#endif
		FString GuessMethod;
		for (const FString& SlotName : SlotNames)
		{
			if (UMaterialInterface* Material =
				ResolveModelMaterialRemapBySlotName(Context, MeshGuid, SlotName))
			{
				Materials[SlotIndex] = Material;
				GuessMethod = FString::Printf(TEXT("a Remapped Materials entry matched by slot name '%s'"), *SlotName);
				break;
			}
		}
		if (!Materials[SlotIndex])
		{
			for (const FString& SlotName : SlotNames)
			{
				if (UMaterialInterface* Material =
					ResolveMaterialBySlotName(Context, nullptr, SlotName))
				{
					Materials[SlotIndex] = Material;
					GuessMethod = FString::Printf(TEXT("a package Material whose name matches slot name '%s'"), *SlotName);
					break;
				}
			}
		}
		(Materials[SlotIndex] ? NameMatchedSlots : UnresolvedSlots)
			.Add(SlotNames[0]);
		if (Materials[SlotIndex])
		{
			const FString* Issue = Context.SkeletalSlotProvenanceIssues.Find(SkeletalMesh);
			ReportUnityMaterialSlotGuessed(
				Context,
				SkeletalMesh->GetName() + TEXT(" (asset default)"),
				SlotNames[0],
				Materials[SlotIndex],
				GuessMethod,
				RuleGap.IsEmpty()
					? FString(TEXT("the slot is not mapped to a Unity submesh. ")) + (Issue ? *Issue : TEXT(""))
					: RuleGap,
				MeshGuid,
				FString(),
				SkeletalMesh);
		}
	}
	if (!Materials.IsEmpty())
	{
		AddDiagnostic(
			Context,
			UnresolvedSlots.IsEmpty() ? ElilToonUnityPackageDiagnosticSeverity::Info : ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("SkeletalMeshMaterialSources"),
			FString::Printf(
				TEXT("%s default materials: %d slots; %d from ModelImporter remaps, %d from Renderer submesh arrays (%d where Renderers differ), %d by slot name [%s], %d unresolved [%s]."),
				*SkeletalMesh->GetName(),
				Materials.Num(),
				RemapSlotCount,
				RendererSlotCount,
				DisagreeingRendererSlotCount,
				NameMatchedSlots.Num(),
				*FString::Join(NameMatchedSlots, TEXT(", ")),
				UnresolvedSlots.Num(),
				*FString::Join(UnresolvedSlots, TEXT(", "))),
			MeshGuid,
			FString(),
			SkeletalMesh);
	}
	Context.CanonicalSkeletalMeshAssetMaterials.Add(SkeletalMesh, Materials);
	return Materials;
}

namespace
{
FString GetUnityRendererLabel(const FUnityPrefabRendererData* Renderer)
{
	if (!Renderer)
	{
		return TEXT("Renderer");
	}
	const FString RendererPath = Renderer->RendererPath.IsEmpty() ? Renderer->Name : Renderer->RendererPath;
	return Renderer->Source
		? FPaths::GetBaseFilename(Renderer->Source->UnityPath) + TEXT(" / ") + RendererPath
		: RendererPath;
}

/**
 * The material Unity draws submesh UnityIndex of a MeshRenderer with: the
 * final Prefab override, an element Array.size copied, the serialized array,
 * or, for a model placement that does not serialize it, the model default.
 * Null when the reference cannot be resolved; OutDetail says why.
 */
UMaterialInterface* ResolveUnityStaticRendererSubmeshMaterial(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer,
	int32 UnityIndex,
	const FString& FbxMaterialName,
	FString& OutDetail)
{
	if (UnityIndex == INDEX_NONE)
	{
		OutDetail = TEXT("No LOD 0 polygon group of this slot maps to a Unity submesh.");
		return nullptr;
	}
	const FUnityObjectRefLite* Reference = Renderer.EffectiveMaterialOverrides.Find(UnityIndex);
	if (!Reference)
	{
		if (Renderer.bHasEffectiveMaterialArraySizeOverride &&
			UnityIndex >= Renderer.EffectiveMaterialArraySizeOverride)
		{
			// Unity draws submesh i with m_Materials[i] only.
			return GetOrCreateInvisibleMaterial(Context);
		}
		if (Renderer.EffectiveMaterialCopiedSourceIndices.Contains(UnityIndex))
		{
			// Array.size growth copied an inherited element; the final serialized
			// array holds that value.
			if (!Renderer.bHasSerializedMaterials || !Renderer.Materials.IsValidIndex(UnityIndex))
			{
				OutDetail = FString::Printf(TEXT("m_Materials[%d] was copied from an inherited element that is not serialized here."), UnityIndex);
				return nullptr;
			}
			Reference = &Renderer.Materials[UnityIndex];
		}
		else if (Renderer.bHasSerializedMaterials)
		{
			if (!Renderer.Materials.IsValidIndex(UnityIndex))
			{
				return GetOrCreateInvisibleMaterial(Context);
			}
			Reference = &Renderer.Materials[UnityIndex];
		}
		else
		{
			// A model placement that keeps the model's materials.
			return FindUnityModelDefaultMaterial(Context, Renderer.Mesh.Guid, FbxMaterialName, &OutDetail);
		}
	}
	if (!Reference->IsValid())
	{
		// An explicit None element draws with Unity's missing-material shader.
		return UMaterial::GetDefaultMaterial(MD_Surface);
	}
	return FindImportedMaterialByRef(Context, *Reference, &OutDetail);
}}

TArray<UMaterialInterface*> ResolveCanonicalStaticMeshAssetMaterials(
	FlilToonUnityPackageImportContext& Context,
	UStaticMesh* StaticMesh,
	const FUnityPrefabRendererData* Renderer)
{
	TArray<UMaterialInterface*> Materials;
	if (!StaticMesh)
	{
		return Materials;
	}

	const FString MeshGuid = FindStaticMeshUnityGuid(Context, StaticMesh);
	const TArray<FStaticMaterial>& StaticMaterials = StaticMesh->GetStaticMaterials();
	Materials.SetNum(StaticMaterials.Num());

	// The asset default is the model's own material for the FBX material each
	// slot draws (ModelImporter rules), never a Prefab's choice.
	TArray<int32> UnityIndexBySlot;
	TArray<FString> FbxMaterialNameBySlot;
	FString ProvenanceReason = TEXT("No Renderer identifies the FBX mesh of this StaticMesh.");
	const bool bExact = Renderer &&
		BuildExactStaticSlotUnityMaterialIndices(
			Context,
			*Renderer,
			*StaticMesh,
			UnityIndexBySlot,
			ProvenanceReason,
			&FbxMaterialNameBySlot);
	for (int32 SlotIndex = 0; SlotIndex < StaticMaterials.Num(); ++SlotIndex)
	{
		FString RuleGap = ProvenanceReason;
		if (bExact && UnityIndexBySlot[SlotIndex] != INDEX_NONE)
		{
			if (UMaterialInterface* Material = FindUnityModelDefaultMaterial(
					Context,
					Renderer->Mesh.Guid,
					FbxMaterialNameBySlot[SlotIndex],
					&RuleGap))
			{
				Materials[SlotIndex] = Material;
				continue;
			}
		}

		TArray<FString> SlotNames;
		SlotNames.Add(StaticMaterials[SlotIndex].MaterialSlotName.ToString());
#if WITH_EDITORONLY_DATA
		SlotNames.Add(StaticMaterials[SlotIndex].ImportedMaterialSlotName.ToString());
#endif
		FString GuessMethod;
		for (const FString& SlotName : SlotNames)
		{
			if (UMaterialInterface* Material = ResolveModelMaterialRemapBySlotName(Context, MeshGuid, SlotName))
			{
				Materials[SlotIndex] = Material;
				GuessMethod = FString::Printf(TEXT("a Remapped Materials entry matched by slot name '%s'"), *SlotName);
				break;
			}
		}
		if (!Materials[SlotIndex])
		{
			for (const FString& SlotName : SlotNames)
			{
				if (UMaterialInterface* Material = ResolveMaterialBySlotName(Context, nullptr, SlotName))
				{
					Materials[SlotIndex] = Material;
					GuessMethod = FString::Printf(TEXT("a package Material whose name matches slot name '%s'"), *SlotName);
					break;
				}
			}
		}
		if (Materials[SlotIndex])
		{
			ReportUnityMaterialSlotGuessed(
				Context,
				StaticMesh->GetName() + TEXT(" (asset default)"),
				SlotNames[0],
				Materials[SlotIndex],
				GuessMethod,
				RuleGap,
				MeshGuid,
				FString(),
				StaticMesh);
		}
	}
	return Materials;
}

TArray<UMaterialInterface*> ResolveStaticMeshMaterials(FlilToonUnityPackageImportContext& Context, const FUnityPrefabRendererData* Renderer, UStaticMesh* StaticMesh)
{
	TArray<UMaterialInterface*> RendererMaterials = ResolveRendererMaterials(Context, Renderer);
	TArray<FUnityPrefabRendererData*> SingleRenderer;
	if (Renderer)
	{
		SingleRenderer.Add(const_cast<FUnityPrefabRendererData*>(Renderer));
	}

	TArray<UMaterialInterface*> Materials;
	const int32 SlotCount = StaticMesh
		? StaticMesh->GetStaticMaterials().Num()
		: RendererMaterials.Num();
	Materials.SetNum(SlotCount);

	TArray<bool> SlotSettled;
	SlotSettled.Init(false, Materials.Num());
	TArray<FString> RuleGaps;
	RuleGaps.Init(FString(), Materials.Num());
	const FString RendererLabel = GetUnityRendererLabel(Renderer);
	if (StaticMesh && Context.SerializedMeshMaterialLayouts.Contains(StaticMesh))
	{
		// A YAML Mesh keeps Unity's submesh order as its slot order.
		for (int32 SlotIndex = 0; SlotIndex < RendererMaterials.Num() && SlotIndex < Materials.Num(); ++SlotIndex)
		{
			Materials[SlotIndex] = RendererMaterials[SlotIndex];
			SlotSettled[SlotIndex] = Materials[SlotIndex] != nullptr;
		}
	}
	else
	{
		TArray<int32> UnityIndexBySlot;
		TArray<FString> FbxMaterialNameBySlot;
		FString ProvenanceReason = TEXT("No Renderer or StaticMesh.");
		if (Renderer && StaticMesh &&
			BuildExactStaticSlotUnityMaterialIndices(
				Context,
				*Renderer,
				*StaticMesh,
				UnityIndexBySlot,
				ProvenanceReason,
				&FbxMaterialNameBySlot))
		{
			for (int32 SlotIndex = 0; SlotIndex < Materials.Num(); ++SlotIndex)
			{
				Materials[SlotIndex] = ResolveUnityStaticRendererSubmeshMaterial(
					Context,
					*Renderer,
					UnityIndexBySlot[SlotIndex],
					FbxMaterialNameBySlot[SlotIndex],
					RuleGaps[SlotIndex]);
				SlotSettled[SlotIndex] = Materials[SlotIndex] != nullptr;
			}
		}
		else
		{
			const FString Gap = TEXT("the slots are not mapped to Unity submeshes. ") + ProvenanceReason;
			for (int32 SlotIndex = 0; SlotIndex < Materials.Num(); ++SlotIndex)
			{
				RuleGaps[SlotIndex] = Gap;
				if (!RendererMaterials.IsValidIndex(SlotIndex) || !RendererMaterials[SlotIndex])
				{
					continue;
				}
				Materials[SlotIndex] = RendererMaterials[SlotIndex];
				ReportUnityMaterialSlotGuessed(
					Context,
					RendererLabel,
					StaticMesh ? StaticMesh->GetStaticMaterials()[SlotIndex].MaterialSlotName.ToString() : FString::Printf(TEXT("Slot %d"), SlotIndex),
					Materials[SlotIndex],
					FString::Printf(TEXT("m_Materials[%d] taken by UE slot order"), SlotIndex),
					Gap,
					Renderer && Renderer->Source ? Renderer->Source->UnityGuid : FString(),
					Renderer && Renderer->Source ? Renderer->Source->UnityPath : FString(),
					StaticMesh);
				SlotSettled[SlotIndex] = true;
			}
		}
	}
	const TArray<UMaterialInterface*> MaterialsBeforeNameChain = Materials;

	if (StaticMesh)
	{
		const FString StaticMeshGuid = FindStaticMeshUnityGuid(Context, StaticMesh);
		const TArray<FStaticMaterial>& StaticMaterials = StaticMesh->GetStaticMaterials();
		for (int32 SlotIndex = 0; SlotIndex < StaticMaterials.Num() && SlotIndex < Materials.Num(); ++SlotIndex)
		{
			const FStaticMaterial& StaticMaterial = StaticMaterials[SlotIndex];
			TArray<FString> SlotNames;
			SlotNames.Add(StaticMaterial.MaterialSlotName.ToString());
#if WITH_EDITORONLY_DATA
			SlotNames.Add(StaticMaterial.ImportedMaterialSlotName.ToString());
#endif
			if (Materials[SlotIndex])
			{
				continue;
			}

			const bool bTransparentSlot = ContainsTransparentSlotName(SlotNames);
			if (bTransparentSlot)
			{
				for (const FString& SlotName : SlotNames)
				{
					if (UMaterialInterface* Material = ResolveModelMaterialRemapByRendererOrMeshGuid(Context, Renderer, StaticMeshGuid, SlotName))
					{
						Materials[SlotIndex] = Material;
						AddDiagnostic(
							Context,
							IslilToonMaterialTransparentLike(Material) ? ElilToonUnityPackageDiagnosticSeverity::Info : ElilToonUnityPackageDiagnosticSeverity::Warning,
							IslilToonMaterialTransparentLike(Material) ? TEXT("StaticTransparentMaterialSlotModelRemapBound") : TEXT("StaticTransparentMaterialSlotNonTransparentMaterial"),
							FString::Printf(
								TEXT("%s / %s -> %s (Unity ModelImporter remap)"),
								Renderer ? *(Renderer->RendererPath.IsEmpty() ? Renderer->Name : Renderer->RendererPath) : TEXT("Renderer"),
								*SlotName,
								*Material->GetName()),
							Renderer && Renderer->Source ? Renderer->Source->UnityGuid : FString(),
							Renderer && Renderer->Source ? Renderer->Source->UnityPath : FString(),
							Material);
						break;
					}
				}
				if (Materials[SlotIndex])
				{
					continue;
				}
			}
			else
			{
				for (const FString& SlotName : SlotNames)
				{
					if (UMaterialInterface* Material = ResolveModelMaterialRemapByRendererOrMeshGuid(Context, Renderer, StaticMeshGuid, SlotName))
					{
						Materials[SlotIndex] = Material;
						AddDiagnostic(
							Context,
							ElilToonUnityPackageDiagnosticSeverity::Info,
							TEXT("StaticMaterialSlotModelRemapBound"),
							FString::Printf(
								TEXT("%s / %s -> %s (Unity ModelImporter remap)"),
								Renderer ? *(Renderer->RendererPath.IsEmpty() ? Renderer->Name : Renderer->RendererPath) : TEXT("Renderer"),
								*SlotName,
								*Material->GetName()),
							Renderer && Renderer->Source ? Renderer->Source->UnityGuid : FString(),
							Renderer && Renderer->Source ? Renderer->Source->UnityPath : FString(),
							Material);
						break;
					}
				}
				if (Materials[SlotIndex])
				{
					continue;
				}
			}
			if (UMaterialInterface* Material = ResolveMaterialBySlotName(Context, Renderer, StaticMaterial.MaterialSlotName.ToString()))
			{
				Materials[SlotIndex] = Material;
				continue;
			}
#if WITH_EDITORONLY_DATA
			if (UMaterialInterface* Material = ResolveMaterialBySlotName(Context, Renderer, StaticMaterial.ImportedMaterialSlotName.ToString()))
			{
				Materials[SlotIndex] = Material;
				continue;
			}
#endif
			if (UMaterialInterface* Material = ResolveModelMaterialRemapByRendererOrMeshGuid(Context, Renderer, StaticMeshGuid, StaticMaterial.MaterialSlotName.ToString()))
			{
				Materials[SlotIndex] = Material;
				AddDiagnostic(
					Context,
					ElilToonUnityPackageDiagnosticSeverity::Info,
					TEXT("StaticMaterialSlotModelRemapBound"),
					FString::Printf(
						TEXT("%s / %s -> %s (Unity ModelImporter remap)"),
						Renderer ? *(Renderer->RendererPath.IsEmpty() ? Renderer->Name : Renderer->RendererPath) : TEXT("Renderer"),
						*StaticMaterial.MaterialSlotName.ToString(),
						*Material->GetName()),
					Renderer && Renderer->Source ? Renderer->Source->UnityGuid : FString(),
					Renderer && Renderer->Source ? Renderer->Source->UnityPath : FString(),
					Material);
				continue;
			}
#if WITH_EDITORONLY_DATA
			if (UMaterialInterface* Material = ResolveModelMaterialRemapByRendererOrMeshGuid(Context, Renderer, StaticMeshGuid, StaticMaterial.ImportedMaterialSlotName.ToString()))
			{
				Materials[SlotIndex] = Material;
				AddDiagnostic(
					Context,
					ElilToonUnityPackageDiagnosticSeverity::Info,
					TEXT("StaticMaterialSlotModelRemapBound"),
					FString::Printf(
						TEXT("%s / %s -> %s (Unity ModelImporter remap)"),
						Renderer ? *(Renderer->RendererPath.IsEmpty() ? Renderer->Name : Renderer->RendererPath) : TEXT("Renderer"),
						*StaticMaterial.ImportedMaterialSlotName.ToString(),
						*Material->GetName()),
					Renderer && Renderer->Source ? Renderer->Source->UnityGuid : FString(),
					Renderer && Renderer->Source ? Renderer->Source->UnityPath : FString(),
					Material);
				continue;
			}
#endif
			if (Materials[SlotIndex])
			{
				continue;
			}
			FString FallbackReason;
			if (UMaterialInterface* FallbackMaterial = ResolveSemanticFallbackMaterialForSlot(Context, SingleRenderer, StaticMaterial.MaterialSlotName.ToString(), FallbackReason))
			{
				Materials[SlotIndex] = FallbackMaterial;
				AddDiagnostic(
					Context,
					ElilToonUnityPackageDiagnosticSeverity::Warning,
					TEXT("StaticMaterialSlotSemanticFallback"),
					FString::Printf(
						TEXT("%s / %s -> %s (%s)"),
						Renderer ? *(Renderer->RendererPath.IsEmpty() ? Renderer->Name : Renderer->RendererPath) : TEXT("Renderer"),
						*StaticMaterial.MaterialSlotName.ToString(),
						*FallbackMaterial->GetName(),
						*FallbackReason),
					Renderer && Renderer->Source ? Renderer->Source->UnityGuid : FString(),
					Renderer && Renderer->Source ? Renderer->Source->UnityPath : FString(),
					FallbackMaterial);
			}
		}
	}

	for (int32 SlotIndex = 0; SlotIndex < Materials.Num(); ++SlotIndex)
	{
		if (!SlotSettled[SlotIndex] && !MaterialsBeforeNameChain[SlotIndex] && Materials[SlotIndex])
		{
			ReportUnityMaterialSlotGuessed(
				Context,
				RendererLabel,
				StaticMesh && StaticMesh->GetStaticMaterials().IsValidIndex(SlotIndex)
					? StaticMesh->GetStaticMaterials()[SlotIndex].MaterialSlotName.ToString()
					: FString::Printf(TEXT("Slot %d"), SlotIndex),
				Materials[SlotIndex],
				TEXT("slot-name matching (a Remapped Materials entry or a .mat named like the slot, or a name family)"),
				RuleGaps[SlotIndex],
				Renderer && Renderer->Source ? Renderer->Source->UnityGuid : FString(),
				Renderer && Renderer->Source ? Renderer->Source->UnityPath : FString(),
				StaticMesh);
		}
	}

	for (int32 SlotIndex = 0; SlotIndex < Materials.Num(); ++SlotIndex)
	{
		if (!Materials[SlotIndex])
		{
			FString SlotName = FString::Printf(TEXT("Slot %d"), SlotIndex);
			if (StaticMesh && StaticMesh->GetStaticMaterials().IsValidIndex(SlotIndex))
			{
				SlotName = StaticMesh->GetStaticMaterials()[SlotIndex].MaterialSlotName.ToString();
			}
			Context.Report->MissingDependencies.AddUnique(FString::Printf(
				TEXT("Missing Static Material Slot: %s / %s"),
				Renderer ? *(Renderer->RendererPath.IsEmpty() ? Renderer->Name : Renderer->RendererPath) : TEXT("Renderer"),
				*SlotName));
			if (UMaterialInterface* InvisibleMaterial = GetOrCreateInvisibleMaterial(Context))
			{
				Materials[SlotIndex] = InvisibleMaterial;
				AddDiagnostic(
					Context,
					ElilToonUnityPackageDiagnosticSeverity::Warning,
					TEXT("StaticMaterialSlotInvisibleFallback"),
					FString::Printf(TEXT("%s / %s -> %s"), Renderer ? *(Renderer->RendererPath.IsEmpty() ? Renderer->Name : Renderer->RendererPath) : TEXT("Renderer"), *SlotName, *InvisibleMaterial->GetName()),
					Renderer && Renderer->Source ? Renderer->Source->UnityGuid : FString(),
					Renderer && Renderer->Source ? Renderer->Source->UnityPath : FString(),
					InvisibleMaterial);
			}
		}
	}

	return Materials;
}

TArray<UMaterialInterface*> ResolveSkeletalMeshMaterialBaselineForPrefab(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	USkeletalMesh* SkeletalMesh,
	const TArray<UMaterialInterface*>& CanonicalMaterials)
{
	TArray<UMaterialInterface*> Materials = CanonicalMaterials;
	const int32 SlotCount = SkeletalMesh ? SkeletalMesh->GetMaterials().Num() : 0;
	Materials.SetNum(SlotCount);
	if (!SkeletalMesh)
	{
		return Materials;
	}

	if (Renderers.ContainsByPredicate([](const auto* R) { return R && R->Source && R->Source->Extension == TEXT("unity"); }))
	{
		// Scene assignments are resolved exclusively through exact final aliases.
		// A missing source reference must never select a similarly named material.
		Materials.Init(UMaterial::GetDefaultMaterial(MD_Surface), SlotCount);
		return Materials;
	}
	// Alias composition mutates the final Renderer arrays. Material selection for
	// the source state must instead use the immutable snapshot taken immediately
	// before that differential was applied; otherwise one exact Prefab write can
	// influence unrelated slots through the established name-scoring fallback.
	TArray<FUnityPrefabRendererData> BaselineRendererStorage;
	TArray<FUnityPrefabRendererData*> BaselineRenderers;
	BaselineRendererStorage.Reserve(Renderers.Num());
	BaselineRenderers.Reserve(Renderers.Num());
	for (const FUnityPrefabRendererData* Renderer : Renderers)
	{
		if (!Renderer ||
			(Renderer->bModelPrefabRendererSection &&
			 !Renderer->bHasBaselineRendererState))
		{
			continue;
		}
		FUnityPrefabRendererData& BaselineRenderer =
			BaselineRendererStorage.Add_GetRef(*Renderer);
		if (Renderer->bHasBaselineRendererState)
		{
			BaselineRenderer.Materials = Renderer->BaselineMaterials;
			BaselineRenderer.bActive = Renderer->bBaselineActive;
			BaselineRenderer.bRendererEnabled =
				Renderer->bBaselineRendererEnabled;
		}
		BaselineRenderer.EffectiveMaterialOverrides.Reset();
		BaselineRenderer.EffectiveMaterialCopiedSourceIndices.Reset();
		BaselineRenderer.bHasEffectiveMaterialArraySizeOverride = false;
		BaselineRenderers.Add(&BaselineRenderer);
	}

	const FString SkeletalMeshGuid =
		FindSkeletalMeshUnityGuid(Context, SkeletalMesh);
	// The Renderers of this placement that draw each exact FBX mesh. Two
	// Renderers drawing one mesh cannot share one component's slots.
	TMap<FString, const FUnityPrefabRendererData*> DirectRenderersByMeshUid;
	TSet<FString> SharedMeshUids;
	for (const FUnityPrefabRendererData* Renderer : BaselineRenderers)
	{
		FString MeshUid;
		if (Renderer->bSynthesizedFromModelPrefab ||
			Renderer->bModelPrefabRendererSection ||
			!ResolveDirectRendererMeshUid(
				Context,
				*Renderer,
				SkeletalMeshGuid,
				MeshUid))
		{
			continue;
		}
		if (DirectRenderersByMeshUid.Contains(MeshUid))
		{
			SharedMeshUids.Add(MeshUid);
		}
		else
		{
			DirectRenderersByMeshUid.Add(MeshUid, Renderer);
		}
	}
	for (const FString& MeshUid : SharedMeshUids)
	{
		DirectRenderersByMeshUid.Remove(MeshUid);
	}

	int32 RendererSlotCount = 0;
	int32 RemapSlotCount = 0;
	TArray<FString> GuessedSlots;
	const TArray<FSkeletalMaterial>& SkeletalMaterials =
		SkeletalMesh->GetMaterials();
	const TArray<int32>* OriginalSlotBySlot =
		Context.ExactFbxOriginalSlotBySkeletalSlot.Find(SkeletalMesh);
	for (int32 SlotIndex = 0;
		 SlotIndex < SkeletalMaterials.Num() && SlotIndex < Materials.Num();
		 ++SlotIndex)
	{
		const FExactFbxSkeletalSlotProvenance Provenance =
			FindExactFbxMaterialProvenanceForSkeletalIndex(
				Context,
				SkeletalMeshGuid,
				SkeletalMesh,
				SlotIndex,
				false);
		FString SlotRuleGap;
		if (!Provenance)
		{
			const FString* Issue = Context.SkeletalSlotProvenanceIssues.Find(SkeletalMesh);
			SlotRuleGap = FString(TEXT("the slot is not mapped to a Unity submesh. ")) + (Issue ? *Issue : TEXT(""));
		}
		if (Provenance)
		{
			// Unity draws each submesh with the Renderer material at its submesh
			// index, whatever the material and slot are called.
			if (UMaterialInterface* Material = ResolveDirectRendererSlotMaterial(
					Context,
					DirectRenderersByMeshUid,
					Provenance))
			{
				Materials[SlotIndex] = Material;
				++RendererSlotCount;
				continue;
			}
			// Without an owning Renderer here (a ModelPrefab placement), Unity
			// shows the model default. Only an exact ModelImporter remap is that;
			// another Prefab's choice is not.
			const FUnitySkeletalDefaultMaterial Default =
				ResolveDefaultMaterialForRawRows(
					Context,
					SkeletalMeshGuid,
					*Provenance.MaterialMap,
					*Provenance.RawIndices);
			if (Default.Source ==
				EUnitySkeletalDefaultMaterialSource::ModelRemapExact)
			{
				Materials[SlotIndex] = Default.Material;
				++RemapSlotCount;
				continue;
			}
			SlotRuleGap = FString(TEXT("no Renderer of this Prefab draws the submesh and the model default is unavailable: ")) + Default.Detail;
		}

		if (OriginalSlotBySlot &&
			OriginalSlotBySlot->IsValidIndex(SlotIndex))
		{
			const int32 OriginalSlotIndex = (*OriginalSlotBySlot)[SlotIndex];
			if (OriginalSlotIndex >= 0 && OriginalSlotIndex < SlotIndex &&
				Materials.IsValidIndex(OriginalSlotIndex))
			{
				// A neutral duplicate starts from the already-resolved source slot.
				// Only exact renderer/material differentials may change it later.
				Materials[SlotIndex] = Materials[OriginalSlotIndex];
				continue;
			}
		}
		const FSkeletalMaterial& SkeletalMaterial =
			SkeletalMaterials[SlotIndex];
		TArray<FString> SlotNames;
		SlotNames.Add(SkeletalMaterial.MaterialSlotName.ToString());
#if WITH_EDITORONLY_DATA
		SlotNames.Add(SkeletalMaterial.ImportedMaterialSlotName.ToString());
#endif

		int32 BestScore = 0;
		UMaterialInterface* BestMaterial = nullptr;
		int32 WeakIndexedScore = 0;
		UMaterialInterface* WeakIndexedMaterial = nullptr;
		FString BestMethod;
		for (const FString& SlotName : SlotNames)
		{
			FString SourceLabel;
			bool bSourceActive = true;
			if (UMaterialInterface* Material = FindModelMaterialRemapForSlot(
					Context,
					BaselineRenderers,
					SlotName,
					SourceLabel,
					bSourceActive))
			{
				BestScore = 100;
				BestMaterial = Material;
				BestMethod = FString::Printf(TEXT("the Remapped Materials entry of the Renderer whose name best matches slot '%s'"), *SlotName);
				break;
			}
			if (UMaterialInterface* Material =
				ResolveModelMaterialRemapBySlotName(
					Context,
					SkeletalMeshGuid,
					SlotName))
			{
				BestScore = 110;
				BestMaterial = Material;
				BestMethod = FString::Printf(TEXT("a Remapped Materials entry matched by slot name '%s'"), *SlotName);
				break;
			}
		}

		// Renderer arrays are indexed by Unity submesh. UE orders slots by FBX
		// material index instead, so a known slot provenance supplies the index.
		const int32 RendererMaterialIndex = Provenance
			? GetSharedUnityMaterialIndex(Provenance)
			: SlotIndex;
		int32 IndexedScore = 0;
		FString IndexedSourceLabel;
		bool bIndexedSourceActive = true;
		if (UMaterialInterface* IndexedMaterial =
			RendererMaterialIndex == INDEX_NONE
				? nullptr
				: FindIndexedRendererMaterialForMeshSlot(
					Context,
					BaselineRenderers,
					SkeletalMeshGuid,
					RendererMaterialIndex,
					SlotNames,
					IndexedScore,
					IndexedSourceLabel,
					bIndexedSourceActive))
		{
			if (IndexedScore >= 35 && IndexedScore > BestScore)
			{
				BestScore = IndexedScore;
				BestMaterial = IndexedMaterial;
				BestMethod = FString::Printf(TEXT("m_Materials[%d] of a name-scored Renderer (%s)"), RendererMaterialIndex, *IndexedSourceLabel);
			}
			else
			{
				WeakIndexedScore = IndexedScore;
				WeakIndexedMaterial = IndexedMaterial;
			}
		}

		for (const FString& SlotName : SlotNames)
		{
			if (BestScore >= 115)
			{
				break;
			}
			int32 RendererScore = 0;
			FString RendererSourceLabel;
			bool bRendererSourceActive = true;
			if (UMaterialInterface* Material = FindBestRendererMaterialForSlot(
					Context,
					BaselineRenderers,
					SlotName,
					RendererScore,
					RendererSourceLabel,
					bRendererSourceActive);
				Material && RendererScore > BestScore)
			{
				BestScore = RendererScore;
				BestMaterial = Material;
				BestMethod = FString::Printf(TEXT("name scoring of Renderer and material names against slot '%s' (%s)"), *SlotName, *RendererSourceLabel);
			}

			if (!BestMaterial)
			{
				for (const FUnityPrefabRendererData* Renderer : BaselineRenderers)
				{
					if (UMaterialInterface* Material =
						ResolveMaterialBySlotName(Context, Renderer, SlotName))
					{
						BestScore = 30;
						BestMaterial = Material;
						BestMethod = FString::Printf(TEXT("a package Material whose name matches slot name '%s'"), *SlotName);
						break;
					}
				}
			}
		}

		if (!BestMaterial)
		{
			for (const FString& SlotName : SlotNames)
			{
				FString FallbackReason;
				if (UMaterialInterface* Material =
					ResolveSemanticFallbackMaterialForSlot(
						Context,
						BaselineRenderers,
						SlotName,
						FallbackReason))
				{
					BestScore = 10;
					BestMaterial = Material;
					BestMethod = FString::Printf(TEXT("name families (%s)"), *FallbackReason);
					break;
				}
			}
		}
		if (!BestMaterial && WeakIndexedMaterial)
		{
			BestScore = WeakIndexedScore;
			BestMaterial = WeakIndexedMaterial;
			BestMethod = FString::Printf(TEXT("m_Materials[%d] of a weakly matching Renderer"), RendererMaterialIndex);
		}
		if (BestMaterial)
		{
			Materials[SlotIndex] = BestMaterial;
			GuessedSlots.Add(SlotNames[0]);
		}
		else if (Materials[SlotIndex])
		{
			BestMethod = TEXT("the SkeletalMesh asset default (no Prefab-specific value was found)");
		}
		if (Materials[SlotIndex])
		{
			ReportUnityMaterialSlotGuessed(
				Context,
				GetPrefabDisplayName(Renderers) + TEXT(" / ") + SkeletalMesh->GetName(),
				SlotNames[0],
				Materials[SlotIndex],
				BestMethod,
				SlotRuleGap,
				GetPrefabUnityGuid(Renderers),
				GetPrefabUnityPath(Renderers),
				SkeletalMesh);
		}
	}

	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Info,
		TEXT("SkeletalComponentMaterialSources"),
		FString::Printf(
			TEXT("%s / %s baseline: %d slots; %d from this Prefab's Renderer submesh arrays, %d from ModelImporter remaps, %d by name or slot order [%s]."),
			*GetPrefabDisplayName(Renderers),
			*SkeletalMesh->GetName(),
			Materials.Num(),
			RendererSlotCount,
			RemapSlotCount,
			GuessedSlots.Num(),
			*FString::Join(GuessedSlots, TEXT(", "))),
		GetPrefabUnityGuid(Renderers),
		GetPrefabUnityPath(Renderers),
		SkeletalMesh);
	return Materials;
}

void PrepareSkeletalMeshMaterialSlotsForPrefabs(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnitySkeletalPrefabMaterialSlotRequest>& Requests)
{
#if WITH_EDITORONLY_DATA
	TMap<USkeletalMesh*, TArray<const FUnitySkeletalPrefabMaterialSlotRequest*>>
		RequestsByMesh;
	for (const FUnitySkeletalPrefabMaterialSlotRequest& Request : Requests)
	{
		if (Request.SkeletalMesh)
		{
			RequestsByMesh.FindOrAdd(Request.SkeletalMesh).Add(&Request);
		}
	}

	for (const TPair<
			 USkeletalMesh*,
			 TArray<const FUnitySkeletalPrefabMaterialSlotRequest*>>& MeshRequests :
		 RequestsByMesh)
	{
		USkeletalMesh* SkeletalMesh = MeshRequests.Key;
		if (!SkeletalMesh ||
			Context.ExactFbxOriginalSlotBySkeletalSlot.Contains(SkeletalMesh))
		{
			continue;
		}

		const FString MeshGuid = FindSkeletalMeshUnityGuid(Context, SkeletalMesh);
		const FUnityFbxMaterialMap* MaterialMap =
			FindOrBuildUnityFbxMaterialMap(Context, MeshGuid);
		if (MeshGuid.IsEmpty() || !MaterialMap)
		{
			continue;
		}

		TArray<TArray<int32>> ExactIndices;
		FExactFbxSkeletalSectionMap SectionMap;
		if (!BuildExactFbxNodeMaterialIndicesForSkeletalMesh(
				Context,
				MeshGuid,
				*SkeletalMesh,
				*MaterialMap,
				ExactIndices,
				&SectionMap) ||
			!SectionMap.bComplete ||
			ExactIndices.Num() != SkeletalMesh->GetMaterials().Num())
		{
			continue;
		}
		Context.AttemptedExactFbxNodeMaterialMappings.Add(SkeletalMesh);
		// This pass reports its own incomplete provenance below.
		Context.ReportedIncompleteFbxProvenanceMeshes.Add(SkeletalMesh);
		Context.ExactFbxNodeMaterialIndicesBySkeletalMesh.Add(
			SkeletalMesh,
			ExactIndices);
		int32 ResolvedSlotCount = 0;
		for (const TArray<int32>& SlotIndices : ExactIndices)
		{
			ResolvedSlotCount += !SlotIndices.IsEmpty() ? 1 : 0;
		}
		if (ResolvedSlotCount != ExactIndices.Num())
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("FbxSkeletalSectionProvenanceIncomplete"),
				FString::Printf(
					TEXT("%s: resolved exact FBX node provenance for %d/%d skeletal material slots; unresolved Prefab overrides are skipped."),
					*SkeletalMesh->GetName(),
					ResolvedSlotCount,
					ExactIndices.Num()),
				MeshGuid,
				MaterialMap->SourcePath,
				SkeletalMesh);
		}
		TArray<TArray<int32>> RenderedRawIndicesBySlot;
		RenderedRawIndicesBySlot.SetNum(ExactIndices.Num());
		bool bRenderedSectionInventoryValid = true;
		for (const TArray<FExactFbxSkeletalSectionOccurrence>& LodOccurrences :
			 SectionMap.SectionsByLod)
		{
			for (const FExactFbxSkeletalSectionOccurrence& Occurrence :
				 LodOccurrences)
			{
				if (!RenderedRawIndicesBySlot.IsValidIndex(
						Occurrence.EffectiveMaterialSlotIndex) ||
					!MaterialMap->NodeMaterials.IsValidIndex(
						Occurrence.RawMaterialIndex))
				{
					bRenderedSectionInventoryValid = false;
					break;
				}
				RenderedRawIndicesBySlot[Occurrence.EffectiveMaterialSlotIndex]
					.AddUnique(Occurrence.RawMaterialIndex);
			}
			if (!bRenderedSectionInventoryValid)
			{
				break;
			}
		}
		if (!bRenderedSectionInventoryValid)
		{
			continue;
		}
		TSet<int32> SharedSlotIndices;
		for (int32 SlotIndex = 0;
			 SlotIndex < ExactIndices.Num();
			 ++SlotIndex)
		{
			TSet<FString> OwnerKeys;
			for (const int32 RawIndex : ExactIndices[SlotIndex])
			{
				if (!MaterialMap->NodeMaterials.IsValidIndex(RawIndex))
				{
					OwnerKeys.Reset();
					break;
				}
				FString OwnerKey;
				FString OwnerNameSuffix;
				if (!GetExactRendererLocalMaterialIdentity(
						MaterialMap->NodeMaterials[RawIndex],
						OwnerKey,
						OwnerNameSuffix))
				{
					OwnerKeys.Reset();
					break;
				}
				OwnerKeys.Add(OwnerKey);
			}
			if (OwnerKeys.Num() > 1)
			{
				SharedSlotIndices.Add(SlotIndex);
			}
		}
		if (SharedSlotIndices.IsEmpty())
		{
			continue;
		}

		// Source submeshes remain independently addressable even when their
		// initial materials and visibility agree. State never defines topology.
		if (NormalizeExactRendererLocalSkeletalSlots(
				Context,
				MeshGuid,
				*SkeletalMesh,
				*MaterialMap,
				SectionMap,
				SharedSlotIndices,
				ExactIndices))
		{
			Context.ExactFbxNodeMaterialIndicesBySkeletalMesh.Add(
				SkeletalMesh,
				MoveTemp(ExactIndices));
		}
	}
#endif
}

TArray<UMaterialInterface*> ResolveSkeletalMeshMaterialsForPrefab(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	USkeletalMesh* SkeletalMesh,
	bool bHasCompleteRendererInventory)
{
	if (Context.SerializedMeshMorphChannels.Contains(SkeletalMesh))
	{
		TArray<UMaterialInterface*> Result;
		for (const FUnityPrefabRendererData* R : Renderers)
		{
			if (!R || FindUnitySerializedSkeletalMesh(Context, *R) != SkeletalMesh) { continue; }
			for (int32 I = 0; I < SkeletalMesh->GetMaterials().Num(); ++I)
			{
				UMaterialInterface* Material = R->Materials.IsValidIndex(I) ? FindImportedMaterialByRef(Context, R->Materials[I]) : nullptr;
				if (!Material)
				{
					AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("SerializedMeshMaterialMissing"),
						FString::Printf(TEXT("Renderer %s material slot %d has no imported material."), *R->RendererPath, I), R->Mesh.Guid, R->Source ? R->Source->UnityPath : FString());
					Material = UMaterial::GetDefaultMaterial(MD_Surface);
				}
				Result.Add(Material);
			}
			return Result;
		}
	}

	const FString SkeletalMeshGuid =
		FindSkeletalMeshUnityGuid(Context, SkeletalMesh);
	TArray<UMaterialInterface*> Materials;
	const int32 SlotCount = SkeletalMesh ? SkeletalMesh->GetMaterials().Num() : 0;
	const TArray<UMaterialInterface*> CanonicalMaterials = SkeletalMesh
		? ResolveCanonicalSkeletalMeshAssetMaterials(Context, SkeletalMesh)
		: TArray<UMaterialInterface*>();
	const TArray<UMaterialInterface*> BaselineMaterials =
		ResolveSkeletalMeshMaterialBaselineForPrefab(
			Context,
			Renderers,
			SkeletalMesh,
			CanonicalMaterials);
	Materials = BaselineMaterials;
	Materials.SetNum(SlotCount);

	FUnityCombinedModelPrefabPlacementState CombinedModelPlacement;
	const EUnityCombinedModelPrefabPlacementResolution PlacementResolution =
		ResolveUnityCombinedModelPrefabPlacementState(
			Context,
			Renderers,
			SkeletalMeshGuid,
			CombinedModelPlacement);
	if (PlacementResolution ==
		EUnityCombinedModelPrefabPlacementResolution::Ambiguous)
	{
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("CombinedModelPrefabPlacementAmbiguous"),
			TEXT("Skipped combined-model Prefab material and visibility state because the whole-model placement carrier was not unique; baseline materials were preserved."),
			GetPrefabUnityGuid(Renderers),
			GetPrefabUnityPath(Renderers),
			SkeletalMesh);
		return Materials;
	}
	if (PlacementResolution == EUnityCombinedModelPrefabPlacementResolution::Unique)
	{
		// Exact slot provenance identifies the canonical Unity Renderer. Join that
		// identity directly to the final alias state for this placement; no
		// intermediate Renderer-section inventory participates in the decision.
		if (!CombinedModelPlacement.AmbiguousCanonicalRendererFileIds.IsEmpty())
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("CombinedModelRendererAliasAmbiguous"),
				FString::Printf(
					TEXT("Skipped final state for %d ambiguous canonical Renderer identities in this exact ModelPrefab placement; other exact identities remain eligible."),
					CombinedModelPlacement.AmbiguousCanonicalRendererFileIds.Num()),
				GetPrefabUnityGuid(Renderers),
				GetPrefabUnityPath(Renderers),
				SkeletalMesh);
		}

		if (SkeletalMesh)
		{
			const TArray<FSkeletalMaterial>& SkeletalMaterials =
				SkeletalMesh->GetMaterials();
			for (int32 SlotIndex = 0;
				 SlotIndex < SkeletalMaterials.Num() &&
				 SlotIndex < Materials.Num();
				 ++SlotIndex)
			{
				const FExactFbxSkeletalSlotProvenance Provenance =
					FindExactFbxMaterialProvenanceForSkeletalIndex(
						Context,
						SkeletalMeshGuid,
						SkeletalMesh,
						SlotIndex);
				bool bHasConsensus = false;
				UMaterialInterface* ConsensusMaterial =
					ResolveExactSkeletalSlotMaterialConsensus(
						Context,
						SkeletalMeshGuid,
						SkeletalMesh,
						SlotIndex,
						Provenance,
						BaselineMaterials,
						[&CombinedModelPlacement](
							const FUnityFbxMaterialInfo& FbxMaterialInfo)
						{
							return MakeExactSkeletalRendererMaterialState(
								CombinedModelPlacement.FindRendererAlias(
									FbxMaterialInfo.RendererFileId));
						},
						bHasConsensus);
				if (!bHasConsensus || !ConsensusMaterial)
				{
					continue;
				}
				Materials[SlotIndex] = ConsensusMaterial;
			}
		}

		ApplyUnityModelPrefabSlotVisibilityOverridesToSkeletalMesh(
			Context,
			Renderers,
			CombinedModelPlacement,
			SkeletalMesh,
			Materials);
		return Materials;
	}

	// A UE SkeletalMesh may combine several Unity Renderer mesh subassets. Bind
	// every serialized array through its exact mesh UID; a component-wide slot
	// ordinal is not a Renderer-local material ordinal.
	TArray<const FUnityPrefabRendererData*> DirectRenderers;
	for (const FUnityPrefabRendererData* Renderer : Renderers)
	{
		if (!Renderer || Renderer->bSynthesizedFromModelPrefab ||
			Renderer->bModelPrefabRendererSection ||
			Renderer->Mesh.FileId == 0 ||
			!Renderer->Mesh.Guid.Equals(
				SkeletalMeshGuid,
				ESearchCase::IgnoreCase))
		{
			continue;
		}
		DirectRenderers.Add(Renderer);
	}

	if (!bHasCompleteRendererInventory)
	{
		// The caller inspected every Renderer in this exact prefab placement. If
		// even one same-model mesh could not be classified against this import
		// product, absence from DirectRenderers is not proof that Unity omitted its
		// geometry. Preserve the imported state for the whole differential instead
		// of hiding a possibly-owned FBX node.
		AddDiagnostic(
			Context,
			ElilToonUnityPackageDiagnosticSeverity::Warning,
			TEXT("SkeletalRendererInventoryIncomplete"),
			FString::Printf(
				TEXT("%s: preserved baseline SkeletalMesh state because at least one Renderer in this placement could not be classified by exact FBX mesh provenance."),
				*GetPrefabDisplayName(Renderers)),
			GetPrefabUnityGuid(Renderers),
			GetPrefabUnityPath(Renderers),
			SkeletalMesh);
		return Materials;
	}

	if (!DirectRenderers.IsEmpty())
	{
		TMap<FString, const FUnityPrefabRendererData*> DirectRenderersByMeshUid;
		if (!BuildExactDirectRenderersByMeshUid(
				Context,
				DirectRenderers,
				SkeletalMeshGuid,
				DirectRenderersByMeshUid))
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("SkeletalRendererMeshIdentityUnresolved"),
				FString::Printf(
					TEXT("%s: preserved baseline SkeletalMesh state because %d direct Renderer mesh subassets did not map one-to-one to FBX mesh UIDs."),
					*GetPrefabDisplayName(Renderers),
					DirectRenderers.Num()),
				GetPrefabUnityGuid(Renderers),
				GetPrefabUnityPath(Renderers),
				SkeletalMesh);
			return Materials;
		}

		UMaterialInterface* InvisibleMaterial = nullptr;
		for (int32 SlotIndex = 0; SlotIndex < Materials.Num(); ++SlotIndex)
		{
			const FExactFbxSkeletalSlotProvenance Provenance =
				FindExactFbxMaterialProvenanceForSkeletalIndex(
					Context,
					SkeletalMeshGuid,
					SkeletalMesh,
					SlotIndex);
			if (!Provenance)
			{
				continue;
			}

			auto FindDirectOwner = [&DirectRenderersByMeshUid](
				const FUnityFbxMaterialInfo& FbxMaterialInfo)
					-> const FUnityPrefabRendererData*
			{
				if (FbxMaterialInfo.MeshUid.IsEmpty())
				{
					return nullptr;
				}
				const FUnityPrefabRendererData* const* Owner =
					DirectRenderersByMeshUid.Find(FbxMaterialInfo.MeshUid);
				return Owner ? *Owner : nullptr;
			};

			bool bHasMaterialConsensus = false;
			if (UMaterialInterface* ConsensusMaterial =
				ResolveExactSkeletalSlotMaterialConsensus(
					Context,
					SkeletalMeshGuid,
					SkeletalMesh,
					SlotIndex,
					Provenance,
					BaselineMaterials,
					[&FindDirectOwner](
						const FUnityFbxMaterialInfo& FbxMaterialInfo)
					{
						return MakeExactSkeletalRendererMaterialState(
							FindDirectOwner(FbxMaterialInfo));
					},
					bHasMaterialConsensus))
			{
				if (bHasMaterialConsensus)
				{
					Materials[SlotIndex] = ConsensusMaterial;
				}
			}

			// A global slot can be hidden only when every exact LOD occurrence is
			// either owned by a hidden Renderer or intentionally absent from this
			// complete component inventory. Mixed visibility is split during the
			// topology prepass and never selected by traversal order here.
			bool bAllOwnersHidden = true;
			bool bHasExactOccurrence = false;
			for (const int32 RawIndex : *Provenance.RawIndices)
			{
				const FUnityFbxMaterialInfo& FbxMaterialInfo =
					Provenance.MaterialMap->NodeMaterials[RawIndex];
				const FUnityPrefabRendererData* Owner =
					FindDirectOwner(FbxMaterialInfo);
				bHasExactOccurrence = true;
				if (Owner && Owner->IsVisible())
				{
					bAllOwnersHidden = false;
					break;
				}
			}
			if (!bAllOwnersHidden || !bHasExactOccurrence)
			{
				continue;
			}
			if (!InvisibleMaterial)
			{
				InvisibleMaterial = GetOrCreateInvisibleMaterial(Context);
			}
			if (InvisibleMaterial)
			{
				Materials[SlotIndex] = InvisibleMaterial;
			}
		}
	}

	for (int32 SlotIndex = 0; SlotIndex < Materials.Num(); ++SlotIndex)
	{
		if (!Materials[SlotIndex])
		{
			FString SlotName = FString::Printf(TEXT("Slot %d"), SlotIndex);
			if (SkeletalMesh && SkeletalMesh->GetMaterials().IsValidIndex(SlotIndex))
			{
				SlotName = SkeletalMesh->GetMaterials()[SlotIndex].MaterialSlotName.ToString();
			}
			Context.Report->MissingDependencies.AddUnique(FString::Printf(TEXT("Missing Material Slot: %s / %s"), *GetPrefabDisplayName(Renderers), *SlotName));
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("MaterialSlotUnresolved"),
				FString::Printf(
					TEXT("%s / %s could not be resolved; the SkeletalMesh source assignment was preserved."),
					*GetPrefabDisplayName(Renderers),
					*SlotName),
				GetPrefabUnityGuid(Renderers),
				GetPrefabUnityPath(Renderers),
				SkeletalMesh);
		}
	}

	return Materials;
}

TArray<UMaterialInterface*> ResolveSceneStaticMeshMaterials(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer,
	UStaticMesh* StaticMesh)
{
	TArray<UMaterialInterface*> Materials;
	if (!StaticMesh)
	{
		return Materials;
	}
	const int32 SlotCount = StaticMesh->GetStaticMaterials().Num();
	Materials.SetNum(SlotCount);
	const FString RendererLabel = GetUnityRendererLabel(&Renderer);
	TArray<int32> UnityIndexBySlot;
	TArray<FString> FbxMaterialNameBySlot;
	FString ProvenanceReason;
	const bool bExact = Context.SerializedMeshMaterialLayouts.Contains(StaticMesh) ||
		BuildExactStaticSlotUnityMaterialIndices(
			Context,
			Renderer,
			*StaticMesh,
			UnityIndexBySlot,
			ProvenanceReason,
			&FbxMaterialNameBySlot);
	for (int32 SlotIndex = 0; SlotIndex < SlotCount; ++SlotIndex)
	{
		FString Detail;
		UMaterialInterface* Material = nullptr;
		if (Context.SerializedMeshMaterialLayouts.Contains(StaticMesh))
		{
			// A YAML Mesh keeps Unity's submesh order as its slot order.
			Material = Renderer.Materials.IsValidIndex(SlotIndex)
				? (Renderer.Materials[SlotIndex].IsValid()
					? static_cast<UMaterialInterface*>(FindImportedMaterialByRef(Context, Renderer.Materials[SlotIndex], &Detail))
					: UMaterial::GetDefaultMaterial(MD_Surface))
				: GetOrCreateInvisibleMaterial(Context);
		}
		else if (bExact)
		{
			Material = ResolveUnityStaticRendererSubmeshMaterial(
				Context,
				Renderer,
				UnityIndexBySlot[SlotIndex],
				FbxMaterialNameBySlot[SlotIndex],
				Detail);
		}
		else if (Renderer.Materials.IsValidIndex(SlotIndex))
		{
			// Scenes never match materials by name; slot order is the only guess.
			Material = FindImportedMaterialByRef(Context, Renderer.Materials[SlotIndex], &Detail);
			if (Material)
			{
				ReportUnityMaterialSlotGuessed(
					Context,
					RendererLabel,
					StaticMesh->GetStaticMaterials()[SlotIndex].MaterialSlotName.ToString(),
					Material,
					FString::Printf(TEXT("m_Materials[%d] taken by UE slot order"), SlotIndex),
					TEXT("the slots are not mapped to Unity submeshes. ") + ProvenanceReason,
					Renderer.Source ? Renderer.Source->UnityGuid : FString(),
					Renderer.Source ? Renderer.Source->UnityPath : FString(),
					StaticMesh);
			}
		}
		if (!Material)
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Warning,
				TEXT("UnitySceneMaterialUnresolved"),
				FString::Printf(
					TEXT("%s slot %d: no material could be resolved (%s); using the default material."),
					*RendererLabel,
					SlotIndex,
					Detail.IsEmpty() ? *ProvenanceReason : *Detail),
				Renderer.Source ? Renderer.Source->UnityGuid : FString(),
				Renderer.Source ? Renderer.Source->UnityPath : FString());
			Material = UMaterial::GetDefaultMaterial(MD_Surface);
		}
		Materials[SlotIndex] = Material;
	}
	return Materials;
}
