#pragma once

#include "CoreMinimal.h"

/**
 * lilToon 2.3.4 shader declarations, generated from lilToon's repository at the 2.3.4 tag
 * (Assets/lilToon/Shader) by dev/Generate-UnitylilToonShaders.mjs.
 *
 * A Unity material renders with the shader its m_Shader names: each declared property takes
 * the saved value or, when none is saved, the shader's default; saved values the shader does
 * not declare do nothing. What a variant draws (render mode, outline, transparent passes, fur,
 * gem, refraction, Lite, tessellation, Multi) is read from the passes it compiles, never from
 * its file name.
 */

enum class EUnityShaderPropertyType : uint8
{
	Float,
	Range,
	Int,
	Integer,
	Color,
	Vector,
	Texture
};

/** LIL_* defines a lilToon pass compiles with. */
namespace UnitylilToonDefine
{
enum : uint32
{
	OUTLINE = 1u << 0,
	FUR = 1u << 1,
	FUR_PRE = 1u << 2,
	TRANSPARENT_PRE = 1u << 3,
	GEM = 1u << 4,
	GEM_PRE = 1u << 5,
	REFRACTION = 1u << 6,
	REFRACTION_BLUR2 = 1u << 7,
	FAKESHADOW = 1u << 8,
	LITE = 1u << 9,
	TESSELLATION = 1u << 10,
	MULTI = 1u << 11,
	PASS_FORWARD = 1u << 12,
	PASS_FORWARDADD = 1u << 13,
	PASS_SHADOWCASTER = 1u << 14,
	PASS_META = 1u << 15,
	BAKER = 1u << 16
};
}

struct FUnitylilToonShaderProperty
{
	const TCHAR* Name;
	EUnityShaderPropertyType Type;
	float Default[4];
	/** Default texture name ("white", "bump", ...) of a texture property, else null. */
	const TCHAR* TextureDefault;
};

struct FUnitylilToonShaderStencil
{
	const TCHAR* Ref;
	const TCHAR* ReadMask;
	const TCHAR* WriteMask;
	const TCHAR* Comp;
	const TCHAR* Pass;
	const TCHAR* Fail;
	const TCHAR* ZFail;
};

/** A pass a shader draws, after UsePass resolution. Render-state commands keep their ShaderLab text ("[_Cull]", "Off"). */
struct FUnitylilToonShaderPass
{
	const TCHAR* Name;
	const TCHAR* LightMode;
	/** Declared name of the shader the pass is defined in. */
	const TCHAR* SourceShader;
	uint32 Defines;
	/** LIL_RENDER (0 opaque, 1 cutout, 2 transparent), or -1 when the pass does not define it. */
	int32 Render;
	const TCHAR* Cull;
	const TCHAR* ZWrite;
	const TCHAR* ZTest;
	const TCHAR* ZClip;
	const TCHAR* Blend;
	const TCHAR* BlendOp;
	const TCHAR* AlphaToMask;
	const TCHAR* ColorMask;
	const TCHAR* Offset;
	FUnitylilToonShaderStencil Stencil;
};

struct FUnitylilToonShader
{
	const TCHAR* Guid;
	const TCHAR* FileName;
	const TCHAR* DeclaredName;
	/** Absolute SubShader Queue tag (Geometry 2000 when absent). */
	int32 Queue;
	const TCHAR* RenderType;
	uint16 PropertyOffset;
	uint16 PropertyCount;
	uint16 PassOffset;
	uint16 PassCount;
};

/** The lilToon version value (_lilToonVersion) of the shaders the table was generated from. */
int32 GetUnitylilToonShaderTableVersionValue();
TConstArrayView<FUnitylilToonShader> GetUnitylilToonShaders();
const FUnitylilToonShader* FindUnitylilToonShaderByGuid(const FString& Guid);
const FUnitylilToonShader* FindUnitylilToonShaderByName(const FString& DeclaredName);
TArray<const FUnitylilToonShaderProperty*> GetUnitylilToonShaderProperties(const FUnitylilToonShader& Shader);
TConstArrayView<FUnitylilToonShaderPass> GetUnitylilToonShaderPasses(const FUnitylilToonShader& Shader);

/** The parts of a pass that decide what a variant draws. */
struct FUnitylilToonPassInfo
{
	FString Name;
	FString LightMode;
	uint32 Defines = 0;
	int32 Render = INDEX_NONE;
};

TArray<FUnitylilToonPassInfo> GetUnitylilToonShaderPassInfos(const FUnitylilToonShader& Shader);

/** A ShaderLab source read for the passes its first SubShader draws. */
struct FUnitylilToonParsedShader
{
	FString DeclaredName;
	int32 Queue = 2000;
	FString RenderType;
	TArray<FUnitylilToonPassInfo> Passes;
};

/**
 * Reads the first SubShader of a ShaderLab source: its Queue and RenderType tags and its passes.
 * UsePass names resolve against the lilToon table. Returns false (with a reason) when the source
 * cannot be read or a UsePass names a shader the table does not have.
 */
bool ParseUnitylilToonShaderSource(const FString& Source, FUnitylilToonParsedShader& OutShader, FString& OutError);

/** What a lilToon variant draws. */
struct FUnitylilToonVariant
{
	/** LIL_RENDER of the drawn passes; INDEX_NONE for Multi, whose keywords decide. */
	int32 Render = 0;
	/** FORWARD: the surface itself. */
	bool bSurface = false;
	bool bForwardAdd = false;
	bool bShadowCaster = false;
	bool bOutline = false;
	bool bForwardAddOutline = false;
	/** FORWARD_BACK: the two-pass transparent back faces. */
	bool bTransparentPre = false;
	bool bFur = false;
	bool bFurPasses = false;
	bool bForwardAddFur = false;
	bool bFurPre = false;
	bool bGem = false;
	bool bRefraction = false;
	bool bRefractionBlur = false;
	bool bFakeShadow = false;
	bool bLite = false;
	bool bTessellation = false;
	bool bMulti = false;
};

/**
 * Describes the passes Unity draws. A material disables passes by LightMode
 * (m_DisabledShaderPasses, compared case-insensitively, not by pass Name; measured by rendering
 * in Unity 2022.3); those passes are left out.
 */
FUnitylilToonVariant DescribeUnitylilToonVariant(TConstArrayView<FUnitylilToonPassInfo> Passes, const TSet<FString>& DisabledLightModes);

enum class EUnitylilToonShaderSource : uint8
{
	/** The material's shader is a lilToon 2.3.4 shader (by GUID, or by the declared name of a bundled copy). */
	Table,
	/** A bundled lilToon-based .shader the table does not list, read for its passes and Properties. */
	Source,
	/** The shader cannot be read; a table variant was chosen from indirect evidence. */
	Guessed
};

/** The lilToon shader a material renders with, and what it draws. */
struct FUnitylilToonMaterialShader
{
	EUnitylilToonShaderSource Source = EUnitylilToonShaderSource::Guessed;
	/** Table entry whose declarations apply (Table and Guessed). */
	const FUnitylilToonShader* TableShader = nullptr;
	FString DeclaredName;
	int32 Queue = 2000;
	FString RenderType;
	TArray<FUnitylilToonPassInfo> Passes;
	/** What the material draws: the passes less those the material disables. */
	FUnitylilToonVariant Variant;
	/** How the shader was identified; for Guessed, what the guess rests on. */
	FString Evidence;
	/** Declared properties the material does not save; they take the shader's default. */
	TSet<FString> DefaultedProperties;
	/** Saved properties the shader does not declare; Unity ignores them. */
	TArray<FString> IgnoredProperties;
};

/** lilToon 2.3.4 lilShaderUtils name checks, which its editor uses to set up Multi materials. */
namespace UnitylilToonShaderNames
{
bool IsMulti(const FString& ShaderName);
bool IsOutline(const FString& ShaderName);
bool IsRefraction(const FString& ShaderName);
bool IsFur(const FString& ShaderName);
bool IsGem(const FString& ShaderName);
}
