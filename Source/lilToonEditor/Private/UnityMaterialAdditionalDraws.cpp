#include "UnityMaterialSlotResolver.h"
#include "UnityModelMaterialDefaults.h"
#include "UnitySerializedMesh.h"
#include "UnityMaterialSlotResolverInternal.h"
#include "UnityFbxAssetImporter.h"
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
int32 ResolveUnityPrefabAliasMaterialCountForAdditionalDraw(
	const FUnityPrefabObjectAliasData& Alias)
{
	if (Alias.bAmbiguous ||
		Alias.Kind != EUnityPrefabObjectKind::Renderer)
	{
		return INDEX_NONE;
	}
	if (Alias.bHasMaterialArraySizeOverride)
	{
		return FMath::Max(Alias.MaterialArraySizeOverride, 0);
	}
	return Alias.bHasKnownMaterialArrayBaselineSize
		? FMath::Max(Alias.KnownMaterialArrayBaselineSize, 0)
		: INDEX_NONE;
}

EUnityAdditionalMaterialReferenceResolution
ResolveUnityPrefabAliasMaterialReferenceForAdditionalDraw(
	const FUnityPrefabObjectAliasData& Alias,
	const int32 MaterialIndex,
	FUnityObjectRefLite& OutMaterialReference)
{
	OutMaterialReference = FUnityObjectRefLite();
	const int32 EffectiveMaterialCount =
		ResolveUnityPrefabAliasMaterialCountForAdditionalDraw(Alias);
	if (MaterialIndex < 0 || EffectiveMaterialCount == INDEX_NONE ||
		MaterialIndex >= EffectiveMaterialCount)
	{
		return EUnityAdditionalMaterialReferenceResolution::Unresolved;
	}

	int32 CurrentIndex = MaterialIndex;
	bool bFollowingCopiedSource = false;
	TSet<int32> VisitedIndices;
	while (CurrentIndex >= 0 &&
		!VisitedIndices.Contains(CurrentIndex))
	{
		VisitedIndices.Add(CurrentIndex);
		if (const FUnityObjectRefLite* MaterialReference =
			Alias.MaterialOverrides.Find(CurrentIndex))
		{
			OutMaterialReference = *MaterialReference;
			return MaterialReference->IsValid()
				? EUnityAdditionalMaterialReferenceResolution::Reference
				: EUnityAdditionalMaterialReferenceResolution::ExplicitNull;
		}

		const int32* CopiedSourceIndex =
			Alias.MaterialCopiedSourceIndices.Find(CurrentIndex);
		if (!CopiedSourceIndex)
		{
			// An explicit final boundary materializes an unwritten element as
			// Unity null. A baseline-only gap is unresolved because its source
			// material was not proven.
			return Alias.bHasMaterialArraySizeOverride &&
					!bFollowingCopiedSource
				? EUnityAdditionalMaterialReferenceResolution::ExplicitNull
				: EUnityAdditionalMaterialReferenceResolution::Unresolved;
		}
		bFollowingCopiedSource = true;
		CurrentIndex = *CopiedSourceIndex;
	}

	return EUnityAdditionalMaterialReferenceResolution::Unresolved;
}

}

struct FAdditionalSkeletalRawOwner
{
	int64 RendererFileId = 0;
	FString MeshUid;
	FString ImportedNodeUid;
};

const TArray<FUnityObjectRefLite>& GetRendererMaterialBaseline(
	const FUnityPrefabRendererData& Renderer)
{
	return Renderer.bHasBaselineRendererState
		? Renderer.BaselineMaterials
		: Renderer.Materials;
}

int32 ResolveEffectiveRendererMaterialCountForAdditionalDraw(
	const FUnityPrefabRendererData& Renderer,
	const FUnityPrefabObjectAliasData* Alias)
{
	// A Prefab placement's array-size override is the final value and therefore
	// supersedes its source Renderer. The source effective size is used only when
	// the placement does not replace it.
	if (Alias && Alias->bHasMaterialArraySizeOverride)
	{
		return FMath::Max(Alias->MaterialArraySizeOverride, 0);
	}
	if (Renderer.bHasEffectiveMaterialArraySizeOverride)
	{
		return FMath::Max(Renderer.EffectiveMaterialArraySizeOverride, 0);
	}

	TOptional<int32> BaselineSize;
	auto AddBaselineSize = [&BaselineSize](const bool bKnown, const int32 Size)
	{
		if (!bKnown)
		{
			return true;
		}
		const int32 ClampedSize = FMath::Max(Size, 0);
		if (BaselineSize.IsSet() && BaselineSize.GetValue() != ClampedSize)
		{
			return false;
		}
		BaselineSize = ClampedSize;
		return true;
	};
	const TArray<FUnityObjectRefLite>& Baseline =
		GetRendererMaterialBaseline(Renderer);
	if (!AddBaselineSize(
			Renderer.bHasSerializedMaterials || !Baseline.IsEmpty(),
			Baseline.Num()) ||
		!AddBaselineSize(
			Alias && Alias->bHasKnownMaterialArrayBaselineSize,
			Alias ? Alias->KnownMaterialArrayBaselineSize : 0))
	{
		return INDEX_NONE;
	}
	return BaselineSize.IsSet() ? BaselineSize.GetValue() : INDEX_NONE;
}

bool ResolveAdditionalDrawMaterialReference(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityObjectRefLite& MaterialRef,
	UMaterialInterface*& OutMaterial)
{
	if (!MaterialRef.IsValid())
	{
		// The presence of the array element proves an explicit Unity null, which
		// Unity skips in an additional draw. Keep the element so the following
		// materials stay at their indices.
		OutMaterial = nullptr;
		return true;
	}
	OutMaterial = FindImportedMaterialByRef(Context, MaterialRef, nullptr, true);
	return OutMaterial != nullptr;
}

bool ResolveEffectiveAdditionalDrawMaterial(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabObjectAliasData& Alias,
	const int32 MaterialIndex,
	UMaterialInterface*& OutMaterial)
{
	FUnityObjectRefLite MaterialReference;
	const EUnityAdditionalMaterialReferenceResolution Resolution =
		ResolveUnityPrefabAliasMaterialReferenceForAdditionalDraw(
			Alias,
			MaterialIndex,
			MaterialReference);
	if (Resolution ==
		EUnityAdditionalMaterialReferenceResolution::ExplicitNull)
	{
		// Unity skips a None additional draw.
		OutMaterial = nullptr;
		return true;
	}
	return Resolution ==
			EUnityAdditionalMaterialReferenceResolution::Reference &&
		ResolveAdditionalDrawMaterialReference(
			Context,
			MaterialReference,
			OutMaterial);
}

bool ResolveEffectiveAdditionalDrawMaterial(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData& Renderer,
	const FUnityPrefabObjectAliasData* Alias,
	const int32 MaterialIndex,
	UMaterialInterface*& OutMaterial)
{
	OutMaterial = nullptr;
	if (MaterialIndex < 0)
	{
		return false;
	}

	const TArray<FUnityObjectRefLite>& Baseline =
		GetRendererMaterialBaseline(Renderer);
	const FUnityObjectRefLite* MaterialRef = nullptr;
	int32 CopiedSourceIndex = INDEX_NONE;
	bool bHasCopiedSource = false;
	if (Alias)
	{
		MaterialRef = Alias->MaterialOverrides.Find(MaterialIndex);
		if (!MaterialRef)
		{
			if (const int32* SourceIndex =
				Alias->MaterialCopiedSourceIndices.Find(MaterialIndex))
			{
				CopiedSourceIndex = *SourceIndex;
				bHasCopiedSource = true;
			}
		}
	}
	if (!MaterialRef && !bHasCopiedSource)
	{
		MaterialRef = Renderer.EffectiveMaterialOverrides.Find(MaterialIndex);
		if (!MaterialRef)
		{
			if (const int32* SourceIndex =
				Renderer.EffectiveMaterialCopiedSourceIndices.Find(MaterialIndex))
			{
				CopiedSourceIndex = *SourceIndex;
				bHasCopiedSource = true;
			}
		}
	}
	if (bHasCopiedSource)
	{
		if (!Baseline.IsValidIndex(CopiedSourceIndex))
		{
			return false;
		}
		MaterialRef = &Baseline[CopiedSourceIndex];
	}
	if (!MaterialRef)
	{
		// Ordinary Prefab renderer rows are materialized to their final dense
		// array. ModelPrefab section rows intentionally retain their baseline and
		// use the alias differential handled above.
		if (!Renderer.bModelPrefabRendererSection &&
			Renderer.Materials.IsValidIndex(MaterialIndex))
		{
			MaterialRef = &Renderer.Materials[MaterialIndex];
		}
		else if (Baseline.IsValidIndex(MaterialIndex))
		{
			MaterialRef = &Baseline[MaterialIndex];
		}
	}
	if (!MaterialRef &&
		((Alias && Alias->bHasMaterialArraySizeOverride) ||
		 Renderer.bHasEffectiveMaterialArraySizeOverride) &&
		MaterialIndex < ResolveEffectiveRendererMaterialCountForAdditionalDraw(
			Renderer,
			Alias))
	{
		// An explicit final array boundary also materializes otherwise unwritten
		// elements. Preserve those Unity nulls at their exact indices instead of
		// shifting a later dense element or guessing a source material.
		return ResolveAdditionalDrawMaterialReference(
			Context,
			FUnityObjectRefLite(),
			OutMaterial);
	}
	return MaterialRef && ResolveAdditionalDrawMaterialReference(
		Context,
		*MaterialRef,
		OutMaterial);
}

FString MakeOpaqueAdditionalDrawIdentityPart(const FString& Value)
{
	return FString::Printf(TEXT("%d:%s"), Value.Len(), *Value);
}

FString MakeOpaqueAdditionalDrawIdentity(
	const FString& MeshGuid,
	const FString& PlacementGuid,
	const int64 RendererFileId,
	const FString& PrefabInstanceIdentity,
	const FString& MeshUid)
{
	return MakeOpaqueAdditionalDrawIdentityPart(MeshGuid.ToLower()) + TEXT("|") +
		MakeOpaqueAdditionalDrawIdentityPart(PlacementGuid.ToLower()) + TEXT("|") +
		LexToString(RendererFileId) + TEXT("|") +
		MakeOpaqueAdditionalDrawIdentityPart(PrefabInstanceIdentity.ToLower()) + TEXT("|") +
		MakeOpaqueAdditionalDrawIdentityPart(MeshUid);
}

bool AreAdditionalMaterialArraysEqual(
	const TArray<TObjectPtr<UMaterialInterface>>& Left,
	const TArray<TObjectPtr<UMaterialInterface>>& Right)
{
	if (Left.Num() != Right.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < Left.Num(); ++Index)
	{
		if (Left[Index] != Right[Index])
		{
			return false;
		}
	}
	return true;
}

void SortAdditionalDrawSections(
	TArray<FlilToonAdditionalMaterialDrawSection>& Sections)
{
	Sections.Sort([](
		const FlilToonAdditionalMaterialDrawSection& Left,
		const FlilToonAdditionalMaterialDrawSection& Right)
	{
		return Left.LODIndex != Right.LODIndex
			? Left.LODIndex < Right.LODIndex
			: Left.SectionIndex < Right.SectionIndex;
	});
}

void AppendOrMergeImportedAdditionalDrawBinding(
	TArray<FlilToonAdditionalMaterialDrawBinding>& Bindings,
	FlilToonAdditionalMaterialDrawBinding&& Candidate)
{
	FlilToonAdditionalMaterialDrawBinding* Existing =
		Bindings.FindByPredicate(
			[&Candidate](const FlilToonAdditionalMaterialDrawBinding& Binding)
			{
				return Binding.TargetMaterialSlotName ==
					Candidate.TargetMaterialSlotName;
			});
	if (!Existing)
	{
		SortAdditionalDrawSections(Candidate.Sections);
		Bindings.Add(MoveTemp(Candidate));
		return;
	}

	if (Existing->TargetMaterialSlotIndex != Candidate.TargetMaterialSlotIndex ||
		Existing->ExpectedMesh != Candidate.ExpectedMesh ||
		Existing->ImportedResolution !=
			ElilToonAdditionalMaterialBindingStatus::Resolved ||
		Candidate.ImportedResolution !=
			ElilToonAdditionalMaterialBindingStatus::Resolved ||
		Existing->bImportedRendererVisible != Candidate.bImportedRendererVisible ||
		!AreAdditionalMaterialArraysEqual(
			Existing->ImportedMaterials,
			Candidate.ImportedMaterials))
	{
		// One public slot cannot express different material stacks for different
		// raw owners. Keep a visible fail-closed binding instead of choosing a LOD.
		Existing->ImportedResolution =
			ElilToonAdditionalMaterialBindingStatus::Ambiguous;
		Existing->ImportedMaterials.Reset();
		return;
	}

	for (const FlilToonAdditionalMaterialDrawSection& Section :
		 Candidate.Sections)
	{
		const bool bDuplicate = Existing->Sections.ContainsByPredicate(
			[&Section](const FlilToonAdditionalMaterialDrawSection& Other)
			{
				return Other.LODIndex == Section.LODIndex &&
					Other.SectionIndex == Section.SectionIndex;
			});
		if (!bDuplicate)
		{
			Existing->Sections.Add(Section);
		}
	}
	SortAdditionalDrawSections(Existing->Sections);
	TArray<FString> Identities;
	Existing->ImportIdentity.ParseIntoArray(Identities, TEXT("\n"), true);
	Identities.AddUnique(Candidate.ImportIdentity);
	Identities.Sort();
	Existing->ImportIdentity = FString::Join(Identities, TEXT("\n"));
}

int32 GetEffectiveSkeletalSlotIndexForAdditionalDraw(
	const USkeletalMesh& SkeletalMesh,
	const FSkeletalMeshLODRenderData& LOD,
	const int32 LODIndex,
	const int32 SectionIndex)
{
	if (!LOD.RenderSections.IsValidIndex(SectionIndex))
	{
		return INDEX_NONE;
	}
	int32 SlotIndex = LOD.RenderSections[SectionIndex].MaterialIndex;
	if (const FSkeletalMeshLODInfo* LODInfo =
		SkeletalMesh.GetLODInfo(LODIndex))
	{
		if (LODInfo->LODMaterialMap.IsValidIndex(SectionIndex) &&
			SkeletalMesh.IsValidMaterialIndex(
				LODInfo->LODMaterialMap[SectionIndex]))
		{
			SlotIndex = LODInfo->LODMaterialMap[SectionIndex];
		}
	}
	return SlotIndex;
}

bool FillSkeletalAdditionalDrawLodLayouts(
	USkeletalMesh& SkeletalMesh,
	FlilToonAdditionalMaterialDrawBinding& Binding)
{
	const FSkeletalMeshRenderData* RenderData =
		SkeletalMesh.GetResourceForRendering();
	if (!RenderData || !RenderData->IsLODDataReady() ||
		RenderData->LODRenderData.IsEmpty())
	{
		return false;
	}
	Binding.ExpectedLodLayouts.SetNum(RenderData->LODRenderData.Num());
	for (int32 LODIndex = 0;
		 LODIndex < RenderData->LODRenderData.Num();
		 ++LODIndex)
	{
		const FSkeletalMeshLODRenderData& LOD =
			RenderData->LODRenderData[LODIndex];
		FlilToonAdditionalMaterialDrawLodLayout& Layout =
			Binding.ExpectedLodLayouts[LODIndex];
		Layout.EffectiveMaterialSlotIndicesBySection.Reserve(
			LOD.RenderSections.Num());
		for (int32 SectionIndex = 0;
			 SectionIndex < LOD.RenderSections.Num();
			 ++SectionIndex)
		{
			Layout.EffectiveMaterialSlotIndicesBySection.Add(
				GetEffectiveSkeletalSlotIndexForAdditionalDraw(
					SkeletalMesh,
					LOD,
					LODIndex,
					SectionIndex));
		}
	}
	return true;
}

void BuildSimulatedStaticPolygonGroupNames(
	const FUnityFbxMeshMaterialLayout& RawLayout,
	const bool bKeepNamespace,
	TArray<FName>& OutNames)
{
	OutNames.Reset(RawLayout.PolygonGroups.Num());
	TSet<FName> ExistingNames;
	for (int32 PolygonGroupIndex = 0;
		 PolygonGroupIndex < RawLayout.PolygonGroups.Num();
		 ++PolygonGroupIndex)
	{
		const FUnityFbxMeshMaterialPart& RawPart =
			RawLayout.PolygonGroups[PolygonGroupIndex];
		const FString& ImportedName = bKeepNamespace
			? RawPart.ImportedMaterialNameWithNamespace
			: RawPart.ImportedMaterialName;
		const FName SourceName = ImportedName.IsEmpty()
			? NAME_None
			: FName(*ImportedName);
		FName FinalName = SourceName;
		if (ExistingNames.Contains(SourceName))
		{
			FinalName = FName(*(
				SourceName.ToString() +
				TEXT("_Section") +
				FString::FromInt(PolygonGroupIndex)));
		}
		ExistingNames.Add(FinalName);
		OutNames.Add(FinalName);
	}
}

bool GetStaticMeshDescriptionPolygonGroupNames(
	const UStaticMesh& StaticMesh,
	const int32 LODIndex,
	TArray<FName>& OutNames)
{
	OutNames.Reset();
#if WITH_EDITORONLY_DATA
	const FMeshDescription* MeshDescription =
		StaticMesh.GetMeshDescription(LODIndex);
	static const FName ImportedMaterialSlotNameAttribute(
		TEXT("ImportedMaterialSlotName"));
	if (!MeshDescription ||
		!MeshDescription->PolygonGroupAttributes().HasAttribute(
			ImportedMaterialSlotNameAttribute))
	{
		return false;
	}
	const auto ImportedNames =
		MeshDescription->PolygonGroupAttributes().GetAttributesRef<FName>(
			ImportedMaterialSlotNameAttribute);
	OutNames.Reserve(MeshDescription->PolygonGroups().Num());
	for (const FPolygonGroupID PolygonGroupId :
		 MeshDescription->PolygonGroups().GetElementIDs())
	{
		OutNames.Add(ImportedNames[PolygonGroupId]);
	}
	return true;
#else
	return false;
#endif
}

bool FillExactStaticAdditionalDrawProof(
	UStaticMesh& StaticMesh,
	const FUnityFbxMeshMaterialLayout& RawLayout,
	const int32 TargetSubMeshIndex,
	FlilToonAdditionalMaterialDrawBinding& Binding)
{
	const FStaticMeshRenderData* RenderData = StaticMesh.GetRenderData();
	if (!RenderData || RenderData->LODResources.IsEmpty() ||
		!RawLayout.PolygonGroups.IsValidIndex(TargetSubMeshIndex))
	{
		return false;
	}

	TArray<FName> LODZeroPolygonGroupNames;
	if (!GetStaticMeshDescriptionPolygonGroupNames(
			StaticMesh,
			0,
			LODZeroPolygonGroupNames))
	{
		return false;
	}
	TArray<FName> NonNamespacedRawNames;
	TArray<FName> NamespacedRawNames;
	BuildSimulatedStaticPolygonGroupNames(
		RawLayout,
		false,
		NonNamespacedRawNames);
	BuildSimulatedStaticPolygonGroupNames(
		RawLayout,
		true,
		NamespacedRawNames);
	if (LODZeroPolygonGroupNames != NonNamespacedRawNames &&
		LODZeroPolygonGroupNames != NamespacedRawNames)
	{
		return false;
	}

	const TArray<FStaticMaterial>& StaticMaterials =
		StaticMesh.GetStaticMaterials();
	const FStaticMeshLODResources& LODZero =
		RenderData->LODResources[0];
	if (LODZero.Sections.Num() != LODZeroPolygonGroupNames.Num() ||
		!LODZero.Sections.IsValidIndex(TargetSubMeshIndex))
	{
		return false;
	}
	for (int32 SectionIndex = 0;
		 SectionIndex < LODZero.Sections.Num();
		 ++SectionIndex)
	{
		const int32 SlotIndex = LODZero.Sections[SectionIndex].MaterialIndex;
		if (!StaticMaterials.IsValidIndex(SlotIndex) ||
#if WITH_EDITORONLY_DATA
			StaticMaterials[SlotIndex].ImportedMaterialSlotName !=
				LODZeroPolygonGroupNames[SectionIndex]
#else
			true
#endif
			)
		{
			return false;
		}
	}

	const int32 TargetSlotIndex =
		LODZero.Sections[TargetSubMeshIndex].MaterialIndex;
	if (!StaticMaterials.IsValidIndex(TargetSlotIndex) ||
		LODZero.Sections[TargetSubMeshIndex].NumTriangles == 0)
	{
		return false;
	}
	const FName TargetSlotName =
		StaticMaterials[TargetSlotIndex].MaterialSlotName;
	if (TargetSlotName.IsNone())
	{
		return false;
	}
	int32 TargetSlotNameCount = 0;
	for (const FStaticMaterial& Material : StaticMaterials)
	{
		TargetSlotNameCount +=
			Material.MaterialSlotName == TargetSlotName ? 1 : 0;
	}
	if (TargetSlotNameCount != 1)
	{
		return false;
	}

	Binding.TargetMaterialSlotIndex = TargetSlotIndex;
	Binding.TargetMaterialSlotName = TargetSlotName;
	Binding.ExpectedLodLayouts.SetNum(RenderData->LODResources.Num());
	for (int32 LODIndex = 0;
		 LODIndex < RenderData->LODResources.Num();
		 ++LODIndex)
	{
		const FStaticMeshLODResources& LOD =
			RenderData->LODResources[LODIndex];
		TArray<FName> PolygonGroupNames;
		if (!GetStaticMeshDescriptionPolygonGroupNames(
				StaticMesh,
				LODIndex,
				PolygonGroupNames) ||
			LOD.Sections.Num() != PolygonGroupNames.Num() ||
			PolygonGroupNames != LODZeroPolygonGroupNames ||
			!LOD.Sections.IsValidIndex(TargetSubMeshIndex) ||
			LOD.Sections[TargetSubMeshIndex].MaterialIndex != TargetSlotIndex ||
			LOD.Sections[TargetSubMeshIndex].NumTriangles == 0)
		{
			return false;
		}
		FlilToonAdditionalMaterialDrawLodLayout& Layout =
			Binding.ExpectedLodLayouts[LODIndex];
		Layout.EffectiveMaterialSlotIndicesBySection.Reserve(
			LOD.Sections.Num());
		for (int32 SectionIndex = 0;
			 SectionIndex < LOD.Sections.Num();
			 ++SectionIndex)
		{
			const FStaticMeshSection& Section = LOD.Sections[SectionIndex];
			Layout.EffectiveMaterialSlotIndicesBySection.Add(
				Section.MaterialIndex);
			if (!StaticMaterials.IsValidIndex(Section.MaterialIndex) ||
#if WITH_EDITORONLY_DATA
				StaticMaterials[Section.MaterialIndex]
					.ImportedMaterialSlotName != PolygonGroupNames[SectionIndex]
#else
				true
#endif
				)
			{
				return false;
			}
		}
		FlilToonAdditionalMaterialDrawSection& Target =
			Binding.Sections.AddDefaulted_GetRef();
		Target.LODIndex = LODIndex;
		Target.SectionIndex = TargetSubMeshIndex;
		Target.ExpectedMaterialSlotIndex = TargetSlotIndex;
		Target.ExpectedMaterialSlotName = TargetSlotName;
	}
	return true;
}

void ReportAdditionalMaterialDrawSkipped(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	UObject* Mesh,
	const FString& Reason,
	const int32 MaterialIndex = INDEX_NONE)
{
	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Warning,
		TEXT("AdditionalMaterialDrawUnresolved"),
		FString::Printf(
			TEXT("%s / %s%s: skipped a Unity repeated material draw because %s. No model name, slot-name heuristic, or array-order fallback was used."),
			*GetPrefabDisplayName(Renderers),
			Mesh ? *Mesh->GetName() : TEXT("<null>"),
			MaterialIndex == INDEX_NONE
				? TEXT("")
				: *FString::Printf(TEXT(" / material index %d"), MaterialIndex),
			*Reason),
		GetPrefabUnityGuid(Renderers),
		GetPrefabUnityPath(Renderers),
		Mesh);
}

static void ReportAdditionalMaterialMissing(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers, UObject* Mesh, int32 MaterialIndex)
{
	AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("AdditionalMaterialReferenceMissing"),
		FString::Printf(TEXT("Material %d is missing or ambiguous; like Unity, it is not drawn (its array position is kept)."), MaterialIndex),
		GetPrefabUnityGuid(Renderers), GetPrefabUnityPath(Renderers), Mesh);
}

bool FindUniqueStaticMeshGuidForAdditionalDraw(
	const FlilToonUnityPackageImportContext& Context,
	const UStaticMesh* StaticMesh,
	FString& OutGuid)
{
	OutGuid.Reset();
	for (const TPair<FString, TArray<UStaticMesh*>>& Pair :
		 Context.StaticMeshesByGuid)
	{
		if (!Pair.Value.Contains(StaticMesh))
		{
			continue;
		}
		if (!OutGuid.IsEmpty() &&
			!OutGuid.Equals(Pair.Key, ESearchCase::IgnoreCase))
		{
			OutGuid.Reset();
			return false;
		}
		OutGuid = Pair.Key;
	}
	return !OutGuid.IsEmpty();
}

/** Uses decoded source topology, never the converter's padded material array. */
static TArray<FlilToonAdditionalMaterialDrawBinding> ResolveSerializedAdditionalDraws(
	FlilToonUnityPackageImportContext& Context, const FUnityPrefabRendererData& Renderer,
	USkeletalMesh* Skeletal, UStaticMesh* Static)
{
	TArray<FlilToonAdditionalMaterialDrawBinding> Result;
	UObject* Mesh = Skeletal ? static_cast<UObject*>(Skeletal) : Static;
	const auto* Source = Context.SerializedMeshMaterialLayouts.Find(Mesh);
	const int32 MaterialCount = ResolveEffectiveRendererMaterialCountForAdditionalDraw(Renderer, nullptr);
	FUnityAdditionalMaterialReplayPlan Plan;
	if (!Source || !BuildUnityAdditionalMaterialReplayPlan(Source->SubMeshCount, MaterialCount, Plan) ||
		Plan.AdditionalMaterialIndices.IsEmpty()) { return Result; }

	if ((Skeletal && !Skeletal->GetMaterials().IsValidIndex(Plan.TargetSubMeshIndex)) ||
		(Static && !Static->GetStaticMaterials().IsValidIndex(Plan.TargetSubMeshIndex)))
	{
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("SerializedMaterialSlotsChanged"),
			TEXT("Generated material slots no longer match decoded submeshes."), Renderer.Mesh.Guid);
		return Result;
	}

	FlilToonAdditionalMaterialDrawBinding Binding;
	Binding.Source = ElilToonAdditionalMaterialBindingSource::UnityImport;
	Binding.ExpectedMesh = Mesh;
	Binding.ImportIdentity = MakeUnitySerializedRendererKey(Renderer);
	Binding.TargetMaterialSlotIndex = Plan.TargetSubMeshIndex;
	Binding.TargetMaterialSlotName = Skeletal
		? Skeletal->GetMaterials()[Plan.TargetSubMeshIndex].MaterialSlotName
		: Static->GetStaticMaterials()[Plan.TargetSubMeshIndex].MaterialSlotName;
	bool bValid = true;
	if (Skeletal)
	{
		bValid = FillSkeletalAdditionalDrawLodLayouts(*Skeletal, Binding);
	}
	else if (const auto* Data = Static->GetRenderData())
	{
		for (const auto& Lod : Data->LODResources)
		{
			auto& Layout = Binding.ExpectedLodLayouts.AddDefaulted_GetRef();
			for (const auto& Section : Lod.Sections) { Layout.EffectiveMaterialSlotIndicesBySection.Add(Section.MaterialIndex); }
		}
	}
	else { bValid = false; }
	bValid &= Binding.ExpectedLodLayouts.Num() == Source->SubMeshBySectionByLod.Num();
	for (int32 Lod = 0; bValid && Lod < Binding.ExpectedLodLayouts.Num(); ++Lod)
	{
		const auto& Slots = Binding.ExpectedLodLayouts[Lod].EffectiveMaterialSlotIndicesBySection;
		bValid &= Slots == Source->SubMeshBySectionByLod[Lod];
		for (int32 Section = 0; bValid && Section < Slots.Num(); ++Section)
		{
			if (Slots[Section] != Plan.TargetSubMeshIndex) { continue; }
			const bool bDrawable = Skeletal
				? Skeletal->GetResourceForRendering()->LODRenderData[Lod].RenderSections[Section].NumTriangles > 0 &&
					!Skeletal->GetResourceForRendering()->LODRenderData[Lod].RenderSections[Section].bDisabled
				: Static->GetRenderData()->LODResources[Lod].Sections[Section].NumTriangles > 0;
			if (!bDrawable) { continue; }
			auto& Target = Binding.Sections.AddDefaulted_GetRef();
			Target.LODIndex = Lod; Target.SectionIndex = Section;
			Target.ExpectedMaterialSlotIndex = Slots[Section];
			Target.ExpectedMaterialSlotName = Binding.TargetMaterialSlotName;
		}
	}
	if (!bValid || Binding.Sections.IsEmpty())
	{
		Binding.ImportedResolution = ElilToonAdditionalMaterialBindingStatus::Unresolved;
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("SerializedAdditionalMaterialUnresolved"),
			TEXT("No proven drawable sections for the final source submesh; additional materials are retained without drawing."),
			Renderer.Mesh.Guid, Renderer.Source ? Renderer.Source->UnityPath : FString(), Mesh);
	}
	for (const int32 Index : Plan.AdditionalMaterialIndices)
	{
		UMaterialInterface* Material = nullptr;
		if (!ResolveEffectiveAdditionalDrawMaterial(Context, Renderer, nullptr, Index, Material))
		{
			Material = nullptr;
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("SerializedAdditionalMaterialMissing"),
				FString::Printf(TEXT("%s material %d is unresolved; like Unity, it is not drawn (its position is kept)."), *Renderer.RendererPath, Index),
				Renderer.Mesh.Guid, Renderer.Source ? Renderer.Source->UnityPath : FString(), Mesh);
		}
		Binding.ImportedMaterials.Add(Material);
	}
	Result.Add(MoveTemp(Binding));
	return Result;
}

TArray<FlilToonAdditionalMaterialDrawBinding>
ResolveSkeletalMeshAdditionalMaterialDrawBindingsForPrefab(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	USkeletalMesh* SkeletalMesh,
	const bool bHasCompleteRendererInventory)
{
	TArray<FlilToonAdditionalMaterialDrawBinding> Result;
	if (!SkeletalMesh || Renderers.IsEmpty())
	{
		return Result;
	}
	if (Context.SerializedMeshMaterialLayouts.Contains(SkeletalMesh))
	{
		for (const auto* Renderer : Renderers)
		{
			if (Renderer && FindUnitySerializedSkeletalMesh(Context, *Renderer) == SkeletalMesh)
			{
				return ResolveSerializedAdditionalDraws(Context, *Renderer, SkeletalMesh, nullptr);
			}
		}
		return Result;
	}
	const FString MeshGuid = FindSkeletalMeshUnityGuid(Context, SkeletalMesh);
	const FUnityFbxMaterialMap* MaterialMap =
		FindOrBuildUnityFbxMaterialMap(Context, MeshGuid);
	if (MeshGuid.IsEmpty() || !MaterialMap)
	{
		return Result;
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
		!SectionMap.bComplete)
	{
		return Result;
	}
	const FSkeletalMeshRenderData* RenderData =
		SkeletalMesh->GetResourceForRendering();
	if (!RenderData || !RenderData->IsLODDataReady() ||
		SectionMap.SectionsByLod.Num() != RenderData->LODRenderData.Num())
	{
		return Result;
	}
	for (int32 LODIndex = 0;
		 LODIndex < SectionMap.SectionsByLod.Num();
		 ++LODIndex)
	{
		if (SectionMap.SectionsByLod[LODIndex].Num() !=
			RenderData->LODRenderData[LODIndex].RenderSections.Num())
		{
			return Result;
		}
	}

	FUnityCombinedModelPrefabPlacementState CombinedPlacement;
	const EUnityCombinedModelPrefabPlacementResolution PlacementResolution =
		ResolveUnityCombinedModelPrefabPlacementState(
			Context,
			Renderers,
			MeshGuid,
			CombinedPlacement);
	if (PlacementResolution ==
		EUnityCombinedModelPrefabPlacementResolution::Ambiguous)
	{
		return Result;
	}

	TMap<FString, const FUnityPrefabRendererData*> DirectRenderersByMeshUid;
	if (PlacementResolution ==
		EUnityCombinedModelPrefabPlacementResolution::Missing)
	{
		if (!bHasCompleteRendererInventory)
		{
			return Result;
		}
		TArray<const FUnityPrefabRendererData*> DirectRenderers;
		for (const FUnityPrefabRendererData* Renderer : Renderers)
		{
			if (Renderer && !Renderer->bSynthesizedFromModelPrefab &&
				!Renderer->bModelPrefabRendererSection &&
				Renderer->Mesh.FileId != 0 &&
				Renderer->Mesh.Guid.Equals(
					MeshGuid,
					ESearchCase::IgnoreCase))
			{
				DirectRenderers.Add(Renderer);
			}
		}
		if (DirectRenderers.IsEmpty() ||
			!BuildExactDirectRenderersByMeshUid(
				Context,
				DirectRenderers,
				MeshGuid,
				DirectRenderersByMeshUid))
		{
			return Result;
		}
	}

	TMap<FString, FAdditionalSkeletalRawOwner> OwnersByKey;
	for (const TArray<FExactFbxSkeletalSectionOccurrence>& LOD :
		 SectionMap.SectionsByLod)
	{
		for (const FExactFbxSkeletalSectionOccurrence& Occurrence : LOD)
		{
			if (!MaterialMap->NodeMaterials.IsValidIndex(
					Occurrence.RawMaterialIndex))
			{
				return {};
			}
			const FUnityFbxMaterialInfo& Raw =
				MaterialMap->NodeMaterials[Occurrence.RawMaterialIndex];
			if (Raw.RendererFileId == 0 || Raw.MeshUid.IsEmpty())
			{
				continue;
			}
			const FString OwnerKey = FString::Printf(
				TEXT("%lld|%s|%s"),
				Raw.RendererFileId,
				*Raw.MeshUid,
				*Raw.ImportedNodeUid);
			FAdditionalSkeletalRawOwner& Owner =
				OwnersByKey.FindOrAdd(OwnerKey);
			Owner.RendererFileId = Raw.RendererFileId;
			Owner.MeshUid = Raw.MeshUid;
			Owner.ImportedNodeUid = Raw.ImportedNodeUid;
		}
	}

	TArray<FString> OwnerKeys;
	OwnersByKey.GetKeys(OwnerKeys);
	OwnerKeys.Sort();
	for (const FString& OwnerKey : OwnerKeys)
	{
		const FAdditionalSkeletalRawOwner& Owner =
			OwnersByKey.FindChecked(OwnerKey);
		const FUnityFbxMeshMaterialLayout* Layout =
			MaterialMap->MeshMaterialLayoutsByMeshUid.Find(Owner.MeshUid);
		if (!Layout || Layout->bAmbiguous || Layout->PolygonGroups.IsEmpty())
		{
			continue;
		}

		TArray<int32> RawIndicesBySubMesh;
		RawIndicesBySubMesh.Reserve(Layout->PolygonGroups.Num());
		bool bTopologyProven = true;
		for (int32 SubMeshIndex = 0;
			 SubMeshIndex < Layout->PolygonGroups.Num();
			 ++SubMeshIndex)
		{
			const FUnityFbxMeshMaterialPart& Part =
				Layout->PolygonGroups[SubMeshIndex];
			int32 MatchingRawIndex = INDEX_NONE;
			for (int32 RawIndex = 0;
				 RawIndex < MaterialMap->NodeMaterials.Num();
				 ++RawIndex)
			{
				const FUnityFbxMaterialInfo& Candidate =
					MaterialMap->NodeMaterials[RawIndex];
				if (Candidate.RendererFileId != Owner.RendererFileId ||
					!Candidate.MeshUid.Equals(
						Owner.MeshUid,
						ESearchCase::CaseSensitive) ||
					(!Owner.ImportedNodeUid.IsEmpty() &&
					 !Candidate.ImportedNodeUid.Equals(
						 Owner.ImportedNodeUid,
						 ESearchCase::CaseSensitive)) ||
					Candidate.NodeMaterialIndex != Part.RawMaterialIndex ||
					Candidate.UnityMaterialIndex != SubMeshIndex)
				{
					continue;
				}
				if (MatchingRawIndex != INDEX_NONE)
				{
					bTopologyProven = false;
					break;
				}
				MatchingRawIndex = RawIndex;
			}
			if (!bTopologyProven || MatchingRawIndex == INDEX_NONE)
			{
				bTopologyProven = false;
				break;
			}
			RawIndicesBySubMesh.Add(MatchingRawIndex);
		}
		if (!bTopologyProven)
		{
			continue;
		}

		const FUnityPrefabObjectAliasData* Alias = nullptr;
		const FUnityPrefabRendererData* Renderer = nullptr;
		bool bVisible = true;
		FString PlacementGuid;
		FString PrefabIdentity;
		if (PlacementResolution ==
			EUnityCombinedModelPrefabPlacementResolution::Unique)
		{
			Alias = CombinedPlacement.FindRendererAlias(
				Owner.RendererFileId);
			if (!Alias ||
				!ResolveUnityPrefabAliasFinalVisibility(*Alias, bVisible))
			{
				continue;
			}
			PlacementGuid = CombinedPlacement.AssetGuid;
			PrefabIdentity = CombinedPlacement.PrefabInstanceIdentity;
		}
		else
		{
			const FUnityPrefabRendererData* const* Found =
				DirectRenderersByMeshUid.Find(Owner.MeshUid);
			Renderer = Found ? *Found : nullptr;
			bVisible = Renderer && Renderer->IsVisible();
			PlacementGuid = Renderer && Renderer->Source
				? Renderer->Source->UnityGuid
				: FString();
			PrefabIdentity = Renderer
				? Renderer->PrefabInstanceIdentity
				: FString();
		}
		if (!Alias && !Renderer)
		{
			continue;
		}

		const int32 SubMeshCount = Layout->PolygonGroups.Num();
		const int32 EffectiveMaterialCount = Alias
			? ResolveUnityPrefabAliasMaterialCountForAdditionalDraw(*Alias)
			: ResolveEffectiveRendererMaterialCountForAdditionalDraw(
				*Renderer,
				nullptr);
		FUnityAdditionalMaterialReplayPlan ReplayPlan;
		if (EffectiveMaterialCount == INDEX_NONE ||
			!BuildUnityAdditionalMaterialReplayPlan(
				SubMeshCount,
				EffectiveMaterialCount,
				ReplayPlan) ||
			ReplayPlan.AdditionalMaterialIndices.IsEmpty())
		{
			continue;
		}

		if (!RawIndicesBySubMesh.IsValidIndex(ReplayPlan.TargetSubMeshIndex))
		{
			continue;
		}
		const int32 LastRawIndex =
			RawIndicesBySubMesh[ReplayPlan.TargetSubMeshIndex];
		int32 TargetSlotIndex = INDEX_NONE;
		FlilToonAdditionalMaterialDrawBinding Binding;
		Binding.Source = ElilToonAdditionalMaterialBindingSource::UnityImport;
		Binding.ExpectedMesh = SkeletalMesh;
		Binding.bImportedRendererVisible = bVisible;
		Binding.ImportIdentity = MakeOpaqueAdditionalDrawIdentity(
			MeshGuid,
			PlacementGuid,
			Owner.RendererFileId,
			PrefabIdentity,
			Owner.MeshUid);
		for (int32 LODIndex = 0;
			 LODIndex < SectionMap.SectionsByLod.Num();
			 ++LODIndex)
		{
			const TArray<FExactFbxSkeletalSectionOccurrence>& Occurrences =
				SectionMap.SectionsByLod[LODIndex];
			for (int32 SectionIndex = 0;
				 SectionIndex < Occurrences.Num();
				 ++SectionIndex)
			{
				const FExactFbxSkeletalSectionOccurrence& Occurrence =
					Occurrences[SectionIndex];
				if (Occurrence.RawMaterialIndex != LastRawIndex)
				{
					continue;
				}
				if (TargetSlotIndex != INDEX_NONE &&
					TargetSlotIndex != Occurrence.EffectiveMaterialSlotIndex)
				{
					Binding.ImportedResolution =
						ElilToonAdditionalMaterialBindingStatus::Ambiguous;
					break;
				}
				TargetSlotIndex = Occurrence.EffectiveMaterialSlotIndex;
				if (!RenderData->LODRenderData[LODIndex]
						.RenderSections.IsValidIndex(SectionIndex) ||
					RenderData->LODRenderData[LODIndex]
						.RenderSections[SectionIndex].bDisabled ||
					RenderData->LODRenderData[LODIndex]
						.RenderSections[SectionIndex].NumTriangles == 0)
				{
					Binding.ImportedResolution =
						ElilToonAdditionalMaterialBindingStatus::Unresolved;
					break;
				}
				FlilToonAdditionalMaterialDrawSection& Target =
					Binding.Sections.AddDefaulted_GetRef();
				Target.LODIndex = LODIndex;
				Target.SectionIndex = SectionIndex;
				Target.ExpectedMaterialSlotIndex = TargetSlotIndex;
			}
			if (Binding.ImportedResolution != ElilToonAdditionalMaterialBindingStatus::Resolved) { break; }
		}
		if (!SkeletalMesh->GetMaterials().IsValidIndex(TargetSlotIndex) ||
			Binding.Sections.IsEmpty())
		{
			continue;
		}
		Binding.TargetMaterialSlotIndex = TargetSlotIndex;
		Binding.TargetMaterialSlotName =
			SkeletalMesh->GetMaterials()[TargetSlotIndex].MaterialSlotName;
		for (FlilToonAdditionalMaterialDrawSection& Target : Binding.Sections)
		{
			Target.ExpectedMaterialSlotName = Binding.TargetMaterialSlotName;
		}
		if (!FillSkeletalAdditionalDrawLodLayouts(*SkeletalMesh, Binding))
		{
			continue;
		}

		bool bAnyMaterialResolved = false;
		for (const int32 MaterialIndex :
			 ReplayPlan.AdditionalMaterialIndices)
		{
			UMaterialInterface* Material = nullptr;
			const bool bResolved = Alias
				? ResolveEffectiveAdditionalDrawMaterial(
					Context,
					*Alias,
					MaterialIndex,
					Material)
				: ResolveEffectiveAdditionalDrawMaterial(
					Context,
					*Renderer,
					nullptr,
					MaterialIndex,
					Material);
			if (!bResolved)
			{
				ReportAdditionalMaterialMissing(Context, Renderers, SkeletalMesh, MaterialIndex);
				Material = nullptr;
			}
			Binding.ImportedMaterials.Add(Material);
			bAnyMaterialResolved = true;
		}
		if (!bAnyMaterialResolved &&
			Binding.ImportedResolution ==
				ElilToonAdditionalMaterialBindingStatus::Resolved)
		{
			Binding.ImportedResolution =
				ElilToonAdditionalMaterialBindingStatus::Unresolved;
		}
		AppendOrMergeImportedAdditionalDrawBinding(
			Result,
			MoveTemp(Binding));
	}
	return Result;
}

TArray<FlilToonAdditionalMaterialDrawBinding>
ResolveStaticMeshAdditionalMaterialDrawBindingsForPrefab(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FUnityPrefabRendererData* Renderer,
	UStaticMesh* StaticMesh)
{
	TArray<FlilToonAdditionalMaterialDrawBinding> Result;
	if (!Renderer || !StaticMesh || Renderer->bSkinned)
	{
		return Result;
	}
	if (Context.SerializedMeshMaterialLayouts.Contains(StaticMesh))
	{
		return ResolveSerializedAdditionalDraws(Context, *Renderer, nullptr, StaticMesh);
	}
	FString MeshGuid;
	if (!FindUniqueStaticMeshGuidForAdditionalDraw(
			Context,
			StaticMesh,
			MeshGuid) ||
		!Renderer->Mesh.Guid.Equals(MeshGuid, ESearchCase::IgnoreCase) ||
		Renderer->Mesh.FileId == 0)
	{
		return Result;
	}
	const TMap<int64, FString>* MeshUids =
		FindModelMeshUidsBySubassetFileId(Context, MeshGuid);
	const FString* MeshUid = MeshUids
		? MeshUids->Find(Renderer->Mesh.FileId)
		: nullptr;
	const FUnityFbxMaterialMap* MaterialMap =
		FindOrBuildUnityFbxMaterialMap(Context, MeshGuid);
	const FUnityFbxMeshMaterialLayout* Layout =
		MaterialMap && MeshUid
			? MaterialMap->MeshMaterialLayoutsByMeshUid.Find(*MeshUid)
			: nullptr;
	if (!MeshUid || MeshUid->IsEmpty() || !Layout || Layout->bAmbiguous ||
		Layout->PolygonGroups.IsEmpty())
	{
		return Result;
	}

	const int32 SubMeshCount = Layout->PolygonGroups.Num();
	const int32 EffectiveMaterialCount =
		ResolveEffectiveRendererMaterialCountForAdditionalDraw(
			*Renderer,
			nullptr);
	FUnityAdditionalMaterialReplayPlan ReplayPlan;
	if (EffectiveMaterialCount == INDEX_NONE ||
		!BuildUnityAdditionalMaterialReplayPlan(
			SubMeshCount,
			EffectiveMaterialCount,
			ReplayPlan) ||
		ReplayPlan.AdditionalMaterialIndices.IsEmpty())
	{
		return Result;
	}
	FlilToonAdditionalMaterialDrawBinding Binding;
	Binding.Source = ElilToonAdditionalMaterialBindingSource::UnityImport;
	Binding.ExpectedMesh = StaticMesh;
	Binding.ImportIdentity = MakeOpaqueAdditionalDrawIdentity(
		MeshGuid,
		Renderer->Source ? Renderer->Source->UnityGuid : FString(),
		Renderer->UnityFileId,
		Renderer->PrefabInstanceIdentity,
		*MeshUid);
	if (!FillExactStaticAdditionalDrawProof(
			*StaticMesh,
			*Layout,
			ReplayPlan.TargetSubMeshIndex,
			Binding))
	{
		ReportAdditionalMaterialDrawSkipped(
			Context,
			Renderers,
			StaticMesh,
			TEXT("the raw polygon-group sequence and every render LOD do not prove one exact target section"));
		return Result;
	}

	for (const int32 MaterialIndex : ReplayPlan.AdditionalMaterialIndices)
	{
		UMaterialInterface* Material = nullptr;
		if (!ResolveEffectiveAdditionalDrawMaterial(
				Context,
				*Renderer,
				nullptr,
				MaterialIndex,
				Material))
		{
			ReportAdditionalMaterialMissing(Context, Renderers, StaticMesh, MaterialIndex);
			Material = nullptr;
		}
		Binding.ImportedMaterials.Add(Material);
	}
	if (Binding.ImportedMaterials.IsEmpty())
	{
		Binding.ImportedResolution =
			ElilToonAdditionalMaterialBindingStatus::Unresolved;
	}
	Result.Add(MoveTemp(Binding));
	return Result;
}
