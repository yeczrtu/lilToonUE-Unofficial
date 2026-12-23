#pragma once

#include "CoreMinimal.h"
#include "UnityPackageImportContext.h"

class UMaterialInstanceConstant;

/** Which ModelImporter rule decides the Material of one FBX material. */
enum class EUnityModelMaterialRule : uint8
{
	Unresolved,
	/** externalObjects ("Remapped Materials") entry for the FBX material name. */
	ExternalObjectsRemap,
	/** Material Creation Mode None: Unity's default diffuse Material. */
	DefaultMaterial,
	/** Use External Materials (Legacy): an existing .mat found by Naming and Search. */
	LegacyExternalSearch,
	/** Use Embedded Materials: a Material generated from the FBX material. */
	Embedded,
};

const TCHAR* LexToString(EUnityModelMaterialRule Rule);

struct FUnityModelMaterialDecision
{
	EUnityModelMaterialRule Rule = EUnityModelMaterialRule::Unresolved;
	/** The serialized Material (remap target or legacy search result). */
	FUnityObjectRefLite MaterialRef;
	/** Key of the generated Material in ModelGeneratedMaterialsByGuid. */
	FString GeneratedName;
	/** How the rule was chosen, including any interpretation the Unity manual leaves open. */
	FString Detail;
};

/** True for Unity's built-in resource files ("unity default resources" and "unity_builtin_extra"), which no package or project folder holds. */
bool IsUnityBuiltinGuid(const FString& Guid);

/** Name of the generated Material that stands for Unity's default diffuse Material. */
extern const TCHAR* const UnityDefaultMaterialGeneratedName;

/**
 * Decides, as Unity's ModelImporter does, which Material a model's renderers
 * use for one FBX material when no Prefab overrides it.
 *
 * 1. Material Creation Mode None (materialImportMode 0, or importMaterials 0
 *    in older .meta files) uses Unity's default diffuse Material.
 * 2. An externalObjects entry whose name equals the FBX material name
 *    (ordinal, case-sensitive) is the Material.
 * 3. Use External Materials (Legacy) (materialLocation 0, and a pre-2017.2
 *    .meta without materialLocation) names the Material by materialName and
 *    looks for "<name>.mat" by materialSearch: the model folder's Materials,
 *    every parent folder's Materials up to Assets, or the whole package.
 * 4. Otherwise the Material is embedded: generated from the FBX material.
 */
FUnityModelMaterialDecision DecideUnityModelMaterial(
	FlilToonUnityPackageImportContext& Context,
	const FString& ModelGuid,
	const FString& FbxMaterialName);

/**
 * Adds an FUnityMaterialData for every Material Unity's ModelImporter would
 * generate for the package's models (embedded Materials and the default
 * diffuse Material), so they are converted with the serialized ones, and logs
 * every model's decisions. Run after Material Variants are resolved and before
 * shader conversion is planned.
 */
void PlanUnityModelGeneratedMaterials(FlilToonUnityPackageImportContext& Context);

/**
 * The imported Material a model's renderers use for one FBX material by
 * default. Null when the rule names a Material the package does not contain;
 * OutDetail then says which.
 */
UMaterialInstanceConstant* FindUnityModelDefaultMaterial(
	FlilToonUnityPackageImportContext& Context,
	const FString& ModelGuid,
	const FString& FbxMaterialName,
	FString* OutDetail = nullptr);

/**
 * The FBX material name of a Material subasset reference {fileID, guid: model}:
 * from the .meta's explicit table, or from the fileID Unity generates for
 * "Material" and the name.
 */
bool ResolveUnityModelMaterialSubassetName(
	FlilToonUnityPackageImportContext& Context,
	const FUnityObjectRefLite& Reference,
	FString& OutFbxMaterialName);

/**
 * The imported Material for any Unity Material reference: a serialized
 * Material by exact (guid, fileID), a model's Material subasset through
 * ModelImporter rules, a built-in Material as Unity's default diffuse
 * Material, or another import's Material (Resolve References Across Imports).
 * Null when the reference cannot be resolved; OutDetail says why.
 * bAdditionalDraw: the reference is a Renderer material beyond its submeshes.
 */
UMaterialInstanceConstant* FindImportedMaterialByRef(
	FlilToonUnityPackageImportContext& Context,
	const FUnityObjectRefLite& Reference,
	FString* OutDetail = nullptr,
	bool bAdditionalDraw = false);

/** For read-only callers: resolving may still create the default Material and cache FBX metadata. */
inline UMaterialInstanceConstant* FindImportedMaterialByRef(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityObjectRefLite& Reference,
	FString* OutDetail = nullptr,
	bool bAdditionalDraw = false)
{
	return FindImportedMaterialByRef(
		const_cast<FlilToonUnityPackageImportContext&>(Context),
		Reference,
		OutDetail,
		bAdditionalDraw);
}
