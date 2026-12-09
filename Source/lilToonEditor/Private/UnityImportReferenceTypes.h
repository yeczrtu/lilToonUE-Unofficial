#pragma once

#include "CoreMinimal.h"

struct FUnityObjectRefLite
{
	int64 FileId = 0;
	FString Guid;
	int32 Type = 0;

	bool IsValid() const
	{
		return !Guid.IsEmpty();
	}
};

enum class EUnityMaterialSemanticFamily : uint8
{
	None,
	Skin,
	Face,
	Facial,
	Hair,
	Hair2,
	Eye,
	Costume,
	Bandage,
	Matcap
};

struct FUnityTexEnvLite
{
	FUnityObjectRefLite Texture;
	FVector2f Scale = FVector2f(1.0f, 1.0f);
	FVector2f Offset = FVector2f::ZeroVector;
};

struct FUnityPackageFileEntry
{
	FString EntryId;
	FString UnityPath;
	FString UnityGuid;
	FString Extension;
	FString AssetTempFilename;
	FString AssetHash;
	FString MetaText;
	TArray<uint8> AssetBytes;
	bool bHasPathname = false;
	bool bHasMeta = false;
	bool bHasAsset = false;
};

struct FUnityMaterialConversionPlan;
struct FUnitylilToonMaterialShader;
struct FUnitylilToonParsedShader;

/** Where a material's shader was found. Saved properties of an unresolved shader may belong to an earlier shader. */
enum class EUnityShaderResolution : uint8
{
	Unresolved,
	Package,
	SearchDirectory,
	KnownCatalog
};

struct FUnityMaterialData
{
	FUnityPackageFileEntry* Source = nullptr;
	int64 UnityFileId = 0;
	FString Name;
	/** Material Variant parent (Unity 2022.1+), invalid for a plain Material. */
	FUnityObjectRefLite ParentRef;
	/**
	 * Set for a Material that Unity's ModelImporter generates from an FBX
	 * material (embedded, or the Default-Material when import is off) rather
	 * than one read from a serialized asset. Source is then the model entry.
	 */
	bool bGeneratedByModelImporter = false;
	FString ShaderGuid;
	FString ShaderPath;
	int64 ShaderFileId = 0;
	FString ShaderDeclaredName;
	TMap<FString, float> ShaderDefaultFloats;
	TMap<FString, FLinearColor> ShaderDefaultColors;
	TMap<FString, FString> ShaderDefaultTextures;
	TSharedPtr<FUnityMaterialConversionPlan> ConversionPlan;
	/** The lilToon shader a lilToon material renders with, set before translation (UnitylilToonShaders.h). */
	TSharedPtr<FUnitylilToonMaterialShader> lilToonShader;
	/** Passes of a resolved .shader read as a lilToon shader; null when the source is not one or cannot be read. */
	TSharedPtr<FUnitylilToonParsedShader> ResolvedShaderlilToonSource;
	FString ResolvedShaderlilToonSourceError;
	/** True only when the referenced shader asset supplied non-empty source bytes. */
	bool bResolvedShaderSourceAvailable = false;
	/** True only when the resolved shader source declares lilToon's semantic FakeShadow contract. */
	bool bResolvedShaderDefinesFakeShadow = false;
	/** Absolute Unity queue from the resolved shader (Geometry when no valid tag exists), or INDEX_NONE when unavailable. */
	int32 ResolvedShaderDefaultRenderQueue = INDEX_NONE;
	EUnityShaderResolution ShaderResolution = EUnityShaderResolution::Unresolved;
	/** Property names the resolved .shader declares; valid only when bShaderDeclaredPropertiesKnown. */
	TSet<FString> ShaderDeclaredProperties;
	bool bShaderDeclaredPropertiesKnown = false;
	/** Render-state property names of a catalogued shader whose full declarations vary between versions. */
	TSet<FString> ShaderRenderStateProperties;
	bool bShaderRenderStatePropertiesKnown = false;
	/** RenderType tag and first-pass state of the resolved shader: a literal ("Off", "SrcAlpha OneMinusSrcAlpha") or a "[_Property]" reference. */
	FString ResolvedShaderRenderType;
	FString ResolvedShaderCull;
	FString ResolvedShaderZWrite;
	FString ResolvedShaderZTest;
	FString ResolvedShaderBlend;
	FString ShaderKeywords;
	TSet<FString> ValidShaderKeywords;
	TSet<FString> InvalidShaderKeywords;
	bool bHasValidShaderKeywordsList = false;
	int32 CustomRenderQueue = -1;
	TSet<FString> DisabledShaderPasses;
	TMap<FString, FString> StringTags;
	TMap<FString, FUnityTexEnvLite> Textures;
	TMap<FString, float> Floats;
	TMap<FString, FLinearColor> Colors;
	TSet<FString> UsedProperties;
};
