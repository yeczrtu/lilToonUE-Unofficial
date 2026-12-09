#pragma once

#include "CoreMinimal.h"
#include "UnityImportReferenceTypes.h"

class FReferenceCollector;
class UMaterialInterface;
class UPackage;
class UTexture2D;
class UTextureCube;
class UlilToonMaterialInstance;
class UlilToonUnityPackageImportSession;
struct FlilToonUnityPackageImportContext;

/**
 * What a reference to a Unity asset outside the package binds to. One Unity material
 * becomes a lilToon instance (components) and a UE Standard copy (mesh asset slots);
 * placeholders look the way Unity draws the missing asset where it is used, so each
 * use has its own address below the Unity reference root: a texture as the default
 * texture the shader declares for the property, a material in a submesh slot as
 * Unity's conspicuous missing material, and a material in an additional draw as no draw.
 */
enum class EUnityExternalReferenceProduct : uint8
{
	Texture,
	NormalTexture,
	BlackTexture,
	GrayTexture,
	TextureCube,
	lilToonMaterial,
	lilToonAdditionalDrawMaterial,
	UEStandardMaterial
};

/** The default texture a shader declares for a texture property ("white", "black", "gray", "bump"). */
enum class EUnityExternalTextureDefault : uint8
{
	White,
	Black,
	Gray,
	Bump
};

/** Per-import resolution state, owned by the import context. */
class FUnityExternalReferenceState;

/**
 * Binds a material or texture reference whose GUID is not in the package: the address's
 * redirector or user asset, else the earliest earlier import's asset, else a placeholder
 * at the address. Returns nullptr when the option is off or the reference does not
 * qualify (in the package, built-in, another fileID), so the caller keeps its own handling.
 */
UObject* ResolveExternalUnityReference(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityObjectRefLite& Reference,
	EUnityExternalReferenceProduct Product,
	const FString& Referencer);
UTexture2D* ResolveExternalUnityTexture(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityObjectRefLite& Reference,
	EUnityExternalTextureDefault Default,
	const FString& Referencer);
UTextureCube* ResolveExternalUnityTextureCube(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityObjectRefLite& Reference,
	const FString& Referencer);
/** bAdditionalDraw: for a Renderer material beyond its submeshes, which Unity skips while it is missing. */
UlilToonMaterialInstance* ResolveExternalUnityMaterial(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityObjectRefLite& Reference,
	const FString& Referencer,
	bool bAdditionalDraw = false);

/** True for an object a resolution above returned: its content must not steer this import. */
bool IsExternalUnityReferenceObject(const FlilToonUnityPackageImportContext& Context, const UObject* Object);
/** The UE Standard counterpart of an external lilToon material, resolved the same way. */
UMaterialInterface* FindExternalUEStandardMaterial(
	const FlilToonUnityPackageImportContext& Context,
	const UMaterialInterface* lilToonMaterial);
/** True for a placeholder the importer created at a Unity reference address. */
bool IsUnityReferenceStub(const UObject* Object);
TArray<FSoftObjectPath> GetCreatedUnityReferenceStubPaths(const FlilToonUnityPackageImportContext& Context);
void AddExternalUnityReferenceObjects(const FUnityExternalReferenceState& State, FReferenceCollector& Collector);

/**
 * Validates the reference root against the import destination: a separate folder,
 * neither inside nor containing it.
 */
bool ValidateUnityReferenceRoot(const FString& Root, const FString& DestinationRoot, FString& OutError);

/**
 * Runs after every import stage succeeded. Replaces the unedited placeholders whose
 * assets this import provides with redirectors to them, repoints loaded referencers in
 * memory without dirtying their saved packages, and returns the placeholder and
 * redirector packages this import created or changed.
 */
void FinalizeExternalUnityReferences(FlilToonUnityPackageImportContext& Context, TArray<UPackage*>& OutModifiedPackages);

struct FUnityReferenceCommandResult
{
	int32 ResolvedCount = 0;
	int32 RetargetedCount = 0;
	int32 DirectReferenceCount = 0;
	TArray<FString> Warnings;
};

/** Replaces every unedited placeholder below the reference root whose asset an import now provides. */
FUnityReferenceCommandResult ResolveAllUnityReferencesNow();
/** Points the addresses of the assets this import provides at this import's assets. */
FUnityReferenceCommandResult UseImportForSharedUnityReferences(UlilToonUnityPackageImportSession* Session);
