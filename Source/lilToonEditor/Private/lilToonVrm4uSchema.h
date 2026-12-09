#pragma once

#include "CoreMinimal.h"

class UClass;
class UMaterialInterface;
class UObject;
class UTexture;
class UTexture2D;

/**
 * VRM4U (github.com/ruyo/VRM4U, MIT) as lilToonUE converts its materials. lilToonUE has no build,
 * plugin or asset dependency on it: its plugin, classes, assets and material parameters are found
 * by name when the plugin is enabled, and this is the only code that names them. A version that
 * lacks one of them is reported as unavailable instead of being read or written.
 */
namespace lilToon::Vrm4u
{
/** The VRM4U release this integration was validated with. */
extern const TCHAR* const ValidatedRelease;

/** VRM4U's import material types that lilToon materials convert to (UE5 material sets). */
enum class ETarget : uint8
{
	MToonUnlit,
	MToonLit,
	Subsurface,
	SubsurfaceProfile,
};

enum class EMaterialKind : uint8
{
	/** Not a VRM4U material. */
	None,
	/** An MToon material instance that the conversion reads. */
	MToon,
	/** The separate outline instance VRM4U may generate next to an MToon one. */
	Outline,
	/** A VRM4U material of another type (Unlit, glTF PBR, UEFN, custom). */
	Other,
};

/** What one of VRM4U's placeholder textures stands for in a texture slot. */
enum class EPlaceholder : uint8
{
	/** Not a placeholder. */
	None,
	/** Opaque white: the slot's factor applies as it is. */
	White,
	/** Black: the slot contributes nothing. */
	Black,
	/** Mid gray. */
	Gray,
	/** A flat normal map. */
	FlatNormal,
	/** The grid the parents show when VRM4U's importer leaves an untextured material without its white placeholder. */
	MissingTexture,
};

/** The material parameters the conversion reads or writes, by meaning. */
enum class EParam : uint8
{
	BaseColor,
	MainTex,
	ShadeColor,
	ShadeTex,
	ShadeShift,
	ShadeToony,
	ReceiveShadowRate,
	LightColorAttenuation,
	NormalTex,
	NormalScale,
	RimColor,
	RimTex,
	RimFresnelPower,
	RimLift,
	RimLightingMix,
	MatCapTex,
	EmissionColor,
	EmissionTex,
	OutlineWidthMode,
	OutlineWidth,
	OutlineColor,
	OutlineLightingMix,
	OutlineWidthTex,
	UvAnimScrollX,
	UvAnimScrollY,
	UvAnimRotation,
	UvAnimMaskTex,
	/** 1 for VRM 1.0 (MToon 1.0) semantics, 0 for VRM 0.x. */
	Vrm10Mode,
	/** 1 for glTF OPAQUE; the base material is Masked, so this alone separates opaque from cutout. */
	Opaque,
	/** Static switches that turn whole features off in VRM4U's graph (on in its default parents). */
	UseNormalMap,
	UseRim,
	UseMatCap,
	UseEmissionMap,
	UseUvAnim,
	Count
};

enum class EParamType : uint8
{
	Scalar,
	Vector,
	Texture,
	/** A static switch, or a scalar read as true above 0.5 when the parent has no such switch. */
	Bool,
};

struct FParamSpec
{
	EParamType Type = EParamType::Scalar;
	/** Names in order of preference; the first one the material's parent exposes is used. */
	TArray<FName> Candidates;
};

/** True when VRM4U is enabled and has every class and asset used here; otherwise OutReason says why. */
bool IsAvailable(FString* OutReason = nullptr);

/** VersionName of the enabled plugin; empty when it is not enabled. */
FString GetVersion();

/** True for object or package paths inside VRM4U's content (its mount point). */
bool IsContentPath(FStringView Path);
bool IsContent(const UObject* Object);

/** The kind of a material, from its parent chain. Loads nothing. */
EMaterialKind Classify(const UMaterialInterface& Material);
/** The kind of a material from its immediate parent's object path (the asset registry Parent tag). */
EMaterialKind ClassifyParentPath(FStringView ParentObjectPath);

const FParamSpec& GetParamSpec(EParam Param);
/** Overrides VRM4U writes on import that its UE5 parents do not render, or that the effective render state supersedes. */
bool IsIgnoredOverride(FName ParameterName);

/** The parent for a converted material: Target's material set entry for the blend and sidedness. */
UMaterialInterface* ResolveTargetParent(ETarget Target, bool bTranslucent, bool bTwoSided, FString& OutError);

/** The meaning of a VRM4U placeholder texture; None for every other texture. */
EPlaceholder ClassifyPlaceholder(const UTexture& Texture);
/** The white placeholder VRM4U's importer sets for untextured materials; null when it cannot be loaded. */
UTexture2D* LoadWhiteTexture();

/** VRM4U's outline component class (a Blueprint component); null with OutError when it cannot be loaded. */
UClass* LoadOutlineComponentClass(FString& OutError);
/** Sets the outline component's template to build outlines from the mesh's own materials. */
bool ConfigureOutlineComponent(UObject& ComponentTemplate, FString& OutError);

/** The linear color VRM4U renders for a stored color parameter. */
FLinearColor DecodeColor(const FLinearColor& Stored, bool bVrm10Mode);
/** The stored value that VRM4U renders as Linear. */
FLinearColor EncodeColor(const FLinearColor& Linear, bool bVrm10Mode);
}
