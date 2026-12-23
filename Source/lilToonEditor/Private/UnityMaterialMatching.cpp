#include "UnityMaterialSlotResolver.h"
#include "UnityModelMaterialDefaults.h"
#include "UnityMaterialSlotResolverInternal.h"
#include "UnityFbxAssetImporter.h"
#include "UnityModelMetaParser.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackageImporterLog.h"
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
#include "Materials/MaterialInstanceConstant.h"
#include "lilToonHostMaterial.h"
#include "lilToonHostMaterialWriter.h"
#include "lilToonUnityPackageImporterInternal.h"
#include "lilToonImportReport.h"
#include <initializer_list>

#include "UnityMaterialSlotResolverShared.h"

using namespace UE::lilToon::UnityPackage::Private;

namespace UE::lilToon::UnityPackage::Private
{
static UMaterialInstanceConstant* CreateGeneratedMaterial(
	FlilToonUnityPackageImportContext& Context,
	const TCHAR* AssetName,
	const TCHAR* SourceLabel,
	const FlilToonMaterialDefinition& Definition)
{
	const FString PackageName = MakeLongPackagePath(Context.DestinationRoot, TEXT("Materials"), TEXT("MI_"), AssetName);
	UPackage* Package = CreatePackage(*PackageName);
	UMaterialInstanceConstant* Material = NewObject<UMaterialInstanceConstant>(
		Package, *GetPackageObjectName(PackageName), RF_Public | RF_Standalone | RF_Transactional);
	::lilToon::Host::WriteMaterialInstance(Definition, *Material);
	FAssetRegistryModule::AssetCreated(Material);
	Package->MarkPackageDirty();
	AddGeneratedAsset(Context, TEXT("MaterialInstance"), FString(), SourceLabel, Material);
	return Material;
}

UMaterialInstanceConstant* GetOrCreateInvisibleMaterial(FlilToonUnityPackageImportContext& Context)
{
	if (!Context.InvisibleMaterial)
	{
		FlilToonMaterialDefinition Definition;
		Definition.Main.bInvisible = true;
		Definition.RenderState.BlendMode = ElilToonBlendMode::Cutout;
		Definition.Outline.bUseOutline = false;
		Definition.Lighting.bUseShadow = false;
		Context.InvisibleMaterial = CreateGeneratedMaterial(Context, TEXT("lilToon_Invisible"), TEXT("Generated/InvisibleRendererSlot"), Definition);
	}
	return Context.InvisibleMaterial;
}

UMaterialInstanceConstant* GetOrCreateUnityDefaultMaterial(FlilToonUnityPackageImportContext& Context)
{
	if (!Context.UnityDefaultMaterial)
	{
		// Unity's built-in default diffuse Material: opaque white.
		FlilToonMaterialDefinition Definition;
		Definition.Outline.bUseOutline = false;
		Context.UnityDefaultMaterial = CreateGeneratedMaterial(Context, TEXT("Unity_DefaultMaterial"), TEXT("Generated/UnityDefaultMaterial"), Definition);
	}
	return Context.UnityDefaultMaterial;
}

void ReportUnityMaterialSlotGuessed(
	FlilToonUnityPackageImportContext& Context,
	const FString& OwnerLabel,
	const FString& SlotName,
	const UMaterialInterface* Material,
	const FString& Method,
	const FString& WhyNotByRule,
	const FString& UnityGuid,
	const FString& UnityPath,
	UObject* Asset)
{
	const FString Key = FString::Printf(
		TEXT("%s|%s|%s|%s"),
		*OwnerLabel,
		*SlotName,
		Material ? *Material->GetPathName() : TEXT("None"),
		*Method);
	if (Context.ReportedGuessedMaterialSlots.Contains(Key))
	{
		return;
	}
	Context.ReportedGuessedMaterialSlots.Add(Key);
	const FString Message = FString::Printf(
		TEXT("%s / slot '%s' -> %s, guessed by %s. Unity's rules did not decide this slot: %s"),
		*OwnerLabel,
		*SlotName,
		Material ? *Material->GetName() : TEXT("(kept the mesh default)"),
		*Method,
		WhyNotByRule.IsEmpty() ? TEXT("no reason was recorded.") : *WhyNotByRule);
	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Warning,
		TEXT("MaterialSlotGuessed"),
		Message,
		UnityGuid,
		UnityPath,
		Asset);
	UE_LOG(LoglilToonUnityPackageImporter, Warning, TEXT("MaterialSlotGuessed: %s"), *Message);
}

TArray<UMaterialInterface*> ResolveRendererMaterials(FlilToonUnityPackageImportContext& Context, const FUnityPrefabRendererData* Renderer)
{
	TArray<UMaterialInterface*> Materials;
	if (Renderer)
	{
		for (const FUnityObjectRefLite& MaterialRef : Renderer->Materials)
		{
			if (UMaterialInstanceConstant* Material = FindImportedMaterialByRef(Context, MaterialRef))
			{
				Materials.Add(Material);
			}
			else
			{
				if (MaterialRef.IsValid() && Context.Report)
				{
					Context.Report->MissingDependencies.AddUnique(
						FString::Printf(TEXT("Material GUID %s"), *MaterialRef.Guid));
				}
				// A null Unity material is still an array element. Dropping it shifts
				// every following material index onto the wrong mesh section.
				Materials.Add(nullptr);
			}
		}
	}

	return Materials;
}

void GatherRendererVariantTokens(const FUnityPrefabRendererData* Renderer, TArray<FString>& OutTokens)
{
	if (!Renderer || !Renderer->Source)
	{
		return;
	}

	TArray<FString> PathParts;
	Renderer->Source->UnityPath.ParseIntoArray(PathParts, TEXT("/"), true);
	Renderer->RendererPath.ParseIntoArray(PathParts, TEXT("/"), true);
	PathParts.Add(FPaths::GetBaseFilename(Renderer->Source->UnityPath));
	PathParts.Add(Renderer->Name);

	for (const FString& Part : PathParts)
	{
		TArray<FString> NameParts;
		Part.ParseIntoArray(NameParts, TEXT("_"), true);
		NameParts.Add(Part);
		for (const FString& NamePart : NameParts)
		{
			const FString Token = NormalizeMaterialLookupKey(NamePart);
			if (!Token.IsEmpty() && Token != TEXT("prefab") && Token != TEXT("variant"))
			{
				OutTokens.AddUnique(Token);
			}
		}
	}
}

UMaterialInterface* ResolveMaterialBySlotName(FlilToonUnityPackageImportContext& Context, const FUnityPrefabRendererData* Renderer, const FString& SlotName)
{
	const FString SlotKey = NormalizeMaterialLookupKey(SlotName);
	if (SlotKey.IsEmpty())
	{
		return nullptr;
	}

	TArray<FString> CandidateKeys;
	TArray<FString> VariantTokens;
	GatherRendererVariantTokens(Renderer, VariantTokens);
	for (const FString& Token : VariantTokens)
	{
		CandidateKeys.Add(SlotKey + TEXT("_") + Token);
	}
	CandidateKeys.Add(SlotKey);

	for (const FString& CandidateKey : CandidateKeys)
	{
		if (UMaterialInstanceConstant* const* Material = Context.MaterialsByName.Find(CandidateKey))
		{
			return *Material;
		}
	}

	return nullptr;
}

TArray<FString> MakeMaterialSlotLookupKeys(const FString& SlotName)
{
	TArray<FString> Keys;
	const FString SlotKey = NormalizeMaterialLookupKey(SlotName);
	if (SlotKey.IsEmpty())
	{
		return Keys;
	}

	auto AddKeyAndNumericAlias = [&Keys](const FString& Key)
	{
		if (Key.IsEmpty())
		{
			return;
		}

		Keys.AddUnique(Key);
		int32 LastUnderscoreIndex = INDEX_NONE;
		if (!Key.FindLastChar(TEXT('_'), LastUnderscoreIndex))
		{
			return;
		}

		const FString Suffix = Key.Mid(LastUnderscoreIndex + 1);
		if (!Suffix.IsEmpty() && Suffix.IsNumeric())
		{
			Keys.AddUnique(Key.Left(LastUnderscoreIndex));
		}
	};

	AddKeyAndNumericAlias(SlotKey);

	const int32 SectionIndex = SlotKey.Find(TEXT("_section"), ESearchCase::IgnoreCase, ESearchDir::FromEnd);
	if (SectionIndex != INDEX_NONE)
	{
		AddKeyAndNumericAlias(SlotKey.Left(SectionIndex));
	}

	return Keys;
}

UMaterialInterface* ResolveModelMaterialRemapBySlotName(
	FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid,
	const FString& SlotName,
	FString* OutMaterialGuid)
{
	if (MeshGuid.IsEmpty())
	{
		return nullptr;
	}

	const TMap<FString, FUnityObjectRefLite>* Remaps = Context.ModelMaterialRemapsByGuid.Find(MeshGuid);
	if (!Remaps)
	{
		return nullptr;
	}

	for (const FString& SlotKey : MakeMaterialSlotLookupKeys(SlotName))
	{
		if (const FUnityObjectRefLite* MaterialRef = Remaps->Find(SlotKey))
		{
			if (OutMaterialGuid)
			{
				*OutMaterialGuid = MaterialRef->Guid;
			}
			if (UMaterialInstanceConstant* Material = FindImportedMaterialByRef(Context, *MaterialRef))
			{
				return Material;
			}
			if (MaterialRef->IsValid() && Context.Report)
			{
				Context.Report->MissingDependencies.AddUnique(FString::Printf(TEXT("Model material remap GUID %s"), *MaterialRef->Guid));
			}
			return nullptr;
		}
	}

	return nullptr;
}

TArray<FString> MakeMaterialLookupCandidates(const FUnityPrefabRendererData* Renderer, UMaterialInterface* Material)
{
	TArray<FString> Candidates;
	if (!Material)
	{
		return Candidates;
	}

	const FString MaterialKey = NormalizeMaterialLookupKey(Material->GetName());
	if (!MaterialKey.IsEmpty())
	{
		Candidates.AddUnique(MaterialKey);
	}

	TArray<FString> VariantTokens;
	GatherRendererVariantTokens(Renderer, VariantTokens);
	for (const FString& Token : VariantTokens)
	{
		for (int32 CandidateIndex = 0; CandidateIndex < Candidates.Num(); ++CandidateIndex)
		{
			const FString Candidate = Candidates[CandidateIndex];
			const FString Suffix = TEXT("_") + Token;
			if (Candidate.EndsWith(Suffix))
			{
				Candidates.AddUnique(Candidate.LeftChop(Suffix.Len()));
			}
		}
	}

	return Candidates;
}

bool ContainsAnyMaterialLookupToken(const FString& LookupKey, std::initializer_list<const TCHAR*> Tokens)
{
	for (const TCHAR* Token : Tokens)
	{
		if (LookupKey.Contains(Token))
		{
			return true;
		}
	}
	return false;
}

bool IsTransparentMaterialLookupKey(const FString& LookupKey)
{
	return ContainsAnyMaterialLookupToken(LookupKey, { TEXT("transparent"), TEXT("trans"), TEXT("alpha") });
}

bool IsTransparentMaterialSlotName(const FString& SlotName)
{
	return IsTransparentMaterialLookupKey(NormalizeMaterialLookupKey(SlotName));
}

bool ContainsTransparentSlotName(const TArray<FString>& SlotNames)
{
	for (const FString& SlotName : SlotNames)
	{
		if (IsTransparentMaterialSlotName(SlotName))
		{
			return true;
		}
	}
	return false;
}

bool IslilToonMaterialTransparentLike(const UMaterialInterface* Material)
{
	FLinearColor State;
	return Material && Material->GetVectorParameterValue(FMaterialParameterInfo(::lilToon::Host::State::Render), State) && State.R > 1.5f && State.R < 2.5f;
}

EUnityMaterialSemanticFamily GetUnityMaterialSemanticFamily(const FString& LookupKey)
{
	if (LookupKey.Contains(TEXT("matcap")))
	{
		return EUnityMaterialSemanticFamily::Matcap;
	}
	if (LookupKey.Contains(TEXT("bandage")))
	{
		return EUnityMaterialSemanticFamily::Bandage;
	}
	if (LookupKey.Contains(TEXT("facial")))
	{
		return EUnityMaterialSemanticFamily::Facial;
	}
	if (LookupKey.Contains(TEXT("eye")))
	{
		return EUnityMaterialSemanticFamily::Eye;
	}
	if (LookupKey.Contains(TEXT("hair2")))
	{
		return EUnityMaterialSemanticFamily::Hair2;
	}
	if (ContainsAnyMaterialLookupToken(
		LookupKey,
		{
			TEXT("costume"),
			TEXT("cloth"),
			TEXT("wear"),
			TEXT("jersey"),
			TEXT("shoe"),
			TEXT("sock"),
			TEXT("spats"),
			TEXT("underwear"),
			TEXT("bra"),
			TEXT("apron"),
			TEXT("ribbon"),
			TEXT("katyusha"),
			TEXT("hairpin"),
			TEXT("heart"),
			TEXT("band"),
			TEXT("accessory"),
			TEXT("skirt"),
			TEXT("pants"),
			TEXT("shirt"),
			TEXT("sleeve"),
			TEXT("glove"),
			TEXT("belt"),
			TEXT("tie"),
			TEXT("collar")
		}))
	{
		return EUnityMaterialSemanticFamily::Costume;
	}
	if (ContainsAnyMaterialLookupToken(LookupKey, { TEXT("hair"), TEXT("ear"), TEXT("tail") }))
	{
		return EUnityMaterialSemanticFamily::Hair;
	}
	if (LookupKey.Contains(TEXT("face")))
	{
		return EUnityMaterialSemanticFamily::Face;
	}
	if (ContainsAnyMaterialLookupToken(LookupKey, { TEXT("body"), TEXT("skin") }))
	{
		return EUnityMaterialSemanticFamily::Skin;
	}
	return EUnityMaterialSemanticFamily::None;
}

FString BuildSkeletalMeshSlotSectionSummary(const USkeletalMesh* SkeletalMesh, int32 SlotIndex)
{
	const FSkeletalMeshRenderData* RenderData = SkeletalMesh ? SkeletalMesh->GetResourceForRendering() : nullptr;
	if (!RenderData || !RenderData->LODRenderData.IsValidIndex(0))
	{
		return FString();
	}

	const FSkeletalMeshLODRenderData& LODData = RenderData->LODRenderData[0];
	TArray<FString> SectionIndices;
	for (int32 SectionIndex = 0; SectionIndex < LODData.RenderSections.Num(); ++SectionIndex)
	{
		if (LODData.RenderSections[SectionIndex].MaterialIndex == SlotIndex)
		{
			SectionIndices.Add(FString::FromInt(SectionIndex));
		}
	}

	if (SectionIndices.Num() == 0)
	{
		return FString();
	}

	return FString::Printf(TEXT("; LOD0 sections [%s]"), *FString::Join(SectionIndices, TEXT(",")));
}

bool MaterialKeyMatchesRendererVariant(
	const FString& DirectMaterialKey,
	const FString& MaterialKey,
	const TArray<FString>& VariantTokens)
{
	if (DirectMaterialKey == MaterialKey)
	{
		return false;
	}

	for (const FString& Token : VariantTokens)
	{
		const FString VariantSuffix = TEXT("_") + Token;
		if (DirectMaterialKey == MaterialKey + VariantSuffix ||
			DirectMaterialKey.StartsWith(MaterialKey + VariantSuffix + TEXT("_")))
		{
			return true;
		}
	}
	return false;
}

int32 ScoreSemanticMaterialForSlot(
	const FString& DirectMaterialKey,
	const FString& MaterialKey,
	const FString& SlotKey,
	const TArray<FString>& VariantTokens)
{
	const EUnityMaterialSemanticFamily SlotFamily = GetUnityMaterialSemanticFamily(SlotKey);
	const EUnityMaterialSemanticFamily MaterialFamily = GetUnityMaterialSemanticFamily(MaterialKey);
	if (SlotFamily == EUnityMaterialSemanticFamily::None || SlotFamily != MaterialFamily)
	{
		return 0;
	}

	const bool bTransparentSlot = IsTransparentMaterialLookupKey(SlotKey);
	const bool bTransparentMaterial = IsTransparentMaterialLookupKey(MaterialKey);
	if (bTransparentSlot != bTransparentMaterial)
	{
		return 0;
	}

	return MaterialKeyMatchesRendererVariant(DirectMaterialKey, MaterialKey, VariantTokens) ? 106 : 86;
}

int32 ScoreMaterialForSlot(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData* Renderer,
	UMaterialInterface* Material,
	const FString& SlotName)
{
	const FString SlotKey = NormalizeMaterialLookupKey(SlotName);
	// An external material is a placeholder or another import's asset depending on import
	// order, and their names differ, so its name never scores.
	if (SlotKey.IsEmpty() || !Material)
	{
		return 0;
	}

	int32 BestScore = 0;
	const FString DirectMaterialKey = NormalizeMaterialLookupKey(Material->GetName());
	TArray<FString> VariantTokens;
	GatherRendererVariantTokens(Renderer, VariantTokens);
	for (const FString& Token : VariantTokens)
	{
		if (DirectMaterialKey == SlotKey + TEXT("_") + Token)
		{
			BestScore = FMath::Max(BestScore, 110);
		}
		else if (DirectMaterialKey.StartsWith(SlotKey + TEXT("_") + Token + TEXT("_")))
		{
			BestScore = FMath::Max(BestScore, 105);
		}
	}

	for (const FString& MaterialKey : MakeMaterialLookupCandidates(Renderer, Material))
	{
		if (MaterialKey == SlotKey)
		{
			BestScore = FMath::Max(BestScore, 100);
		}
		else if (MaterialKey.StartsWith(SlotKey + TEXT("_")) || MaterialKey.EndsWith(TEXT("_") + SlotKey))
		{
			BestScore = FMath::Max(BestScore, 80);
		}
		else if (SlotKey.StartsWith(MaterialKey + TEXT("_")) || SlotKey.EndsWith(TEXT("_") + MaterialKey))
		{
			BestScore = FMath::Max(BestScore, 70);
		}
		else if (MaterialKey.Contains(SlotKey) || SlotKey.Contains(MaterialKey))
		{
			BestScore = FMath::Max(BestScore, 35);
		}

		BestScore = FMath::Max(BestScore, ScoreSemanticMaterialForSlot(DirectMaterialKey, MaterialKey, SlotKey, VariantTokens));
	}

	return BestScore;
}

void AddSemanticMaterialBasesForSlot(TArray<FString>& SemanticBases, const FString& BaseName, const FString& SlotKey)
{
	const bool bTransparentSlot = IsTransparentMaterialLookupKey(SlotKey);
	if (bTransparentSlot)
	{
		SemanticBases.AddUnique(BaseName + TEXT("_transparent"));
	}
	SemanticBases.AddUnique(BaseName);
}

int32 ScoreRendererForSlot(const FUnityPrefabRendererData* Renderer, const FString& SlotName)
{
	const FString SlotKey = NormalizeMaterialLookupKey(SlotName);
	if (SlotKey.IsEmpty() || !Renderer)
	{
		return 0;
	}

	TArray<FString> RendererKeys;
	RendererKeys.AddUnique(NormalizeMaterialLookupKey(Renderer->Name));
	if (!Renderer->RendererPath.IsEmpty())
	{
		RendererKeys.AddUnique(NormalizeMaterialLookupKey(Renderer->RendererPath));

		TArray<FString> PathParts;
		Renderer->RendererPath.ParseIntoArray(PathParts, TEXT("/"), true);
		if (PathParts.Num() > 0)
		{
			RendererKeys.AddUnique(NormalizeMaterialLookupKey(PathParts.Last()));
		}
	}

	int32 BestScore = 0;
	for (const FString& RendererKey : RendererKeys)
	{
		if (RendererKey.IsEmpty())
		{
			continue;
		}

		if (RendererKey == SlotKey)
		{
			BestScore = FMath::Max(BestScore, 95);
		}
		else if (SlotKey.StartsWith(RendererKey + TEXT("_")) || SlotKey.EndsWith(TEXT("_") + RendererKey))
		{
			BestScore = FMath::Max(BestScore, 80);
		}
		else if (RendererKey.StartsWith(SlotKey + TEXT("_")) || RendererKey.EndsWith(TEXT("_") + SlotKey))
		{
			BestScore = FMath::Max(BestScore, 70);
		}
		else if (RendererKey.Contains(SlotKey) || SlotKey.Contains(RendererKey))
		{
			BestScore = FMath::Max(BestScore, 45);
		}
	}

	return BestScore;
}

UMaterialInterface* FindBestRendererMaterialForSlot(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FString& SlotName,
	int32& OutScore,
	FString& OutSourceLabel,
	bool& bOutSourceActive)
{
	UMaterialInterface* BestMaterial = nullptr;
	OutScore = 0;
	OutSourceLabel.Reset();
	bOutSourceActive = true;

	for (const FUnityPrefabRendererData* Renderer : Renderers)
	{
		if (!Renderer)
		{
			continue;
		}

		const int32 RendererScore = ScoreRendererForSlot(Renderer, SlotName);
		const TArray<UMaterialInterface*> RendererMaterials = ResolveRendererMaterials(Context, Renderer);
		for (UMaterialInterface* Material : RendererMaterials)
		{
			if (!Material)
			{
				continue;
			}

			const int32 MaterialScore = ScoreMaterialForSlot(Context, Renderer,Material, SlotName);
			int32 CandidateScore = MaterialScore;
			if (RendererScore > 0 && MaterialScore >= 80)
			{
				CandidateScore = MaterialScore + FMath::Min(RendererScore, 10);
			}
			else if (RendererScore >= 80 && MaterialScore <= 0 && RendererMaterials.Num() == 1)
			{
				CandidateScore = 108;
			}

			const int32 ActiveBias = Renderer->IsVisible() ? 1 : 0;
			const int32 BestActiveBias = bOutSourceActive ? 1 : 0;
			if (CandidateScore > OutScore ||
				(CandidateScore == OutScore && ActiveBias > BestActiveBias))
			{
				OutScore = CandidateScore;
				BestMaterial = Material;
				OutSourceLabel = Renderer->RendererPath.IsEmpty() ? Renderer->Name : Renderer->RendererPath;
				bOutSourceActive = Renderer->IsVisible();
			}
		}
	}

	if (OutScore < 35)
	{
		OutScore = 0;
		BestMaterial = nullptr;
		OutSourceLabel.Reset();
		bOutSourceActive = true;
	}

	return BestMaterial;
}

const FUnityPrefabRendererData* FindBestRendererForSlotOwnership(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FString& SlotName,
	int32& OutScore,
	FString& OutSourceLabel)
{
	const FUnityPrefabRendererData* BestRenderer = nullptr;
	OutScore = 0;
	OutSourceLabel.Reset();

	for (const FUnityPrefabRendererData* Renderer : Renderers)
	{
		if (!Renderer)
		{
			continue;
		}

		const int32 RendererScore = ScoreRendererForSlot(Renderer, SlotName);
		int32 MaterialScore = 0;
		const TArray<UMaterialInterface*> RendererMaterials = ResolveRendererMaterials(Context, Renderer);
		for (UMaterialInterface* Material : RendererMaterials)
		{
			MaterialScore = FMath::Max(MaterialScore, ScoreMaterialForSlot(Context, Renderer,Material, SlotName));
		}

		int32 CandidateScore = 0;
		if (RendererScore >= 80 && MaterialScore >= 80)
		{
			CandidateScore = 120;
		}
		else if (RendererScore >= 80)
		{
			CandidateScore = 100;
		}

		if (CandidateScore < 100)
		{
			continue;
		}

		const int32 ActiveBias = Renderer->IsVisible() ? 1 : 0;
		const int32 BestActiveBias = BestRenderer && BestRenderer->IsVisible() ? 1 : 0;
		if (!BestRenderer ||
			CandidateScore > OutScore ||
			(CandidateScore == OutScore && ActiveBias > BestActiveBias))
		{
			BestRenderer = Renderer;
			OutScore = CandidateScore;
			OutSourceLabel = Renderer->RendererPath.IsEmpty() ? Renderer->Name : Renderer->RendererPath;
		}
	}

	return BestRenderer;
}

UMaterialInterface* FindModelMaterialRemapForSlot(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FString& SlotName,
	FString& OutSourceLabel,
	bool& bOutSourceActive)
{
	OutSourceLabel.Reset();
	bOutSourceActive = true;

	int32 OwnerScore = 0;
	FString OwnerLabel;
	if (const FUnityPrefabRendererData* OwnerRenderer = FindBestRendererForSlotOwnership(Context, Renderers, SlotName, OwnerScore, OwnerLabel))
	{
		if (UMaterialInterface* Material = ResolveModelMaterialRemapBySlotName(Context, OwnerRenderer->Mesh.Guid, SlotName))
		{
			OutSourceLabel = OwnerLabel.IsEmpty() ? TEXT("Unity ModelImporter remap") : OwnerLabel + TEXT(" / Unity ModelImporter remap");
			bOutSourceActive = OwnerRenderer->IsVisible();
			return Material;
		}
	}

	for (const FUnityPrefabRendererData* Renderer : Renderers)
	{
		if (!Renderer)
		{
			continue;
		}

		if (UMaterialInterface* Material = ResolveModelMaterialRemapBySlotName(Context, Renderer->Mesh.Guid, SlotName))
		{
			OutSourceLabel = TEXT("Unity ModelImporter remap");
			bOutSourceActive = true;
			return Material;
		}
	}

	return nullptr;
}

FString FindSkeletalMeshUnityGuid(const FlilToonUnityPackageImportContext& Context, const USkeletalMesh* SkeletalMesh)
{
	if (!SkeletalMesh)
	{
		return FString();
	}

	FString ResolvedGuid;
	for (const TPair<FString, TArray<USkeletalMesh*>>& Pair : Context.SkeletalMeshesByGuid)
	{
		if (Pair.Value.Contains(SkeletalMesh))
		{
			if (!ResolvedGuid.IsEmpty() &&
				!ResolvedGuid.Equals(Pair.Key, ESearchCase::IgnoreCase))
			{
				return FString();
			}
			ResolvedGuid = Pair.Key;
		}
	}
	return ResolvedGuid;
}

FString FindStaticMeshUnityGuid(const FlilToonUnityPackageImportContext& Context, const UStaticMesh* StaticMesh)
{
	if (!StaticMesh)
	{
		return FString();
	}

	for (const TPair<FString, TArray<UStaticMesh*>>& Pair : Context.StaticMeshesByGuid)
	{
		if (Pair.Value.Contains(StaticMesh))
		{
			return Pair.Key;
		}
	}
	return FString();
}

UMaterialInterface* ResolveModelMaterialRemapByRendererOrMeshGuid(
	FlilToonUnityPackageImportContext& Context,
	const FUnityPrefabRendererData* Renderer,
	const FString& ImportedMeshGuid,
	const FString& SlotName,
	FString* OutMaterialGuid)
{
	const FString RendererMeshGuid = Renderer ? Renderer->Mesh.Guid : FString();
	if (!RendererMeshGuid.IsEmpty())
	{
		if (UMaterialInterface* Material = ResolveModelMaterialRemapBySlotName(Context, RendererMeshGuid, SlotName, OutMaterialGuid))
		{
			return Material;
		}
	}

	if (!ImportedMeshGuid.IsEmpty() && !ImportedMeshGuid.Equals(RendererMeshGuid, ESearchCase::IgnoreCase))
	{
		return ResolveModelMaterialRemapBySlotName(Context, ImportedMeshGuid, SlotName, OutMaterialGuid);
	}

	return nullptr;
}

UMaterialInterface* FindIndexedRendererMaterialForMeshSlot(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FString& MeshGuid,
	int32 SlotIndex,
	const TArray<FString>& SlotNames,
	int32& OutScore,
	FString& OutSourceLabel,
	bool& bOutSourceActive)
{
	OutSourceLabel.Reset();
	bOutSourceActive = true;
	OutScore = 0;
	if (MeshGuid.IsEmpty() || SlotIndex < 0)
	{
		return nullptr;
	}

	UMaterialInterface* BestMaterial = nullptr;
	FString BestSourceLabel;
	bool bBestSourceActive = true;
	int32 BestRendererScore = INDEX_NONE;
	int32 BestTieBreakScore = INDEX_NONE;
	int32 BestCandidateScore = INDEX_NONE;
	for (const FUnityPrefabRendererData* Renderer : Renderers)
	{
		if (!Renderer)
		{
			continue;
		}

		const FUnityObjectRefLite& SourceObject =
			Renderer->CanonicalSourceObject.FileId != 0
				? Renderer->CanonicalSourceObject
				: Renderer->CorrespondingSourceObject;
		const bool bExactSourceRenderer =
			SourceObject.FileId != 0 &&
			SourceObject.Guid.Equals(MeshGuid, ESearchCase::IgnoreCase);
		const bool bExactMeshRenderer = Renderer->Mesh.Guid == MeshGuid || bExactSourceRenderer;
		if (!bExactMeshRenderer && !Renderer->Mesh.Guid.IsEmpty())
		{
			continue;
		}

		const TArray<UMaterialInterface*> RendererMaterials = ResolveRendererMaterials(Context, Renderer);
		if (!RendererMaterials.IsValidIndex(SlotIndex) || !RendererMaterials[SlotIndex])
		{
			continue;
		}

		int32 CandidateRendererScore = 0;
		int32 CandidateTieBreakScore = 0;
		for (const FString& SlotName : SlotNames)
		{
			CandidateRendererScore = FMath::Max(CandidateRendererScore, ScoreRendererForSlot(Renderer, SlotName));
			CandidateTieBreakScore = FMath::Max(
				CandidateTieBreakScore,
				ScoreMaterialForSlot(Context, Renderer,RendererMaterials[SlotIndex], SlotName));
		}

		int32 CandidateScore = CandidateTieBreakScore >= 80
			? FMath::Min(CandidateTieBreakScore + 10, 125)
			: (CandidateTieBreakScore > 0 ? CandidateTieBreakScore : (bExactMeshRenderer ? 20 : 18));
		if (bExactSourceRenderer)
		{
			CandidateScore = FMath::Max(CandidateScore, 118);
		}
		if (CandidateTieBreakScore < 80 && CandidateRendererScore >= 80)
		{
			CandidateScore = FMath::Max(CandidateScore, 108);
		}
		FString SourceLabel = Renderer->RendererPath.IsEmpty() ? Renderer->Name : Renderer->RendererPath;
		if (SourceLabel.IsEmpty())
		{
			SourceLabel = TEXT("Unity renderer material index");
		}
		else
		{
			SourceLabel += bExactSourceRenderer
				? TEXT(" / Unity FBX ModelPrefab renderer material index")
				: (bExactMeshRenderer ? TEXT(" / Unity renderer material index") : TEXT(" / Unity prefab variant material index"));
		}

		const bool bCandidateActiveStateIsAuthoritative =
			bExactSourceRenderer ||
			CandidateRendererScore >= 80 ||
			CandidateTieBreakScore >= 80;
		const bool bCandidateSourceActive = bCandidateActiveStateIsAuthoritative ? Renderer->IsVisible() : true;
		const int32 ActiveBias = bCandidateSourceActive ? 1 : 0;
		const int32 BestActiveBias = bBestSourceActive ? 1 : 0;
		if (!BestMaterial ||
			CandidateScore > BestCandidateScore ||
			(CandidateScore == BestCandidateScore && CandidateRendererScore > BestRendererScore) ||
			(CandidateScore == BestCandidateScore && CandidateRendererScore == BestRendererScore && CandidateTieBreakScore > BestTieBreakScore) ||
			(CandidateScore == BestCandidateScore && CandidateRendererScore == BestRendererScore && CandidateTieBreakScore == BestTieBreakScore && ActiveBias > BestActiveBias) ||
			(CandidateScore == BestCandidateScore && CandidateRendererScore == BestRendererScore && CandidateTieBreakScore == BestTieBreakScore && ActiveBias == BestActiveBias && bExactMeshRenderer && !BestSourceLabel.Contains(TEXT("Unity renderer material index"))))
		{
			BestMaterial = RendererMaterials[SlotIndex];
			BestSourceLabel = SourceLabel;
			bBestSourceActive = bCandidateSourceActive;
			BestRendererScore = CandidateRendererScore;
			BestTieBreakScore = CandidateTieBreakScore;
			BestCandidateScore = CandidateScore;
		}
	}

	if (BestMaterial)
	{
		OutScore = BestCandidateScore;
		OutSourceLabel = BestSourceLabel;
		bOutSourceActive = bBestSourceActive;
	}
	return BestMaterial;
}

void GatherPrefabVariantTokens(const TArray<FUnityPrefabRendererData*>& Renderers, TArray<FString>& OutTokens)
{
	for (const FUnityPrefabRendererData* Renderer : Renderers)
	{
		GatherRendererVariantTokens(Renderer, OutTokens);
	}
}

UMaterialInstanceConstant* FindMaterialByBaseNameAndVariant(
	FlilToonUnityPackageImportContext& Context,
	const FString& BaseName,
	const TArray<FString>& VariantTokens)
{
	const FString BaseKey = NormalizeMaterialLookupKey(BaseName);
	if (BaseKey.IsEmpty())
	{
		return nullptr;
	}

	for (const FString& Token : VariantTokens)
	{
		if (UMaterialInstanceConstant* const* Material = Context.MaterialsByName.Find(BaseKey + TEXT("_") + Token))
		{
			return *Material;
		}
	}
	if (UMaterialInstanceConstant* const* Material = Context.MaterialsByName.Find(BaseKey))
	{
		return *Material;
	}

	return nullptr;
}

bool ContainsAnySlotToken(const FString& SlotKey, std::initializer_list<const TCHAR*> Tokens)
{
	for (const TCHAR* Token : Tokens)
	{
		if (SlotKey.Contains(Token))
		{
			return true;
		}
	}
	return false;
}

UMaterialInterface* ResolveSemanticFallbackMaterialForSlot(
	FlilToonUnityPackageImportContext& Context,
	const TArray<FUnityPrefabRendererData*>& Renderers,
	const FString& SlotName,
	FString& OutReason,
	bool bAllowGenericCostumeFallback)
{
	const FString SlotKey = NormalizeMaterialLookupKey(SlotName);
	TArray<FString> VariantTokens;
	GatherPrefabVariantTokens(Renderers, VariantTokens);

	TArray<FString> SemanticBases;
	if (SlotKey.Contains(TEXT("matcap")))
	{
		AddSemanticMaterialBasesForSlot(SemanticBases, TEXT("Matcap"), SlotKey);
	}
	if (SlotKey.Contains(TEXT("bandage")))
	{
		AddSemanticMaterialBasesForSlot(SemanticBases, TEXT("Bandage"), SlotKey);
	}
	const bool bLooksLikeCostume =
		ContainsAnySlotToken(
			SlotKey,
			{
				TEXT("costume"),
				TEXT("cloth"),
				TEXT("wear"),
				TEXT("jersey"),
				TEXT("shoe"),
				TEXT("sock"),
				TEXT("spats"),
				TEXT("underwear"),
				TEXT("bra"),
				TEXT("apron"),
				TEXT("ribbon"),
				TEXT("katyusha"),
				TEXT("hairpin"),
				TEXT("heart"),
				TEXT("band"),
				TEXT("accessory"),
				TEXT("skirt"),
				TEXT("pants"),
				TEXT("shirt"),
				TEXT("sleeve"),
				TEXT("glove"),
				TEXT("belt"),
				TEXT("tie"),
				TEXT("collar")
			});
	if (bLooksLikeCostume)
	{
		AddSemanticMaterialBasesForSlot(SemanticBases, TEXT("Costume"), SlotKey);
	}
	if (SlotKey.Contains(TEXT("eye")))
	{
		AddSemanticMaterialBasesForSlot(SemanticBases, TEXT("Eye"), SlotKey);
	}
	if (SlotKey.Contains(TEXT("hair")) || SlotKey.Contains(TEXT("ear")) || SlotKey.Contains(TEXT("tail")))
	{
		if (SlotKey.Contains(TEXT("hair2")))
		{
			AddSemanticMaterialBasesForSlot(SemanticBases, TEXT("Hair2"), SlotKey);
		}
		AddSemanticMaterialBasesForSlot(SemanticBases, TEXT("Hair"), SlotKey);
	}
	if (SlotKey.Contains(TEXT("face")))
	{
		AddSemanticMaterialBasesForSlot(SemanticBases, TEXT("Face"), SlotKey);
	}
	else if (SlotKey.Contains(TEXT("body")) || SlotKey.Contains(TEXT("skin")))
	{
		AddSemanticMaterialBasesForSlot(SemanticBases, TEXT("Skin"), SlotKey);
		AddSemanticMaterialBasesForSlot(SemanticBases, TEXT("Body"), SlotKey);
	}
	if (bAllowGenericCostumeFallback)
	{
		AddSemanticMaterialBasesForSlot(SemanticBases, TEXT("Costume"), SlotKey);
	}

	for (const FString& BaseName : SemanticBases)
	{
		if (UMaterialInstanceConstant* Material = FindMaterialByBaseNameAndVariant(Context, BaseName, VariantTokens))
		{
			OutReason = FString::Printf(TEXT("%s semantic fallback"), *BaseName);
			return Material;
		}
	}

	return nullptr;
}

}
