#include "UnityFbxAssetImporter.h"
#include "UnityFbxAssetImporterInternal.h"

#include "UnityAssetImportUtilities.h"
#include "UnityInterchangeBoneIdentityPipeline.h"
#include "UnityHumanoidControlRigBuilder.h"
#include "UnityAnimatorParser.h"
#include "UnityModelMetaParser.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackageImporterLog.h"
#include "UnityPackagePathResolver.h"
#include "UnityPrefabParser.h"
#include "UnityRawFbxMetadataReader.h"
#include "UnityYamlPrimitives.h"

#include "AssetImportTask.h"
#include "AssetToolsModule.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Factories/FbxImportUI.h"
#include "Factories/FbxSkeletalMeshImportData.h"
#include "Factories/FbxStaticMeshImportData.h"
#include "IAssetTools.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "HAL/CriticalSection.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeExit.h"
#include "SkinnedAssetCompiler.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "MeshDescription.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "UObject/StrongObjectPtr.h"

#include "Editor/EditorPerProjectUserSettings.h"
#include "Fbx/InterchangeFbxTranslator.h"
#include "InterchangeGenericAnimationPipeline.h"
#include "InterchangeGenericAssetsPipeline.h"
#include "InterchangeGenericAssetsPipelineSharedSettings.h"
#include "InterchangeGenericMaterialPipeline.h"
#include "InterchangeGenericMeshPipeline.h"
#include "InterchangeGenericTexturePipeline.h"
#include "InterchangeManager.h"
#include "InterchangeTaskSystem.h"

#include <initializer_list>

namespace
{
bool IsInterchangeFbxImportFeatureEnabled()
{
	IConsoleVariable* FbxImportFeatureCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Interchange.FeatureFlags.Import.FBX"));
	return !FbxImportFeatureCVar || FbxImportFeatureCVar->GetBool();
}

constexpr const TCHAR* UseUfbxParserConfigKey = TEXT("bUseUfbxParser");
constexpr const TCHAR* KeepFbxNamespaceConfigKey = TEXT("bKeepFbxNamespace");
FCriticalSection GInterchangeFbxTranslatorOverrideMutex;

const FString& GetInterchangeFbxTranslatorSettingsSection()
{
	static const FString Section =
		TEXT("Interchange_Translator_ClassName_") + UInterchangeFbxTranslatorSettings::StaticClass()->GetName();
	return Section;
}

class FScopedInterchangeUfbxTranslatorOverride
{
public:
	explicit FScopedInterchangeUfbxTranslatorOverride(FlilToonUnityPackageImportContext& InContext)
		: Context(InContext)
	{
		if (!UInterchangeManager::IsInterchangeImportEnabled())
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Critical,
				TEXT("InterchangeRequiredForUfbxImport"),
				TEXT("FBX mesh import requires UE 5.8 Interchange/uFBX, but Interchange import is disabled."));
			return;
		}

		if (!IsInterchangeFbxImportFeatureEnabled())
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Critical,
				TEXT("InterchangeFbxRequiredForUfbxImport"),
				TEXT("FBX mesh import requires UE 5.8 Interchange/uFBX, but the Interchange FBX feature is disabled."));
			return;
		}

		TranslatorSettingsLock = MakeUnique<FScopeLock>(&GInterchangeFbxTranslatorOverrideMutex);
		const bool bConfigOverrideSucceeded =
			OverrideTranslatorConfigBool(
				UseUfbxParserConfigKey,
				true,
				bUseUfbxParserConfigOverridden,
				bHadPreviousUseUfbxParserConfig,
				PreviousUseUfbxParserConfig) &&
			OverrideTranslatorConfigBool(
				KeepFbxNamespaceConfigKey,
				false,
				bKeepFbxNamespaceConfigOverridden,
				bHadPreviousKeepFbxNamespaceConfig,
				PreviousKeepFbxNamespaceConfig);
		if (!bConfigOverrideSucceeded)
		{
			RestoreTranslatorConfigValues();
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Critical,
				TEXT("InterchangeUfbxConfigOverrideFailed"),
				TEXT("Could not scope UE 5.8 Interchange FBX translator settings. Import was stopped to avoid a project-config-dependent parser mismatch."));
			return;
		}

		UInterchangeFbxTranslatorSettings* MutableSettings = GetMutableDefault<UInterchangeFbxTranslatorSettings>();
		if (!MutableSettings)
		{
			AddDiagnostic(
				Context,
				ElilToonUnityPackageDiagnosticSeverity::Critical,
				TEXT("InterchangeUfbxSettingsUnavailable"),
				TEXT("Failed to access UE 5.8 Interchange FBX translator settings; refusing a project-dependent parser path."));
			return;
		}

		bPreviousUseUfbxParser = MutableSettings->bUseUfbxParser;
		bPreviousKeepFbxNamespace = MutableSettings->bKeepFbxNamespace;
		MutableSettings->bUseUfbxParser = true;
		MutableSettings->bKeepFbxNamespace = false;
		bRestoreSettings = true;
		if (UEditorPerProjectUserSettings* EditorSettings = GetMutableDefault<UEditorPerProjectUserSettings>())
		{
			bPreviousEditorKeepFbxNamespace = EditorSettings->bKeepFbxNamespace;
			EditorSettings->bKeepFbxNamespace = false;
			bRestoreEditorNamespaceSetting = true;
		}
		bReady = true;
		UE_LOG(LoglilToonUnityPackageImporter, Display, TEXT("Requested uFBX parser for UE5.8 Interchange FBX asset import."));
	}

	~FScopedInterchangeUfbxTranslatorOverride()
	{
		if (bRestoreSettings)
		{
			if (UInterchangeFbxTranslatorSettings* MutableSettings = GetMutableDefault<UInterchangeFbxTranslatorSettings>())
			{
				MutableSettings->bUseUfbxParser = bPreviousUseUfbxParser;
				MutableSettings->bKeepFbxNamespace = bPreviousKeepFbxNamespace;
			}
		}
		if (bRestoreEditorNamespaceSetting)
		{
			if (UEditorPerProjectUserSettings* EditorSettings = GetMutableDefault<UEditorPerProjectUserSettings>())
			{
				EditorSettings->bKeepFbxNamespace = bPreviousEditorKeepFbxNamespace;
			}
		}
		RestoreTranslatorConfigValues();
	}

	bool IsReady() const
	{
		return bReady;
	}

private:
	bool OverrideTranslatorConfigBool(
		const TCHAR* Key,
		bool bValue,
		bool& bOutOverridden,
		bool& bOutHadPreviousValue,
		FString& OutPreviousValue)
	{
		if (!GConfig || !Key)
		{
			return false;
		}

		bOutHadPreviousValue = GConfig->GetString(
			*GetInterchangeFbxTranslatorSettingsSection(),
			Key,
			OutPreviousValue,
			GEditorPerProjectIni);
		GConfig->SetString(
			*GetInterchangeFbxTranslatorSettingsSection(),
			Key,
			bValue ? TEXT("True") : TEXT("False"),
			GEditorPerProjectIni);
		bOutOverridden = true;
		return true;
	}

	void RestoreTranslatorConfigValue(
		const TCHAR* Key,
		bool& bInOutOverridden,
		bool bHadPreviousValue,
		const FString& PreviousValue)
	{
		if (!bInOutOverridden || !GConfig || !Key)
		{
			return;
		}

		if (bHadPreviousValue)
		{
			GConfig->SetString(
				*GetInterchangeFbxTranslatorSettingsSection(),
				Key,
				*PreviousValue,
				GEditorPerProjectIni);
		}
		else
		{
			GConfig->RemoveKey(
				*GetInterchangeFbxTranslatorSettingsSection(),
				Key,
				GEditorPerProjectIni);
		}
		bInOutOverridden = false;
	}

	void RestoreTranslatorConfigValues()
	{
		RestoreTranslatorConfigValue(
			KeepFbxNamespaceConfigKey,
			bKeepFbxNamespaceConfigOverridden,
			bHadPreviousKeepFbxNamespaceConfig,
			PreviousKeepFbxNamespaceConfig);
		RestoreTranslatorConfigValue(
			UseUfbxParserConfigKey,
			bUseUfbxParserConfigOverridden,
			bHadPreviousUseUfbxParserConfig,
			PreviousUseUfbxParserConfig);
	}

	FlilToonUnityPackageImportContext& Context;
	TUniquePtr<FScopeLock> TranslatorSettingsLock;
	FString PreviousUseUfbxParserConfig;
	FString PreviousKeepFbxNamespaceConfig;
	bool bPreviousUseUfbxParser = false;
	bool bPreviousKeepFbxNamespace = false;
	bool bPreviousEditorKeepFbxNamespace = false;
	bool bUseUfbxParserConfigOverridden = false;
	bool bKeepFbxNamespaceConfigOverridden = false;
	bool bHadPreviousUseUfbxParserConfig = false;
	bool bHadPreviousKeepFbxNamespaceConfig = false;
	bool bRestoreSettings = false;
	bool bRestoreEditorNamespaceSetting = false;
	bool bReady = false;
};
}

EFBXNormalImportMethod ResolveFbxNormalImportMethodFromUnity(const FUnityModelImportSettings* Settings)
{
	const int32 NormalImportMode = Settings && Settings->bHasNormalImportMode ? Settings->NormalImportMode : 0;

	// Unity NormalImportMode:
	// 0 Import
	// 1 Calculate
	// 2 None
	// https://docs.unity3d.com/ja/2022.3/ScriptReference/ModelImporterNormals.html
	if (NormalImportMode != 0)
	{
		// Unreal FBX import does not have a direct "no normals" equivalent here.
		// Treat Unity Calculate/None as computed normals.
		return EFBXNormalImportMethod::FBXNIM_ComputeNormals;
	}

	// Unity TangentImportMode (0 Import, 1/2 CalculateLegacy, 3 CalculateMikk, 4 None) is not mapped:
	// https://docs.unity3d.com/ja/2022.3/ScriptReference/ModelImporterTangents.html
	// The ufbx Interchange parser used for these imports derives the binormal sign without the
	// V flip UE's legacy FBX importer applies, so imported tangents arrive with inverted handedness and
	// green-flipped normal maps invert their Y. UE computes MikkTSpace tangents instead, which is
	// Unity's default (CalculateMikk).
	return EFBXNormalImportMethod::FBXNIM_ImportNormals;
}

bool ShouldComputeWeightedNormalsFromUnity(const FUnityModelImportSettings* Settings)
{
	return Settings &&
		Settings->bHasNormalImportMode &&
		Settings->NormalImportMode == 1 &&
		Settings->bHasNormalCalculationMode &&
		Settings->NormalCalculationMode >= 2;
}

namespace
{
struct FUnityFbxImportRequirements
{
	bool bRequiresSkeletalMesh = true;
	bool bRequiresStaticMesh = false;
};

FUnityFbxImportRequirements ResolveUnityFbxImportRequirements(
	const FlilToonUnityPackageImportContext& Context,
	const FString& MeshGuid)
{
	FUnityFbxImportRequirements Requirements;
	Requirements.bRequiresSkeletalMesh = false;
	for (const FUnityPrefabRendererData& Renderer : Context.PrefabRenderers)
	{
		if (!Renderer.Mesh.IsValid() ||
			!Renderer.Mesh.Guid.Equals(MeshGuid, ESearchCase::IgnoreCase))
		{
			continue;
		}
		if (Renderer.bSynthesizedFromModelPrefab ||
			Renderer.bModelPrefabRendererSection)
		{
			return FUnityFbxImportRequirements{};
		}

		if (Renderer.bSkinned)
		{
			Requirements.bRequiresSkeletalMesh = true;
		}
		else
		{
			Requirements.bRequiresStaticMesh = true;
		}
	}

	if (!Requirements.bRequiresSkeletalMesh &&
		!Requirements.bRequiresStaticMesh)
	{
		Requirements.bRequiresSkeletalMesh = true;
	}
	return Requirements;
}

bool ConfigureUnityInterchangeSourceTypedMeshPipeline(
	UInterchangeGenericAssetsPipeline* GenericAssetPipeline)
{
	if (!GenericAssetPipeline ||
		!GenericAssetPipeline->CommonMeshesProperties ||
		!GenericAssetPipeline->MeshPipeline ||
		!GenericAssetPipeline->AnimationPipeline ||
		!GenericAssetPipeline->MaterialPipeline ||
		!GenericAssetPipeline->MaterialPipeline->TexturePipeline)
	{
		return false;
	}

	GenericAssetPipeline->CommonMeshesProperties->ForceAllMeshAsType =
		EInterchangeForceMeshType::IFMT_None;
	GenericAssetPipeline->CommonMeshesProperties->bConvertStaticsWithAnimatedTransformToSkeletals = false;
	GenericAssetPipeline->CommonMeshesProperties->bConvertStaticsWithMorphTargetsToSkeletals = false;
	GenericAssetPipeline->CommonMeshesProperties->bConvertStaticsInBoneHierarchyToSkeletals = false;
	GenericAssetPipeline->MeshPipeline->bImportStaticMeshes = true;
	GenericAssetPipeline->MeshPipeline->bImportSkeletalMeshes = true;
	GenericAssetPipeline->MeshPipeline->CombineStaticMeshesBehavior =
		EInterchangeCombineStaticMeshesBehavior::DoNotCombine;
	GenericAssetPipeline->AnimationPipeline->bImportAnimations = false;
	GenericAssetPipeline->MaterialPipeline->bImportMaterials = false;
	GenericAssetPipeline->MaterialPipeline->TexturePipeline->bImportTextures = false;
	return true;
}
}

/**
 * UE 5.8 names LOD 0 material slots after the payload polygon groups but keeps
 * each LOD 0 section's MaterialIndex at its polygon-group index:
 * FLODUtilities::MatchImportedMaterials builds a material map only for LODs
 * above 0. A material-less FBX part has a NAME_None group and gets no slot, so
 * the following sections draw another group's slot or none. Give such groups
 * their own slot and point every LOD 0 section at the slot of its own group.
 */
static void RepairUnityLodZeroMaterialSlots(
	FlilToonUnityPackageImportContext& Context,
	USkeletalMesh& SkeletalMesh,
	const FUnityPackageFileEntry& Source)
{
#if WITH_EDITORONLY_DATA
	const FMeshDescription* MeshDescription = SkeletalMesh.GetMeshDescription(0);
	FSkeletalMeshLODInfo* LodInfo = SkeletalMesh.GetLODInfo(0);
	const FSkeletalMeshRenderData* RenderData = SkeletalMesh.GetResourceForRendering();
	static const FName ImportedMaterialSlotNameAttribute(TEXT("ImportedMaterialSlotName"));
	if (!MeshDescription || !LodInfo || !RenderData || RenderData->LODRenderData.IsEmpty() ||
		!MeshDescription->PolygonGroupAttributes().HasAttribute(ImportedMaterialSlotNameAttribute))
	{
		return;
	}
	const auto GroupNameAttribute =
		MeshDescription->PolygonGroupAttributes().GetAttributesRef<FName>(ImportedMaterialSlotNameAttribute);
	TArray<FName> GroupNames;
	for (const FPolygonGroupID GroupId : MeshDescription->PolygonGroups().GetElementIDs())
	{
		GroupNames.Add(GroupNameAttribute[GroupId]);
	}

	TArray<FSkeletalMaterial> Materials = SkeletalMesh.GetMaterials();
	TArray<int32> SlotForGroup;
	SlotForGroup.Init(INDEX_NONE, GroupNames.Num());
	int32 UnnamedGroups = 0;
	bool bNeedsRepair = false;
	for (int32 Group = 0; Group < GroupNames.Num(); ++Group)
	{
		if (GroupNames[Group].IsNone())
		{
			++UnnamedGroups;
			bNeedsRepair = true;
			continue;
		}
		for (int32 Slot = 0; Slot < Materials.Num(); ++Slot)
		{
			if (Materials[Slot].ImportedMaterialSlotName == GroupNames[Group])
			{
				if (SlotForGroup[Group] != INDEX_NONE)
				{
					// Two slots carry this name; nothing proves which one is meant.
					return;
				}
				SlotForGroup[Group] = Slot;
			}
		}
		// A group without a slot of its own (UE renames repeated unnamed groups
		// to "None_Section<n>" and creates no slot for them either) gets one below.
		bNeedsRepair |= SlotForGroup[Group] != Group;
	}
	const TArray<FSkelMeshRenderSection>& Sections = RenderData->LODRenderData[0].RenderSections;
	if (!bNeedsRepair)
	{
		return;
	}
	for (const FSkelMeshRenderSection& Section : Sections)
	{
		if (!SlotForGroup.IsValidIndex(Section.MaterialIndex))
		{
			return;
		}
	}

	// Reuse slots UE created without a name before adding new ones.
	TArray<int32> UnclaimedUnnamedSlots;
	for (int32 Slot = 0; Slot < Materials.Num(); ++Slot)
	{
		if (Materials[Slot].ImportedMaterialSlotName.IsNone() && !SlotForGroup.Contains(Slot))
		{
			UnclaimedUnnamedSlots.Add(Slot);
		}
	}
	for (int32 Group = 0; Group < GroupNames.Num(); ++Group)
	{
		if (SlotForGroup[Group] == INDEX_NONE && !UnclaimedUnnamedSlots.IsEmpty())
		{
			SlotForGroup[Group] = UnclaimedUnnamedSlots[0];
			UnclaimedUnnamedSlots.RemoveAt(0);
		}
		if (SlotForGroup[Group] == INDEX_NONE)
		{
			const FName SlotName = GroupNames[Group].IsNone()
				? FName(*FString::Printf(TEXT("NoMaterial_%d"), Group))
				: GroupNames[Group];
			SlotForGroup[Group] = Materials.Add(FSkeletalMaterial(UMaterial::GetDefaultMaterial(MD_Surface), SlotName, SlotName));
		}
	}
	TArray<int32> LodMaterialMap;
	LodMaterialMap.Init(INDEX_NONE, Sections.Num());
	for (int32 SectionIndex = 0; SectionIndex < Sections.Num(); ++SectionIndex)
	{
		const int32 Slot = SlotForGroup[Sections[SectionIndex].MaterialIndex];
		LodMaterialMap[SectionIndex] = Slot == Sections[SectionIndex].MaterialIndex ? INDEX_NONE : Slot;
	}
	SkeletalMesh.Modify();
	SkeletalMesh.SetMaterials(Materials);
	LodInfo->LODMaterialMap = MoveTemp(LodMaterialMap);
	SkeletalMesh.MarkPackageDirty();
	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Info,
		TEXT("SkeletalMeshMaterialSlotsRepaired"),
		FString::Printf(
			TEXT("%s: UE left LOD 0 sections pointing at the slot index of their polygon group, and some groups had no slot (%d material-less part(s)). Each section now draws the slot of its own group."),
			*SkeletalMesh.GetName(),
			UnnamedGroups),
		Source.UnityGuid,
		Source.UnityPath,
		&SkeletalMesh);
#endif
}

/**
 * The StaticMesh counterpart of RepairUnityLodZeroMaterialSlots. UE 5.8
 * builds one LOD 0 section per polygon group, in group order, and draws the
 * slot that the SectionInfoMap entry of that section names
 * (FStaticMeshRenderData::ResolveSectionInfo). UInterchangeStaticMeshFactory
 * fills that entry with GetMaterialIndexFromImportedMaterialSlotName(group
 * name) and adds a slot only for a name it does not find. uFBX names every FBX
 * material uniquely, and a material-less part (NAME_None group) gets the slot
 * added for it, so sections normally draw distinct slots. A name is still not
 * an identity: the added slot keeps ImportedMaterialSlotName None, and two
 * groups with one name would share a slot. Unity gives every material part
 * its own submesh, so make sure no two LOD 0 sections draw the same slot.
 */
static void RepairUnityLodZeroStaticMaterialSlots(
	FlilToonUnityPackageImportContext& Context,
	UStaticMesh& StaticMesh,
	const FUnityPackageFileEntry& Source)
{
#if WITH_EDITORONLY_DATA
	const FMeshDescription* MeshDescription = StaticMesh.GetMeshDescription(0);
	static const FName ImportedMaterialSlotNameAttribute(TEXT("ImportedMaterialSlotName"));
	if (!MeshDescription ||
		!MeshDescription->PolygonGroupAttributes().HasAttribute(ImportedMaterialSlotNameAttribute))
	{
		return;
	}
	const auto GroupNameAttribute =
		MeshDescription->PolygonGroupAttributes().GetAttributesRef<FName>(ImportedMaterialSlotNameAttribute);
	TArray<FName> GroupNames;
	for (const FPolygonGroupID GroupId : MeshDescription->PolygonGroups().GetElementIDs())
	{
		GroupNames.Add(GroupNameAttribute[GroupId]);
	}
	FMeshSectionInfoMap& SectionInfoMap = StaticMesh.GetSectionInfoMap();
	TArray<FStaticMaterial>& Materials = StaticMesh.GetStaticMaterials();
	TSet<int32> DrawnSlots;
	int32 RepairedSections = 0;
	for (int32 Section = 0; Section < GroupNames.Num(); ++Section)
	{
		FMeshSectionInfo Info = SectionInfoMap.Get(0, Section);
		if (Materials.IsValidIndex(Info.MaterialIndex) && !DrawnSlots.Contains(Info.MaterialIndex))
		{
			DrawnSlots.Add(Info.MaterialIndex);
			continue;
		}
		const FString BaseName = GroupNames[Section].IsNone()
			? FString::Printf(TEXT("NoMaterial_%d"), Section)
			: FString::Printf(TEXT("%s_Section%d"), *GroupNames[Section].ToString(), Section);
		const FName SlotName(*BaseName);
		Info.MaterialIndex = Materials.Add(FStaticMaterial(UMaterial::GetDefaultMaterial(MD_Surface), SlotName, SlotName));
		SectionInfoMap.Set(0, Section, Info);
		StaticMesh.GetOriginalSectionInfoMap().Set(0, Section, Info);
		DrawnSlots.Add(Info.MaterialIndex);
		++RepairedSections;
	}
	if (RepairedSections == 0)
	{
		return;
	}
	StaticMesh.Modify();
	StaticMesh.PostEditChange();
	StaticMesh.MarkPackageDirty();
	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Info,
		TEXT("StaticMeshMaterialSlotsRepaired"),
		FString::Printf(
			TEXT("%s: %d LOD 0 section(s) drew a slot that another section also drew (UE looks slots up by polygon-group name). Each section now draws a slot of its own."),
			*StaticMesh.GetName(),
			RepairedSections),
		Source.UnityGuid,
		Source.UnityPath,
		&StaticMesh);
#endif
}

bool NeedsUnityInterchangeBoneIdentityCapture(
	const FlilToonUnityPackageImportContext& Context,
	const FString& SourceGuid)
{
	// Humanoid authoring assets need exact identities even when the package has no
	// clips or prefab overrides. Capture while the Interchange node graph exists.
	if (Context.Options.bCreateHumanoidControlRig || Context.Options.bCreateHumanoidRetargetAssets)
	{
		const FUnityModelImportSettings* Settings = Context.ModelImportSettingsByGuid.Find(SourceGuid);
		if (Settings && Settings->bHasAnimationType && Settings->AnimationType == 3) { return true; }
	}
	// Clip conversion needs the translated hierarchy even without Prefab overrides.
	if (Context.Options.bImportUnityAnimationClips && !Context.UnityAnimationClips.IsEmpty()) { return true; }
	if (Context.Options.bImportUnityAnimationClips && Context.Options.bImportUnityAnimatorGraphs &&
		Context.UnityAnimatorSources && !Context.UnityAnimatorSources->Controllers.IsEmpty()) { return true; }
	const TSet<int64>* BoneTransformFileIds =
		Context.ModelBoneTransformFileIdsByGuid.Find(SourceGuid);
	if (!BoneTransformFileIds)
	{
		for (const TPair<FString, TSet<int64>>& Pair :
			 Context.ModelBoneTransformFileIdsByGuid)
		{
			if (Pair.Key.Equals(SourceGuid, ESearchCase::IgnoreCase))
			{
				BoneTransformFileIds = &Pair.Value;
				break;
			}
		}
	}
	if (!BoneTransformFileIds || BoneTransformFileIds->IsEmpty())
	{
		return false;
	}

	int64 ModelRootTransformFileId = 0;
	const bool bHasPrefabBoneTransform =
		FindUnityModelPrefabRootTransformTarget(
			Context,
			SourceGuid,
			ModelRootTransformFileId) &&
		Context.PrefabObjectAliases.ContainsByPredicate(
			[&](const FUnityPrefabObjectAliasData& Alias)
			{
				return Alias.Kind == EUnityPrefabObjectKind::Transform &&
					Alias.HasPrefabTransformModification() &&
					Alias.CanonicalGuid.Equals(
						SourceGuid,
						ESearchCase::IgnoreCase) &&
					Alias.CanonicalFileId != ModelRootTransformFileId &&
					BoneTransformFileIds->Contains(Alias.CanonicalFileId);
			});
	if (bHasPrefabBoneTransform)
	{
		return true;
	}

	const bool bHasParticleBoneAttachment =
		Context.Options.bImportUnityParticleSystems &&
		Context.ParticleSystems.ContainsByPredicate(
			[&](const FUnityParticleSystemData& ParticleSystem)
			{
				return ParticleSystem.bHasPrefabAttachmentTransform &&
					ParticleSystem.PrefabAttachmentSourceObject.Guid.Equals(
						SourceGuid,
						ESearchCase::IgnoreCase) &&
					BoneTransformFileIds->Contains(
						ParticleSystem.PrefabAttachmentSourceObject.FileId);
			});
	if (bHasParticleBoneAttachment)
	{
		return true;
	}

	return Context.PrefabRenderers.ContainsByPredicate(
		[&](const FUnityPrefabRendererData& Renderer)
		{
			const bool bHasSerializedSkin = !Renderer.Bones.IsEmpty() &&
				Renderer.Mesh.Guid.Equals(SourceGuid, ESearchCase::IgnoreCase);
			const bool bHasBoneAttachment = Renderer.bHasPrefabAttachmentTransform &&
				Renderer.PrefabAttachmentSourceObject.Guid.Equals(
					SourceGuid,
					ESearchCase::IgnoreCase) &&
				BoneTransformFileIds->Contains(
					Renderer.PrefabAttachmentSourceObject.FileId);
			return Renderer.bSkinned && (bHasSerializedSkin || bHasBoneAttachment);
		});
}

bool ConfigureUnityInterchangeMeshPipeline(
	UAssetImportTask& Task,
	UFbxImportUI& ImportUI,
	bool bUseSourceMeshTypes,
	bool bCaptureBoneIdentity,
	bool bCaptureSourceGraph,
	FString& OutCaptureId,
	TArray<TStrongObjectPtr<UObject>>& PipelineOwners)
{
	OutCaptureId.Reset();
	FImportAssetParameters ConvertedParameters;
	UInterchangeManager& InterchangeManager =
		UInterchangeManager::GetInterchangeManager();
	if (!InterchangeManager.ConvertImportData(
			&ImportUI,
			ConvertedParameters) ||
		ConvertedParameters.OverridePipelines.IsEmpty())
	{
		return false;
	}

	UInterchangePipelineStackOverride* PipelineStack =
		NewObject<UInterchangePipelineStackOverride>(&Task);
	if (!PipelineStack)
	{
		return false;
	}
	TArray<UObject*> ConvertedPipelineRoots;
	ON_SCOPE_EXIT
	{
		for (UObject* Root : ConvertedPipelineRoots)
		{
			ClearStandaloneFlagsInOwnedObjectTree(Root);
		}
	};
	bool bConfiguredSourceTypedPipeline = !bUseSourceMeshTypes;
	for (const FSoftObjectPath& PipelinePath :
		 ConvertedParameters.OverridePipelines)
	{
		UObject* PipelineObject = PipelinePath.ResolveObject();
		if (!PipelineObject)
		{
			PipelineObject = PipelinePath.TryLoad();
		}
		const UInterchangePipelineBase* ConvertedPipeline =
			Cast<UInterchangePipelineBase>(PipelineObject);
		if (!ConvertedPipeline)
		{
			return false;
		}
		if (ConvertedPipeline->GetOutermost() == GetTransientPackage())
		{
			UObject* Root =
				const_cast<UInterchangePipelineBase*>(ConvertedPipeline);
			while (Root->GetOuter() != GetTransientPackage() &&
				Root->GetOuter() != &Task)
			{
				Root = Root->GetOuter();
			}
			ConvertedPipelineRoots.AddUnique(Root);
		}
		UInterchangePipelineBase* OwnedPipeline =
			DuplicateObject<UInterchangePipelineBase>(
				ConvertedPipeline,
				PipelineStack);
		if (!OwnedPipeline)
		{
			return false;
		}
		if (UInterchangeGenericAssetsPipeline* GenericAssetPipeline =
				Cast<UInterchangeGenericAssetsPipeline>(OwnedPipeline))
		{
			// Unity's vertex precision, set before the factories' only build. Changing these
			// after import (ApplyUnityMeshVertexPrecision) misses the DDC and builds again.
			if (GenericAssetPipeline->CommonMeshesProperties)
			{
				GenericAssetPipeline->CommonMeshesProperties->bUseHighPrecisionTangentBasis = true;
				GenericAssetPipeline->CommonMeshesProperties->bUseFullPrecisionUVs = true;
			}
			if (bUseSourceMeshTypes)
			{
				if (!ConfigureUnityInterchangeSourceTypedMeshPipeline(
						GenericAssetPipeline))
				{
					return false;
				}
				bConfiguredSourceTypedPipeline = true;
			}
		}
		PipelineOwners.Emplace(OwnedPipeline);
		PipelineStack->AddPipeline(OwnedPipeline);
	}
	if (!bConfiguredSourceTypedPipeline)
	{
		return false;
	}

	if (bCaptureBoneIdentity || bCaptureSourceGraph)
	{
		UUnityInterchangeBoneIdentityPipeline* IdentityPipeline =
			NewObject<UUnityInterchangeBoneIdentityPipeline>(PipelineStack);
		if (!IdentityPipeline)
		{
			return false;
		}
		OutCaptureId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		IdentityPipeline->SetCaptureConfiguration(
			OutCaptureId,
			bCaptureBoneIdentity,
			bCaptureSourceGraph);
		PipelineOwners.Emplace(IdentityPipeline);
		PipelineStack->AddPipeline(IdentityPipeline);
	}
	Task.Options = PipelineStack;
	return true;
}

void ReleaseCompletedAssetImportTask(UAssetImportTask& Task)
{
	Task.AsyncResults.Reset();
	Task.Options = nullptr;
	ClearStandaloneFlagsInOwnedObjectTree(&Task);
}

bool ImportFbxAssets(
	FlilToonUnityPackageImportContext& Context,
	FlilToonImportProgress EnterProgress,
	float WorkBudget)
{
	struct FFbxImportTask
	{
		UAssetImportTask* Task = nullptr;
		FUnityFbxImportRequirements Requirements;
	};

	TArray<FFbxImportTask> Tasks;
	TArray<TStrongObjectPtr<UAssetImportTask>> TaskOwners;
	for (const FUnityPackageFileEntry& Entry : Context.Entries)
	{
		if (Entry.AssetTempFilename.IsEmpty() || Entry.Extension != TEXT("fbx"))
		{
			continue;
		}

		const FUnityModelImportSettings* ModelImportSettings = Context.ModelImportSettingsByGuid.Find(Entry.UnityGuid);
		const EFBXNormalImportMethod NormalImportMethod = ResolveFbxNormalImportMethodFromUnity(ModelImportSettings);
		const bool bComputeWeightedNormals = ShouldComputeWeightedNormalsFromUnity(ModelImportSettings);
		const FUnityFbxImportRequirements Requirements =
			ResolveUnityFbxImportRequirements(Context, Entry.UnityGuid);

		UAssetImportTask* Task = NewObject<UAssetImportTask>();
		UFbxImportUI* ImportUI = NewObject<UFbxImportUI>(Task);
		ImportUI->bAutomatedImportShouldDetectType = false;
		ImportUI->OriginalImportType = FBXIT_SkeletalMesh;
		ImportUI->MeshTypeToImport = FBXIT_SkeletalMesh;
		ImportUI->bImportAsSkeletal = true;
		ImportUI->bImportMesh = true;
		ImportUI->bImportAnimations = false;
		ImportUI->bImportMaterials = false;
		ImportUI->bImportTextures = false;
		ImportUI->bCreatePhysicsAsset = true;
		if (ImportUI->SkeletalMeshImportData)
		{
			ImportUI->SkeletalMeshImportData->NormalImportMethod = NormalImportMethod;
			ImportUI->SkeletalMeshImportData->NormalGenerationMethod = EFBXNormalGenerationMethod::MikkTSpace;
			ImportUI->SkeletalMeshImportData->bComputeWeightedNormals = bComputeWeightedNormals;
			ImportUI->SkeletalMeshImportData->VertexColorImportOption = EVertexColorImportOption::Replace;
			ImportUI->SkeletalMeshImportData->bPreserveSmoothingGroups = true;
			ImportUI->SkeletalMeshImportData->bKeepSectionsSeparate = true;
			ImportUI->SkeletalMeshImportData->bImportMeshesInBoneHierarchy = true;
			ImportUI->SkeletalMeshImportData->bImportVertexAttributes = true;
			ImportUI->SkeletalMeshImportData->bImportMorphTargets = Context.Options.bImportMorphTargets;
		}
		if (Requirements.bRequiresStaticMesh && ImportUI->StaticMeshImportData)
		{
			ImportUI->StaticMeshImportData->bCombineMeshes = false;
			ImportUI->StaticMeshImportData->NormalImportMethod = NormalImportMethod;
			ImportUI->StaticMeshImportData->NormalGenerationMethod = EFBXNormalGenerationMethod::MikkTSpace;
			ImportUI->StaticMeshImportData->bComputeWeightedNormals = bComputeWeightedNormals;
			ImportUI->StaticMeshImportData->VertexColorImportOption = EVertexColorImportOption::Replace;
		}

		Task->Filename = Entry.AssetTempFilename;
		Task->DestinationPath = Context.DestinationRoot / MakeUnitySourceSubPath(Context, Entry, TEXT("Meshes"));
		if (!ConfigureUnityAssetImportTaskDestination(Context, Task, FPaths::GetBaseFilename(Entry.UnityPath)))
		{
			AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Critical, TEXT("MissingImportDestinationPlan"), FString::Printf(TEXT("Missing preflight destination for FBX mesh %s."), *Entry.UnityPath), Entry.UnityGuid, Entry.UnityPath);
			continue;
		}
		Task->bAutomated = true;
		Task->bSave = false;
		Task->Options = ImportUI;
		Tasks.Add({ Task, Requirements });
		TaskOwners.Emplace(Task);
	}

	if (Tasks.Num() == 0)
	{

		return EnterProgress(WorkBudget, NSLOCTEXT("lilToonUE", "UnityPackageImportNoFbx", "No FBX meshes to import"));
	}

	FAssetToolsModule& AssetToolsModule = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools"));

	auto RecordImportedAnimationSequence = [&Context](const FUnityPackageFileEntry& SourceEntry, UAnimSequence& AnimSequence)
	{
		ClearInterchangeAssetImportStandaloneObjects(&AnimSequence);
		ClearGeneratedAssetImportSourceFiles(&AnimSequence);
		Context.ImportedAssetsByGuid.Add(SourceEntry.UnityGuid + TEXT(":Animation:") + AnimSequence.GetName(), &AnimSequence);
		Context.AnimationSequencesByGuid.FindOrAdd(SourceEntry.UnityGuid).AddUnique(&AnimSequence);
		AddGeneratedAsset(Context, TEXT("FbxAnimationSequence"), SourceEntry.UnityGuid, SourceEntry.UnityPath, &AnimSequence);
		AddGuidMapping(Context, SourceEntry.UnityGuid, SourceEntry.UnityPath, SourceEntry.AssetHash, &AnimSequence);
		if (Context.Report)
		{
			FlilToonUnityPackageAnimationSummary& Summary = Context.Report->AnimationSummaries.AddDefaulted_GetRef();
			Summary.UnityClipName = AnimSequence.GetName();
			Summary.UnityGuid = SourceEntry.UnityGuid;
			Summary.UnityPath = SourceEntry.UnityPath;
			Summary.UEAssetPath = FSoftObjectPath(&AnimSequence);
			Summary.SampleRate = static_cast<float>(AnimSequence.GetSamplingFrameRate().AsDecimal());
			Summary.LengthSeconds = AnimSequence.GetPlayLength();
		}
	};

	struct FProcessedFbxObjectCounts
	{
		int32 SkeletalMeshCount = 0;
		int32 StaticMeshCount = 0;
	};

	auto ProcessImportedObjects =
		[&Context, &RecordImportedAnimationSequence](
			const FFbxImportTask& ImportTask,
			const FUnityPackageFileEntry* SourceEntry,
			const FString& SkeletalIdentityCaptureId) -> FProcessedFbxObjectCounts
	{
		FProcessedFbxObjectCounts Counts;
		if (!SourceEntry || !ImportTask.Task)
		{
			return Counts;
		}

		for (UObject* Object : ImportTask.Task->GetObjects())
		{
			if (UAnimSequence* AnimSequence = Cast<UAnimSequence>(Object))
			{
				RecordImportedAnimationSequence(*SourceEntry, *AnimSequence);
				continue;
			}

			if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(Object))
			{
				Context.ImportedStaticMeshSourceGraphsByStaticMesh.Remove(StaticMesh);
				FUnityImportedStaticMeshSourceGraph StaticSourceGraph;
				if (TakeUnityInterchangeStaticMeshSourceGraph(
						SkeletalIdentityCaptureId,
						*StaticMesh,
						StaticSourceGraph))
				{
					StaticSourceGraph.SourceGuid = SourceEntry->UnityGuid;
					Context.ImportedStaticMeshSourceGraphsByStaticMesh.Add(
						StaticMesh,
						MoveTemp(StaticSourceGraph));
				}
				ClearInterchangeAssetImportStandaloneObjects(StaticMesh);
				ClearGeneratedAssetImportSourceFiles(StaticMesh);
				RepairUnityLodZeroStaticMaterialSlots(Context, *StaticMesh, *SourceEntry);
				ApplyUnityMeshVertexPrecision(StaticMesh);
				Context.ImportedAssetsByGuid.Add(SourceEntry->UnityGuid + TEXT(":Static"), StaticMesh);
				Context.StaticMeshesByGuid.FindOrAdd(SourceEntry->UnityGuid).AddUnique(StaticMesh);
				AddGeneratedAsset(Context, TEXT("StaticMesh"), SourceEntry->UnityGuid, SourceEntry->UnityPath, StaticMesh);
				AddGuidMapping(Context, SourceEntry->UnityGuid, SourceEntry->UnityPath, SourceEntry->AssetHash, StaticMesh);
				++Counts.StaticMeshCount;
				continue;
			}

			USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(Object);
			if (!SkeletalMesh)
			{
				continue;
			}

			Context.ImportedBoneIdentityMapsBySkeletalMesh.Remove(SkeletalMesh);
			FUnityImportedBoneIdentityMap ImportedBoneIdentityMap;
			if (TakeUnityInterchangeBoneIdentityMap(
					SkeletalIdentityCaptureId,
					*SkeletalMesh,
					ImportedBoneIdentityMap))
			{
				ImportedBoneIdentityMap.SourceGuid = SourceEntry->UnityGuid;
				Context.ImportedBoneIdentityMapsBySkeletalMesh.Add(
					SkeletalMesh,
					MoveTemp(ImportedBoneIdentityMap));
			}
			Context.ImportedSkeletalMeshSourceGraphsBySkeletalMesh.Remove(
				SkeletalMesh);
			FUnityImportedSkeletalMeshSourceGraph ImportedSourceGraph;
			if (TakeUnityInterchangeSkeletalMeshSourceGraph(
					SkeletalIdentityCaptureId,
					*SkeletalMesh,
					ImportedSourceGraph))
			{
				ImportedSourceGraph.SourceGuid = SourceEntry->UnityGuid;
				Context.ImportedSkeletalMeshSourceGraphsBySkeletalMesh.Add(
					SkeletalMesh,
					MoveTemp(ImportedSourceGraph));
			}

			ClearInterchangeAssetImportStandaloneObjects(SkeletalMesh);
			ClearGeneratedAssetImportSourceFiles(SkeletalMesh);
			DetachDiscardedMorphTargets(
				Context,
				SkeletalMesh,
				SourceEntry->UnityGuid,
				SourceEntry->UnityPath);
			RepairUnityLodZeroMaterialSlots(Context, *SkeletalMesh, *SourceEntry);
			ApplyUnityMeshVertexPrecision(SkeletalMesh);
			RegisterImportedMorphTargetCurves(SkeletalMesh);
			Context.TrackCreatedAsset(SkeletalMesh->GetSkeleton());
			Context.ImportedAssetsByGuid.Add(SourceEntry->UnityGuid, SkeletalMesh);
			Context.SkeletalMeshesByGuid.FindOrAdd(SourceEntry->UnityGuid).AddUnique(SkeletalMesh);
			AddGeneratedAsset(Context, TEXT("SkeletalMesh"), SourceEntry->UnityGuid, SourceEntry->UnityPath, SkeletalMesh);
			AddGuidMapping(Context, SourceEntry->UnityGuid, SourceEntry->UnityPath, SourceEntry->AssetHash, SkeletalMesh);
			++Counts.SkeletalMeshCount;
		}
		return Counts;
	};

	{
		FScopedInterchangeUfbxTranslatorOverride InterchangeUfbxTranslatorOverride(Context);
		if (!InterchangeUfbxTranslatorOverride.IsReady())
		{
			return false;
		}

		const float WorkPerTask = WorkBudget / static_cast<float>(Tasks.Num());
		for (int32 TaskIndex = 0; TaskIndex < Tasks.Num(); ++TaskIndex)
		{
			UAssetImportTask* Task = Tasks[TaskIndex].Task;
			const FUnityPackageFileEntry* SourceEntry = FindSourceEntryForImportTask(Context, Task);
			const FString MeshLabel = SourceEntry ? SourceEntry->UnityPath : FPaths::GetCleanFilename(Task ? Task->Filename : FString());
			if (!EnterProgress(
				WorkPerTask,
				FText::Format(
					NSLOCTEXT("lilToonUE", "UnityPackageImportMeshItem", "Importing mesh {0}/{1}: {2}"),
					FText::AsNumber(TaskIndex + 1),
					FText::AsNumber(Tasks.Num()),
					FText::FromString(MeshLabel))))
			{
				return false;
			}

			TArray<UAssetImportTask*> SingleTask;
			TArray<TStrongObjectPtr<UObject>> PipelineOwners;
			FString SkeletalIdentityCaptureId;
			UFbxImportUI* MeshImportUI = Cast<UFbxImportUI>(Task->Options);
			const bool bNeedsBoneIdentityCapture =
				MeshImportUI && SourceEntry &&
				NeedsUnityInterchangeBoneIdentityCapture(
					Context,
					SourceEntry->UnityGuid);
			// Every skeletal mesh needs its source graph to map slots to Unity
			// submeshes, including the asset defaults of meshes no Prefab uses.
			const bool bNeedsSourceGraphCapture = MeshImportUI && SourceEntry;
			const bool bUseSourceMeshTypes =
				Tasks[TaskIndex].Requirements.bRequiresStaticMesh;
			// Every mesh goes through an explicit pipeline stack, which also carries
			// Unity's vertex precision into the only mesh build.
			if (!MeshImportUI ||
				!ConfigureUnityInterchangeMeshPipeline(
					*Task,
					*MeshImportUI,
					bUseSourceMeshTypes,
					bNeedsBoneIdentityCapture,
					bNeedsSourceGraphCapture,
					SkeletalIdentityCaptureId,
					PipelineOwners))
			{
				if (bUseSourceMeshTypes)
				{
					AddDiagnostic(
						Context,
						ElilToonUnityPackageDiagnosticSeverity::Critical,
						TEXT("InterchangeFbxMeshPipelineUnavailable"),
						FString::Printf(
							TEXT("Could not configure the required Interchange mesh pipeline for %s."),
							*MeshLabel),
						SourceEntry ? SourceEntry->UnityGuid : FString(),
						SourceEntry ? SourceEntry->UnityPath : FString());
					continue;
				}
				// The FbxImportUI path builds the same mesh; ApplyUnityMeshVertexPrecision
				// then sets the precision with a second build.
				Task->Options = MeshImportUI;
				if (bNeedsBoneIdentityCapture || bNeedsSourceGraphCapture)
				{
					AddDiagnostic(
						Context,
						ElilToonUnityPackageDiagnosticSeverity::Warning,
						TEXT("InterchangeSkeletalIdentityCaptureUnavailable"),
						FString::Printf(
							TEXT("Could not attach exact skeletal source-identity capture to %s; unresolved prefab bone and render-section overrides will be skipped."),
							*MeshLabel),
						SourceEntry ? SourceEntry->UnityGuid : FString(),
						SourceEntry ? SourceEntry->UnityPath : FString());
				}
			}
			SingleTask.Add(Task);
			bool bRigPreparationSucceeded = true;
			{
				// Interchange's synchronous wait pumps its own tasks. Keep the hook scoped
				// so cancel/failure cannot leave a callback on another import.
				FOnInterchangeTaskSystemTick& Tick = UE::Interchange::FInterchangeTaskSystem::Get().OnTaskSystemTickDelegate();
				bool bPreparingRig = false;
				bool bBoundCompletedRigs = false;
				const FDelegateHandle Handle = Tick.AddLambda([&]
				{
					if (bPreparingRig || !bRigPreparationSucceeded || bBoundCompletedRigs) { return; }
					TGuardValue<bool> Guard(bPreparingRig, true);
					// Only meshes from completed import tasks are registered in Context.
					// Bind those rigs while the next FBX is building on worker threads.
					// The normal rig stage handles the last mesh and skips completed ones.
					// A tick also runs between main-thread pipeline steps. Doing this
					// work then would delay launching the next mesh's build instead of
					// overlapping it. Only use an actual asynchronous build wait.
					if (FSkinnedAssetCompilingManager::Get().GetNumRemainingJobs() > 0)
					{
						// Context gains this task's meshes only after ImportAssetTasks
						// returns. Once the previous meshes are handled, revisiting them
						// on every busy-wait tick only repeats allocation and sorting.
						bRigPreparationSucceeded = CreateUnityHumanoidControlRigAssets(Context, EnterProgress, false);
						bBoundCompletedRigs = true;
					}
				});
				ON_SCOPE_EXIT { Tick.Remove(Handle); };
				FUnityImportStepTimer Timer(TEXT("FBX.Interchange"));
				AssetToolsModule.Get().ImportAssetTasks(SingleTask);
			}

			FUnityImportStepTimer PostImportTimer(TEXT("FBX.PostImport"));
			const FProcessedFbxObjectCounts Counts = ProcessImportedObjects(
				Tasks[TaskIndex],
				SourceEntry,
				SkeletalIdentityCaptureId);
			ReleaseCompletedAssetImportTask(*Task);
			DiscardUnityInterchangeBoneIdentityCapture(
				SkeletalIdentityCaptureId);
			// Track this task's objects before returning so a failed/canceled rig
			// preparation also rolls back the FBX that was in flight.
			if (!bRigPreparationSucceeded) { return false; }
			TArray<FString> MissingRequiredTypes;
			if (Tasks[TaskIndex].Requirements.bRequiresSkeletalMesh &&
				Counts.SkeletalMeshCount == 0)
			{
				MissingRequiredTypes.Add(TEXT("SkeletalMesh"));
			}
			if (Tasks[TaskIndex].Requirements.bRequiresStaticMesh &&
				Counts.StaticMeshCount == 0)
			{
				MissingRequiredTypes.Add(TEXT("StaticMesh"));
			}
			if (!MissingRequiredTypes.IsEmpty())
			{
				AddDiagnostic(
					Context,
					ElilToonUnityPackageDiagnosticSeverity::Critical,
					TEXT("FbxMeshImportMissingRequiredTypes"),
					FString::Printf(
						TEXT("FBX import for %s did not produce required asset type(s): %s."),
						*MeshLabel,
						*FString::Join(MissingRequiredTypes, TEXT(", "))),
					SourceEntry ? SourceEntry->UnityGuid : FString(),
					SourceEntry ? SourceEntry->UnityPath : FString());
				continue;
			}
		}
	}

	return true;
}
