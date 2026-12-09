#include "UnityToLilToonMaterialTranslator.h"

#include "UnityPackageDiagnostics.h"
#include "UnityPackageImportContext.h"
#include "UnityTextureAssetImporter.h"
#include "UnityYamlPrimitives.h"
#include "UnitylilToonShaders.h"

#include "Engine/Texture2D.h"
#include "Engine/TextureCube.h"
#include "lilToonCompiledMaterial.h"
#include "lilToonMaterialDefinition.h"
#include "lilToonUnityPackageImportData.h"
#include "lilToonUnityRenderState.h"
#include "UObject/UObjectGlobals.h"
#include "Misc/Paths.h"

#include <initializer_list>

#include "UnityToLilToonMaterialTranslatorInternal.h"

namespace UE::lilToon::UnityMaterial::Private
{
namespace
{
FString MaterialGuid(const FUnityMaterialData& Material)
{
	return Material.Source ? Material.Source->UnityGuid : FString();
}

FString MaterialPath(const FUnityMaterialData& Material)
{
	return Material.Source ? Material.Source->UnityPath : FString();
}

/**
 * The saved keywords, as Unity 2022.3 writes them. Unity 2022.3 also enables an
 * m_InvalidKeywords entry that the current shader declares; that is not modelled, and does not matter
 * for the Multi keywords queried here, which SetupUnitylilToonMultiMaterial rewrites from properties.
 */
TSet<FString> GetUnityEffectiveShaderKeywords(const FUnityMaterialData& Material)
{
	if (Material.bHasValidShaderKeywordsList)
	{
		return Material.ValidShaderKeywords;
	}
	TSet<FString> Keywords;
	ParseUnityShaderKeywordText(Keywords, Material.ShaderKeywords);
	Keywords.Append(Material.ValidShaderKeywords);
	for (const FString& Invalid : Material.InvalidShaderKeywords)
	{
		Keywords.Remove(Invalid);
	}
	return Keywords;
}

const FUnitylilToonShader* FindUnitylilToonShaderByFileName(const FString& FileName)
{
	for (const FUnitylilToonShader& Shader : GetUnitylilToonShaders())
	{
		if (FileName.Equals(Shader.FileName, ESearchCase::IgnoreCase))
		{
			return &Shader;
		}
	}
	return nullptr;
}
}

bool HasUnityShaderKeyword(const FUnityMaterialData& Material, const TCHAR* Keyword)
{
	const FString NormalizedKeyword = NormalizeUnityShaderKeywordToken(Keyword);
	if (NormalizedKeyword.IsEmpty())
	{
		return false;
	}

	if (Material.bHasValidShaderKeywordsList)
	{
		return Material.ValidShaderKeywords.Contains(NormalizedKeyword);
	}
	if (Material.InvalidShaderKeywords.Contains(NormalizedKeyword))
	{
		return false;
	}
	if (Material.ValidShaderKeywords.Contains(NormalizedKeyword))
	{
		return true;
	}

	TSet<FString> LegacyKeywords;
	ParseUnityShaderKeywordText(LegacyKeywords, Material.ShaderKeywords);
	return LegacyKeywords.Contains(NormalizedKeyword);
}

const FUnitylilToonShader* FindKnownUnitylilToonShader(const FUnityMaterialData& Material)
{
	if (const FUnitylilToonShader* Shader = FindUnitylilToonShaderByGuid(Material.ShaderGuid))
	{
		return Shader;
	}
	// A package or search directory may carry lilToon under other GUIDs; the declaration names the variant.
	if ((Material.ShaderResolution == EUnityShaderResolution::Package || Material.ShaderResolution == EUnityShaderResolution::SearchDirectory) &&
		Material.ShaderPath.EndsWith(TEXT(".shader"), ESearchCase::IgnoreCase) && !Material.ShaderDeclaredName.IsEmpty())
	{
		return FindUnitylilToonShaderByName(Material.ShaderDeclaredName);
	}
	return nullptr;
}

const FUnitylilToonVariant& GetUnitylilToonVariant(const FUnityMaterialData& Material)
{
	// A material built without a shader (an animated property probe) behaves as lts.shader.
	static const FUnitylilToonVariant Fallback = []
	{
		const FUnitylilToonShader* Shader = FindUnitylilToonShaderByFileName(TEXT("lts.shader"));
		return Shader ? DescribeUnitylilToonVariant(GetUnitylilToonShaderPassInfos(*Shader), TSet<FString>()) : FUnitylilToonVariant();
	}();
	return Material.lilToonShader ? Material.lilToonShader->Variant : Fallback;
}

// -------------------------------------------------------------------------------------------------
// Unreadable shaders: a table variant chosen from indirect evidence, always reported.

FString GetUnityMaterialShaderFingerprint(const FUnityMaterialData& Material)
{
	// Only the shader picks a render path. Folder and material names are user data, and saved
	// keywords outlive a shader switch (Unity keeps them as m_InvalidKeywords, measured in
	// Unity 2022.3): "USE_REFLECTION_PROBE" would otherwise read as "_ref".
	return (FPaths::GetCleanFilename(Material.ShaderPath) + TEXT(" ") + Material.ShaderDeclaredName).ToLower();
}

FString GetUnityMaterialStringTagValue(const FUnityMaterialData& Material, const TCHAR* TagKey)
{
	const FString NormalizedKey = NormalizeUnityMaterialToken(FString(TagKey), true);
	if (const FString* Value = Material.StringTags.Find(NormalizedKey))
	{
		return *Value;
	}
	return FString();
}

bool UnityMaterialStringTagContains(const FUnityMaterialData& Material, const TCHAR* TagKey, const TCHAR* Needle)
{
	return GetUnityMaterialStringTagValue(Material, TagKey).Contains(Needle, ESearchCase::IgnoreCase);
}

bool HasUnityTransparentRenderTag(const FUnityMaterialData& Material)
{
	return UnityMaterialStringTagContains(Material, TEXT("RenderType"), TEXT("Transparent")) ||
		UnityMaterialStringTagContains(Material, TEXT("Queue"), TEXT("Transparent"));
}

bool HasUnityCutoutRenderTag(const FUnityMaterialData& Material)
{
	return UnityMaterialStringTagContains(Material, TEXT("RenderType"), TEXT("Cutout")) ||
		UnityMaterialStringTagContains(Material, TEXT("Queue"), TEXT("AlphaTest"));
}

bool HasUnityBaseColorTransparency(const FUnityMaterialData& Material)
{
	if (const FLinearColor* Color = Material.Colors.Find(TEXT("_Color")))
	{
		return Color->A < 0.999f;
	}
	return false;
}

bool HasUnitylilToonPropertySet(const FUnityMaterialData& Material)
{
	return HasUnitylilToonPropertySet(
		[&Material](const TCHAR* Key) { return Material.Floats.Contains(FString(Key)); },
		[&Material](const TCHAR* Key) { return Material.Colors.Contains(FString(Key)); },
		[&Material](const TCHAR* Key) { return Material.Textures.Contains(FString(Key)); });
}

bool HasUnitylilToonPropertySet(
	TFunctionRef<bool(const TCHAR*)> HasFloat,
	TFunctionRef<bool(const TCHAR*)> HasColor,
	TFunctionRef<bool(const TCHAR*)> HasTexture)
{
	// Outline, rim and emission names are shared by most toon shaders; only these are lilToon's own.
	if (!HasFloat(TEXT("_TransparentMode")) && !HasFloat(TEXT("_AsUnlit")) &&
		!HasFloat(TEXT("_lilDirectionalLightStrength")) && !HasFloat(TEXT("_AlphaMaskMode")))
	{
		return false;
	}

	int32 Score = 0;
	if (HasFloat(TEXT("_TransparentMode")))
	{
		Score += 2;
	}
	if (HasFloat(TEXT("_UseOutline")) || HasFloat(TEXT("_OutlineWidth")))
	{
		Score += 2;
	}
	if (HasFloat(TEXT("_AsUnlit")) || HasFloat(TEXT("_lilDirectionalLightStrength")))
	{
		Score += 2;
	}
	if (HasTexture(TEXT("_AlphaMask")) || HasFloat(TEXT("_AlphaMaskMode")))
	{
		Score += 1;
	}
	if (HasColor(TEXT("_OutlineColor")) || HasColor(TEXT("_RimColor")) || HasColor(TEXT("_EmissionColor")))
	{
		Score += 1;
	}
	if (HasFloat(TEXT("_ShadowBorder")) || HasFloat(TEXT("_ShadowBlur")) || HasFloat(TEXT("_UseRim")))
	{
		Score += 1;
	}
	return Score >= 3;
}

bool HasUnitylilToonShaderIdentity(const FUnityMaterialData& Material)
{
	const FString ShaderFingerprint = GetUnityMaterialShaderFingerprint(Material);
	return FindKnownUnitylilToonShader(Material) != nullptr ||
		ShaderFingerprint.Contains(TEXT("liltoon")) ||
		ShaderFingerprint.Contains(TEXT("ltspass")) ||
		Material.ShaderPath.EndsWith(TEXT(".lilcontainer"), ESearchCase::IgnoreCase);
}

namespace
{
ElilToonBlendMode ConvertUnityTransparentMode(float TransparentMode)
{
	switch (FMath::RoundToInt(TransparentMode))
	{
	case 1: return ElilToonBlendMode::Cutout;
	case 2: return ElilToonBlendMode::Transparent;
	case 3: return ElilToonBlendMode::Refraction;
	case 4: return ElilToonBlendMode::Fur;
	case 5: return ElilToonBlendMode::FurCutout;
	case 6: return ElilToonBlendMode::Gem;
	default: return ElilToonBlendMode::Opaque;
	}
}

bool TryGuessBlendModeFromShaderFingerprint(const FString& ShaderFingerprint, ElilToonBlendMode& OutBlendMode)
{
	if (ShaderFingerprint.Contains(TEXT("ref_blur")) || ShaderFingerprint.Contains(TEXT("refractionblur")))
	{
		OutBlendMode = ElilToonBlendMode::RefractionBlur;
		return true;
	}
	if (ShaderFingerprint.Contains(TEXT("_ref")) || ShaderFingerprint.Contains(TEXT("refraction")))
	{
		OutBlendMode = ElilToonBlendMode::Refraction;
		return true;
	}
	if (ShaderFingerprint.Contains(TEXT("gem")))
	{
		OutBlendMode = ElilToonBlendMode::Gem;
		return true;
	}
	if (ShaderFingerprint.Contains(TEXT("fur_cutout")) || ShaderFingerprint.Contains(TEXT("furcutout")) || ShaderFingerprint.Contains(TEXT("furonly_cutout")))
	{
		OutBlendMode = ElilToonBlendMode::FurCutout;
		return true;
	}
	if (ShaderFingerprint.Contains(TEXT("fur")))
	{
		OutBlendMode = ElilToonBlendMode::Fur;
		return true;
	}
	if (ShaderFingerprint.Contains(TEXT("cutout")))
	{
		OutBlendMode = ElilToonBlendMode::Cutout;
		return true;
	}
	if (ShaderFingerprint.Contains(TEXT("transparent")) || ShaderFingerprint.Contains(TEXT("_trans")) ||
		ShaderFingerprint.Contains(TEXT("onetrans")) || ShaderFingerprint.Contains(TEXT("twotrans")) || ShaderFingerprint.Contains(TEXT("overlay")))
	{
		OutBlendMode = ElilToonBlendMode::Transparent;
		return true;
	}
	return false;
}

bool IsUnityAlphaReferencingBlendFactor(int32 BlendFactor)
{
	return BlendFactor == 5 || BlendFactor == 7 || BlendFactor == 8 || BlendFactor == 9 || BlendFactor == 10;
}
}

bool HasUnityRgbAlphaBlendState(FUnityMaterialData& Material)
{
	const float* SrcBlend = Material.Floats.Find(TEXT("_SrcBlend"));
	const float* DstBlend = Material.Floats.Find(TEXT("_DstBlend"));
	if (!SrcBlend && !DstBlend)
	{
		return false;
	}
	const int32 Src = SrcBlend ? FMath::RoundToInt(*SrcBlend) : 1;
	const int32 Dst = DstBlend ? FMath::RoundToInt(*DstBlend) : 0;
	if (DstBlend && IsUnityAlphaReferencingBlendFactor(Dst))
	{
		return true;
	}
	return SrcBlend && IsUnityAlphaReferencingBlendFactor(Src) && Dst != 0;
}

namespace
{
/** The pre-table render-mode guess, now used only when the shader cannot be read. */
ElilToonBlendMode GuessUnitylilToonBlendMode(FUnityMaterialData& Material, const FString& ShaderFingerprint, FString& OutEvidence)
{
	ElilToonBlendMode ShaderMode = ElilToonBlendMode::Opaque;
	if (TryGuessBlendModeFromShaderFingerprint(ShaderFingerprint, ShaderMode))
	{
		OutEvidence = TEXT("the shader file or declared name");
		return ShaderMode;
	}
	if (const float* TransparentMode = Material.Floats.Find(TEXT("_TransparentMode")))
	{
		const ElilToonBlendMode Mode = ConvertUnityTransparentMode(*TransparentMode);
		if (Mode != ElilToonBlendMode::Opaque)
		{
			OutEvidence = TEXT("the saved _TransparentMode");
			return Mode;
		}
	}
	if (HasUnityCutoutRenderTag(Material))
	{
		OutEvidence = TEXT("the saved RenderType/Queue override tag");
		return ElilToonBlendMode::Cutout;
	}
	if (HasUnityTransparentRenderTag(Material))
	{
		OutEvidence = TEXT("the saved RenderType/Queue override tag");
		return ElilToonBlendMode::Transparent;
	}
	if (Material.CustomRenderQueue >= 3000)
	{
		OutEvidence = TEXT("the saved render queue");
		return ElilToonBlendMode::Transparent;
	}
	if (HasUnityRgbAlphaBlendState(Material))
	{
		OutEvidence = TEXT("the saved blend factors");
		return ElilToonBlendMode::Transparent;
	}
	if (Material.CustomRenderQueue >= 2450)
	{
		OutEvidence = TEXT("the saved render queue");
		return ElilToonBlendMode::Cutout;
	}
	if (HasUnityBaseColorTransparency(Material))
	{
		OutEvidence = TEXT("the saved _Color alpha");
		return ElilToonBlendMode::Transparent;
	}
	OutEvidence = TEXT("no render-mode evidence (opaque assumed)");
	return ElilToonBlendMode::Opaque;
}

const FUnitylilToonShader* GuessUnitylilToonTableShader(FUnityMaterialData& Material, FString& OutEvidence)
{
	const FString Fingerprint = GetUnityMaterialShaderFingerprint(Material);
	const FString Stem = FPaths::GetBaseFilename(Material.ShaderPath).ToLower();
	FString ModeEvidence;
	const ElilToonBlendMode Mode = GuessUnitylilToonBlendMode(Material, Fingerprint, ModeEvidence);
	const bool bOutlineOnly = Stem.EndsWith(TEXT("_oo")) || Fingerprint.Contains(TEXT("outlineonly"));
	const bool bOutline = bOutlineOnly || Stem.EndsWith(TEXT("_o")) || Fingerprint.Contains(TEXT("outline"));
	const bool bTwoPass = Fingerprint.Contains(TEXT("twotrans")) || Fingerprint.Contains(TEXT("twopass")) || Fingerprint.Contains(TEXT("_two"));
	const bool bOnePass = Fingerprint.Contains(TEXT("onetrans")) || Fingerprint.Contains(TEXT("onepass")) || Fingerprint.Contains(TEXT("_one"));
	const bool bLite = Fingerprint.Contains(TEXT("ltsl")) || Fingerprint.Contains(TEXT("lite"));
	const bool bTessellation = Fingerprint.Contains(TEXT("tess"));
	const bool bMulti = Fingerprint.Contains(TEXT("multi"));
	const bool bOverlay = Fingerprint.Contains(TEXT("overlay"));
	const bool bFurOnly = Fingerprint.Contains(TEXT("furonly"));

	FString File;
	if (Fingerprint.Contains(TEXT("fakeshadow")))
	{
		File = TEXT("lts_fakeshadow");
	}
	else if (bMulti)
	{
		File = Mode == ElilToonBlendMode::Fur || Mode == ElilToonBlendMode::FurCutout ? TEXT("ltsmulti_fur")
			: Mode == ElilToonBlendMode::Refraction || Mode == ElilToonBlendMode::RefractionBlur ? TEXT("ltsmulti_ref")
			: Mode == ElilToonBlendMode::Gem ? TEXT("ltsmulti_gem")
			: bOutline ? TEXT("ltsmulti_o") : TEXT("ltsmulti");
	}
	else if (Mode == ElilToonBlendMode::Gem)
	{
		File = TEXT("lts_gem");
	}
	else if (Mode == ElilToonBlendMode::RefractionBlur)
	{
		File = TEXT("lts_ref_blur");
	}
	else if (Mode == ElilToonBlendMode::Refraction)
	{
		File = TEXT("lts_ref");
	}
	else if (Mode == ElilToonBlendMode::Fur || Mode == ElilToonBlendMode::FurCutout)
	{
		File = bFurOnly ? TEXT("lts_furonly") : TEXT("lts_fur");
		File += Mode == ElilToonBlendMode::FurCutout ? TEXT("_cutout") : bTwoPass ? TEXT("_two") : TEXT("");
	}
	else
	{
		File = bLite ? TEXT("ltsl") : bTessellation ? TEXT("lts_tess") : TEXT("lts");
		if (bOverlay && !bTessellation)
		{
			File += bOnePass ? TEXT("_overlay_one") : TEXT("_overlay");
		}
		else
		{
			File += Mode == ElilToonBlendMode::Cutout ? TEXT("_cutout")
				: Mode == ElilToonBlendMode::Transparent ? (bTwoPass ? TEXT("_twotrans") : bOnePass ? TEXT("_onetrans") : TEXT("_trans"))
				: TEXT("");
			File += bOutlineOnly ? TEXT("_oo") : bOutline ? TEXT("_o") : TEXT("");
		}
	}
	const FUnitylilToonShader* Shader = FindUnitylilToonShaderByFileName(File + TEXT(".shader"));
	if (!Shader && (File.EndsWith(TEXT("_o")) || File.EndsWith(TEXT("_oo"))))
	{
		File.LeftChopInline(File.EndsWith(TEXT("_oo")) ? 3 : 2);
		Shader = FindUnitylilToonShaderByFileName(File + TEXT(".shader"));
	}
	if (!Shader)
	{
		Shader = FindUnitylilToonShaderByFileName(TEXT("lts.shader"));
	}
	OutEvidence = FString::Printf(TEXT("render mode from %s; outline, pass layout, Lite, Tessellation and Multi from the shader file or declared name '%s'"),
		*ModeEvidence, *Fingerprint.TrimStartAndEnd());
	return Shader;
}

bool IsUnityShaderPropertyFloatType(const EUnityShaderPropertyType Type)
{
	return Type == EUnityShaderPropertyType::Float || Type == EUnityShaderPropertyType::Range ||
		Type == EUnityShaderPropertyType::Int || Type == EUnityShaderPropertyType::Integer;
}

bool IsUnityShaderPropertyVectorType(const EUnityShaderPropertyType Type)
{
	return Type == EUnityShaderPropertyType::Color || Type == EUnityShaderPropertyType::Vector;
}

/**
 * Unity renders a declared property with its saved value, or the shader's default when none is
 * saved; a saved value the shader does not declare, or one saved under another type, does nothing
 * (measured by rendering in Unity 2022.3).
 */
void NormalizeUnitylilToonProperties(FUnityMaterialData& Material, FUnitylilToonMaterialShader& Shader)
{
	struct FDeclaration
	{
		TOptional<EUnityShaderPropertyType> Type;
		FLinearColor Default = FLinearColor::Transparent;
	};
	TMap<FString, FDeclaration> Declarations;
	if (Shader.TableShader)
	{
		for (const FUnitylilToonShaderProperty* Property : GetUnitylilToonShaderProperties(*Shader.TableShader))
		{
			FDeclaration& Declaration = Declarations.Add(Property->Name);
			Declaration.Type = Property->Type;
			Declaration.Default = FLinearColor(Property->Default[0], Property->Default[1], Property->Default[2], Property->Default[3]);
		}
	}
	else
	{
		// A bundled source: the Properties reader's defaults give each declaration its type.
		for (const FString& Name : Material.ShaderDeclaredProperties)
		{
			FDeclaration& Declaration = Declarations.Add(Name);
			if (const float* Value = Material.ShaderDefaultFloats.Find(Name))
			{
				Declaration.Type = EUnityShaderPropertyType::Float;
				Declaration.Default = FLinearColor(*Value, 0.0f, 0.0f, 0.0f);
			}
			else if (const FLinearColor* Color = Material.ShaderDefaultColors.Find(Name))
			{
				Declaration.Type = EUnityShaderPropertyType::Vector;
				Declaration.Default = *Color;
			}
			else if (Material.ShaderDefaultTextures.Contains(Name))
			{
				Declaration.Type = EUnityShaderPropertyType::Texture;
			}
		}
	}

	auto Accepts = [&Declarations](const FString& Name, TFunctionRef<bool(EUnityShaderPropertyType)> TypeMatches)
	{
		const FDeclaration* Declaration = Declarations.Find(Name);
		return Declaration && (!Declaration->Type.IsSet() || TypeMatches(Declaration->Type.GetValue()));
	};
	for (auto It = Material.Floats.CreateIterator(); It; ++It)
	{
		if (!Accepts(It.Key(), IsUnityShaderPropertyFloatType))
		{
			Shader.IgnoredProperties.AddUnique(It.Key());
			It.RemoveCurrent();
		}
	}
	for (auto It = Material.Colors.CreateIterator(); It; ++It)
	{
		if (!Accepts(It.Key(), IsUnityShaderPropertyVectorType))
		{
			Shader.IgnoredProperties.AddUnique(It.Key());
			It.RemoveCurrent();
		}
	}
	for (auto It = Material.Textures.CreateIterator(); It; ++It)
	{
		if (!Accepts(It.Key(), [](EUnityShaderPropertyType Type) { return Type == EUnityShaderPropertyType::Texture; }))
		{
			Shader.IgnoredProperties.AddUnique(It.Key());
			It.RemoveCurrent();
		}
	}
	for (const TPair<FString, FDeclaration>& Pair : Declarations)
	{
		if (!Pair.Value.Type.IsSet())
		{
			continue;
		}
		const EUnityShaderPropertyType Type = Pair.Value.Type.GetValue();
		if (IsUnityShaderPropertyFloatType(Type) && !Material.Floats.Contains(Pair.Key))
		{
			Material.Floats.Add(Pair.Key, Pair.Value.Default.R);
			Shader.DefaultedProperties.Add(Pair.Key);
		}
		else if (IsUnityShaderPropertyVectorType(Type) && !Material.Colors.Contains(Pair.Key))
		{
			Material.Colors.Add(Pair.Key, Pair.Value.Default);
			Shader.DefaultedProperties.Add(Pair.Key);
		}
	}
	Shader.IgnoredProperties.Sort();
}

void UseUnitylilToonTableShader(FUnitylilToonMaterialShader& Shader, const FUnitylilToonShader& Table)
{
	Shader.TableShader = &Table;
	Shader.DeclaredName = Table.DeclaredName;
	Shader.Queue = Table.Queue;
	Shader.RenderType = Table.RenderType;
	Shader.Passes = GetUnitylilToonShaderPassInfos(Table);
}

/**
 * lilStartup.MigrateMaterial, which lilToon 2.3.4's AssetPostprocessor runs on every imported
 * lilToon material: an older _lilToonVersion is raised to 45, and before 1.2.8 (21) a Multi
 * material with _UseOutline moves to the Multi Outline shader.
 */
void MigrateUnitylilToonMaterial(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& Material, FUnitylilToonMaterialShader& Shader)
{
	const float* SavedVersion = Material.Floats.Find(TEXT("_lilToonVersion"));
	if (!SavedVersion)
	{
		return;
	}
	const int32 CurrentVersion = GetUnitylilToonShaderTableVersionValue();
	const int32 Version = static_cast<int32>(*SavedVersion);
	if (Version > CurrentVersion)
	{
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("lilToonMaterialVersionNewer"),
			FString::Printf(TEXT("Material '%s' was saved by lilToon version value %d; it is converted with lilToon 2.3.4 (%d) declarations."),
				*Material.Name, Version, CurrentVersion),
			MaterialGuid(Material), MaterialPath(Material));
		return;
	}
	if (Version == CurrentVersion)
	{
		return;
	}
	Material.Floats.Add(TEXT("_lilToonVersion"), static_cast<float>(CurrentVersion));
	FString Change;
	if (Version < 21 && Shader.DeclaredName.Contains(TEXT("_lil/lilToonMulti"), ESearchCase::CaseSensitive))
	{
		const float* UseOutline = Material.Floats.Find(TEXT("_UseOutline"));
		const TCHAR* TargetName = UseOutline && *UseOutline != 0.0f ? TEXT("Hidden/lilToonMultiOutline") : TEXT("_lil/lilToonMulti");
		if (const FUnitylilToonShader* Target = FindUnitylilToonShaderByName(TargetName))
		{
			UseUnitylilToonTableShader(Shader, *Target);
			Change = FString::Printf(TEXT(" and moves it to '%s'"), TargetName);
		}
	}
	AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("lilToonMaterialMigrated"),
		FString::Printf(TEXT("Material '%s' was saved by lilToon version value %d; lilToon 2.3.4 migrates it on import (version %d)%s."),
			*Material.Name, Version, CurrentVersion, *Change),
		MaterialGuid(Material), MaterialPath(Material));
}

/**
 * lilMaterialUtils.SetupMultiMaterial, which lilToon 2.3.4's AssetPostprocessor runs on every
 * imported Multi material: the keywords that compile each feature, and the passes _AsOverlay
 * disables, follow the material's properties.
 */
void SetupUnitylilToonMultiMaterial(FUnityMaterialData& Material, const FString& ShaderName)
{
	const auto Float = [&Material](const TCHAR* Key) { return Material.Floats.FindRef(Key); };
	const auto IsOnFloat = [&Material](const TCHAR* Key) { const float* Value = Material.Floats.Find(Key); return Value && *Value != 0.0f; };
	const auto Vector = [&Material](const TCHAR* Key) { const FLinearColor* Value = Material.Colors.Find(Key); return Value ? TOptional<FLinearColor>(*Value) : TOptional<FLinearColor>(); };
	const auto IsOnVectorX = [&Vector](const TCHAR* Key) { const TOptional<FLinearColor> V = Vector(Key); return V.IsSet() && V->R != 0.0f; };
	const auto IsOnVectorZ = [&Vector](const TCHAR* Key) { const TOptional<FLinearColor> V = Vector(Key); return V.IsSet() && V->B != 0.0f; };
	const auto IsNot = [&Vector](const TCHAR* Key, const FLinearColor& Default) { const TOptional<FLinearColor> V = Vector(Key); return V.IsSet() && *V != Default; };
	const auto IsOnTexture = [&Material](const TCHAR* Key) { const FUnityTexEnvLite* TexEnv = Material.Textures.Find(Key); return TexEnv && TexEnv->Texture.IsValid(); };
	const FLinearColor DefaultHSVG(0.0f, 1.0f, 1.0f, 1.0f);
	const FLinearColor DefaultDecalAnim(1.0f, 1.0f, 1.0f, 30.0f);

	const int32 TransparentMode = Material.Floats.Contains(TEXT("_TransparentMode")) ? static_cast<int32>(Float(TEXT("_TransparentMode"))) : 0;
	const bool bUseEmission = IsOnFloat(TEXT("_UseEmission"));
	const bool bUseEmission2nd = IsOnFloat(TEXT("_UseEmission2nd"));
	const bool bUseMatCap = IsOnFloat(TEXT("_UseMatCap"));
	const bool bUseMatCap2nd = IsOnFloat(TEXT("_UseMatCap2nd"));
	const bool bUseRim = IsOnFloat(TEXT("_UseRim"));
	const bool bUseAudioLink = IsOnFloat(TEXT("_UseAudioLink"));
	const bool bUseMain2ndTex = IsOnFloat(TEXT("_UseMain2ndTex"));
	const bool bUseMain3rdTex = IsOnFloat(TEXT("_UseMain3rdTex"));
	const bool bUseParallax = IsOnFloat(TEXT("_UseParallax"));
	const bool bOutline = UnitylilToonShaderNames::IsOutline(ShaderName);
	const bool bRefraction = UnitylilToonShaderNames::IsRefraction(ShaderName);
	const bool bFur = UnitylilToonShaderNames::IsFur(ShaderName);
	const bool bGem = UnitylilToonShaderNames::IsGem(ShaderName);

	TSet<FString> Keywords = GetUnityEffectiveShaderKeywords(Material);
	const auto Set = [&Keywords](const TCHAR* Keyword, const bool bEnable)
	{
		if (bEnable)
		{
			Keywords.Add(Keyword);
		}
		else
		{
			Keywords.Remove(Keyword);
		}
	};
	Set(TEXT("UNITY_UI_ALPHACLIP"), TransparentMode == 1);
	Set(TEXT("UNITY_UI_CLIP_RECT"), TransparentMode == 2 || TransparentMode == 4);
	Set(TEXT("ETC1_EXTERNAL_ALPHA"), TransparentMode == 1 && Float(TEXT("_UseDither")) == 1.0f);
	if (bGem)
	{
		Set(TEXT("_REQUIRE_UV2"), false);
		Set(TEXT("AUTO_KEY_VALUE"), false);
		Set(TEXT("_FADING_ON"), false);
	}
	else
	{
		Set(TEXT("_REQUIRE_UV2"), IsOnFloat(TEXT("_UseShadow")));
		Set(TEXT("AUTO_KEY_VALUE"), IsOnFloat(TEXT("_UseRimShade")));
		Set(TEXT("_FADING_ON"), IsOnVectorZ(TEXT("_DistanceFade")));
	}
	Set(TEXT("_EMISSION"), bUseEmission);
	Set(TEXT("GEOM_TYPE_BRANCH"), bUseEmission2nd);
	Set(TEXT("_SUNDISK_SIMPLE"), (bUseEmission && IsOnTexture(TEXT("_EmissionBlendMask"))) || (bUseEmission2nd && IsOnTexture(TEXT("_Emission2ndBlendMask"))));
	Set(TEXT("_NORMALMAP"), IsOnFloat(TEXT("_UseBumpMap")));
	Set(TEXT("EFFECT_BUMP"), IsOnFloat(TEXT("_UseBump2ndMap")));
	Set(TEXT("SOURCE_GBUFFER"), IsOnFloat(TEXT("_UseAnisotropy")));
	Set(TEXT("_SMOOTHNESS_TEXTURE_ALBEDO_CHANNEL_A"), bUseMatCap);
	Set(TEXT("_SPECULARHIGHLIGHTS_OFF"), bUseMatCap2nd);
	Set(TEXT("GEOM_TYPE_MESH"), (bUseMatCap && IsOnFloat(TEXT("_MatCapCustomNormal"))) || (bUseMatCap2nd && IsOnFloat(TEXT("_MatCap2ndCustomNormal"))));
	Set(TEXT("_METALLICGLOSSMAP"), bUseRim);
	Set(TEXT("GEOM_TYPE_LEAF"), bUseRim && IsOnFloat(TEXT("_RimDirStrength")));
	Set(TEXT("_SPECGLOSSMAP"), IsOnFloat(TEXT("_UseGlitter")));
	Set(TEXT("_MAPPING_6_FRAMES_LAYOUT"), bUseAudioLink);
	Set(TEXT("_SUNDISK_HIGH_QUALITY"), bUseAudioLink && IsOnFloat(TEXT("_AudioLinkAsLocal")));
	Set(TEXT("GEOM_TYPE_BRANCH_DETAIL"), IsOnVectorX(TEXT("_DissolveParams")));
	if (bGem)
	{
		for (const TCHAR* Keyword : {TEXT("EFFECT_HUE_VARIATION"), TEXT("_COLORADDSUBDIFF_ON"), TEXT("_COLORCOLOR_ON"), TEXT("_SUNDISK_NONE"),
				 TEXT("GEOM_TYPE_FROND"), TEXT("_COLOROVERLAY_ON"), TEXT("ANTI_FLICKER"), TEXT("_PARALLAXMAP"), TEXT("PIXELSNAP_ON"), TEXT("_GLOSSYREFLECTIONS_OFF")})
		{
			Set(Keyword, false);
		}
	}
	else
	{
		Set(TEXT("EFFECT_HUE_VARIATION"), IsNot(TEXT("_MainTexHSVG"), DefaultHSVG) || IsOnFloat(TEXT("_MainGradationStrength")));
		Set(TEXT("_COLORADDSUBDIFF_ON"), bUseMain2ndTex);
		Set(TEXT("_COLORCOLOR_ON"), bUseMain3rdTex);
		Set(TEXT("_SUNDISK_NONE"), (bUseMain2ndTex && IsNot(TEXT("_Main2ndTexDecalAnimation"), DefaultDecalAnim)) || (bUseMain3rdTex && IsNot(TEXT("_Main3rdTexDecalAnimation"), DefaultDecalAnim)));
		Set(TEXT("GEOM_TYPE_FROND"), (bUseMain2ndTex && IsOnVectorX(TEXT("_Main2ndDissolveParams"))) || (bUseMain3rdTex && IsOnVectorX(TEXT("_Main3rdDissolveParams"))));
		Set(TEXT("_COLOROVERLAY_ON"), TransparentMode != 0 && IsOnFloat(TEXT("_AlphaMaskMode")));
		Set(TEXT("ANTI_FLICKER"), IsOnFloat(TEXT("_UseBacklight")));
		Set(TEXT("_PARALLAXMAP"), bUseParallax);
		Set(TEXT("PIXELSNAP_ON"), bUseParallax && IsOnFloat(TEXT("_UsePOM")));
		Set(TEXT("_GLOSSYREFLECTIONS_OFF"), IsOnFloat(TEXT("_UseReflection")));
	}
	Set(TEXT("_DETAIL_MULX2"), !(bRefraction || bFur || bGem) && bOutline && IsNot(TEXT("_OutlineTexHSVG"), DefaultHSVG));
	Set(TEXT("BILLBOARD_FACE_CAMERA_POS"), false);
	Material.ValidShaderKeywords = MoveTemp(Keywords);
	Material.bHasValidShaderKeywordsList = true;
	Material.InvalidShaderKeywords.Reset();

	const bool bOverlay = Float(TEXT("_AsOverlay")) != 0.0f;
	for (const TCHAR* LightMode : {TEXT("ShadowCaster"), TEXT("DepthOnly"), TEXT("DepthNormals"), TEXT("DepthForwardOnly"), TEXT("MotionVectors")})
	{
		const FString Token = NormalizeUnityShaderPassToken(LightMode);
		if (bOverlay)
		{
			Material.DisabledShaderPasses.Add(Token);
		}
		else
		{
			Material.DisabledShaderPasses.Remove(Token);
		}
	}
	Material.DisabledShaderPasses.Remove(NormalizeUnityShaderPassToken(TEXT("SRPDEFAULTUNLIT")));
}
}

void PrepareUnitylilToonMaterial(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& Material)
{
	if (Material.lilToonShader)
	{
		return;
	}
	TSharedRef<FUnitylilToonMaterialShader> Shader = MakeShared<FUnitylilToonMaterialShader>();
	if (const FUnitylilToonShader* Table = FindKnownUnitylilToonShader(Material))
	{
		Shader->Source = EUnitylilToonShaderSource::Table;
		UseUnitylilToonTableShader(*Shader, *Table);
		Shader->Evidence = FindUnitylilToonShaderByGuid(Material.ShaderGuid) == Table
			? FString::Printf(TEXT("lilToon 2.3.4 %s (GUID %s)"), Table->FileName, Table->Guid)
			: FString::Printf(TEXT("lilToon 2.3.4 %s (declared name '%s')"), Table->FileName, Table->DeclaredName);
	}
	else if (Material.ResolvedShaderlilToonSource.IsValid() && Material.bShaderDeclaredPropertiesKnown)
	{
		const FUnitylilToonParsedShader& Parsed = *Material.ResolvedShaderlilToonSource;
		Shader->Source = EUnitylilToonShaderSource::Source;
		Shader->DeclaredName = Parsed.DeclaredName;
		Shader->Queue = Parsed.Queue;
		Shader->RenderType = Parsed.RenderType;
		Shader->Passes = Parsed.Passes;
		Shader->Evidence = FString::Printf(TEXT("shader source %s"), *Material.ShaderPath);
	}
	else
	{
		FString Evidence;
		const FUnitylilToonShader* Guess = GuessUnitylilToonTableShader(Material, Evidence);
		Shader->Source = EUnitylilToonShaderSource::Guessed;
		if (Guess)
		{
			UseUnitylilToonTableShader(*Shader, *Guess);
		}
		const FString Reason = Material.ShaderResolution == EUnityShaderResolution::Unresolved
			? FString::Printf(TEXT("shader %s is not in the package or a search directory and is not a lilToon 2.3.4 shader"), Material.ShaderGuid.IsEmpty() ? TEXT("(none)") : *Material.ShaderGuid)
			: Material.ShaderPath.EndsWith(TEXT(".lilcontainer"), ESearchCase::IgnoreCase)
				? FString::Printf(TEXT("%s is a lilToon custom shader container, which lilToon's editor expands from templates the importer does not reproduce"), *Material.ShaderPath)
				: !Material.ResolvedShaderlilToonSourceError.IsEmpty()
					? FString::Printf(TEXT("%s could not be read as a lilToon shader: %s"), *Material.ShaderPath, *Material.ResolvedShaderlilToonSourceError)
					: FString::Printf(TEXT("%s does not declare lilToon passes"), *Material.ShaderPath);
		Shader->Evidence = FString::Printf(TEXT("guessed %s: %s"), Guess ? Guess->FileName : TEXT("(none)"), *Evidence);
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("lilToonShaderGuessed"),
			FString::Printf(TEXT("Material '%s': %s. It is rendered as lilToon 2.3.4 %s, %s."),
				*Material.Name, *Reason, Guess ? Guess->FileName : TEXT("(none)"), *Evidence),
			MaterialGuid(Material), MaterialPath(Material));
	}

	NormalizeUnitylilToonProperties(Material, *Shader);
	const FUnitylilToonShader* BeforeMigration = Shader->TableShader;
	MigrateUnitylilToonMaterial(Context, Material, *Shader);
	if (Shader->TableShader != BeforeMigration)
	{
		NormalizeUnitylilToonProperties(Material, *Shader);
	}
	if (UnitylilToonShaderNames::IsMulti(Shader->DeclaredName))
	{
		SetupUnitylilToonMultiMaterial(Material, Shader->DeclaredName);
	}
	Shader->Variant = DescribeUnitylilToonVariant(Shader->Passes, Material.DisabledShaderPasses);
	Material.ResolvedShaderDefaultRenderQueue = Shader->Queue;
	Material.lilToonShader = Shader;

	if (!Shader->IgnoredProperties.IsEmpty())
	{
		TArray<FString> Names = Shader->IgnoredProperties;
		const int32 Count = Names.Num();
		if (Count > 24)
		{
			Names.SetNum(24);
			Names.Add(TEXT("..."));
		}
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Info, TEXT("lilToonUndeclaredPropertiesIgnored"),
			FString::Printf(TEXT("Material '%s': %d saved properties are not declared by %s and do nothing, as in Unity: %s"),
				*Material.Name, Count, *Shader->DeclaredName, *FString::Join(Names, TEXT(", "))),
			MaterialGuid(Material), MaterialPath(Material));
	}
	const FUnitylilToonVariant& Variant = Shader->Variant;
	if (!Variant.bSurface && Variant.bOutline && !Variant.bFurPasses)
	{
		AddDiagnostic(Context, ElilToonUnityPackageDiagnosticSeverity::Warning, TEXT("lilToonVariantUnsupported"),
			FString::Printf(TEXT("Material '%s': %s draws only the outline; the UE material also draws the surface."), *Material.Name, *Shader->DeclaredName),
			MaterialGuid(Material), MaterialPath(Material));
	}
}

ElilToonBlendMode ResolveUnitylilToonBlendMode(const FUnityMaterialData& Material)
{
	const FUnitylilToonVariant& Variant = GetUnitylilToonVariant(Material);
	int32 Render = Variant.Render;
	if (Variant.bMulti)
	{
		// lil_replace_keywords.hlsl: Multi takes LIL_RENDER from its keywords.
		Render = HasUnityShaderKeyword(Material, TEXT("UNITY_UI_CLIP_RECT")) || Variant.bRefraction ? 2
			: HasUnityShaderKeyword(Material, TEXT("UNITY_UI_ALPHACLIP")) || Variant.bFur ? 1
			: 0;
	}
	if (Variant.bGem)
	{
		return ElilToonBlendMode::Gem;
	}
	if (Variant.bRefraction)
	{
		return Variant.bRefractionBlur ? ElilToonBlendMode::RefractionBlur : ElilToonBlendMode::Refraction;
	}
	if (Variant.bFur)
	{
		return Render == 1 ? ElilToonBlendMode::FurCutout : ElilToonBlendMode::Fur;
	}
	return Render == 1 ? ElilToonBlendMode::Cutout : Render == 2 ? ElilToonBlendMode::Transparent : ElilToonBlendMode::Opaque;
}

ElilToonTransparentPassMode ResolveUnitylilToonTransparentPassMode(const FUnityMaterialData& Material, const ElilToonBlendMode BlendMode)
{
	const FUnitylilToonVariant& Variant = GetUnitylilToonVariant(Material);
	if (Variant.bTransparentPre || Variant.bFurPre)
	{
		return ElilToonTransparentPassMode::TwoPass;
	}
	if (BlendMode == ElilToonBlendMode::Transparent && Variant.bSurface && !Variant.bForwardAdd)
	{
		return ElilToonTransparentPassMode::OnePass;
	}
	return ElilToonTransparentPassMode::Normal;
}

UTexture2D* LoadBundledOfficialFurNoise(
	FlilToonUnityPackageImportContext& Context,
	const FUnityMaterialData& Material)
{
	static constexpr const TCHAR* BundledFurNoiseObjectPath =
		TEXT("/lilToonUE/Textures/lil_noise_fur_2.lil_noise_fur_2");
	if (UTexture2D* Texture = LoadObject<UTexture2D>(nullptr, BundledFurNoiseObjectPath))
	{
		return Texture;
	}

	AddDiagnostic(
		Context,
		ElilToonUnityPackageDiagnosticSeverity::Critical,
		TEXT("BundledOfficialFurNoiseUnavailable"),
		FString::Printf(
			TEXT("The bundled lilToon 2.3.4 Fur noise texture could not be loaded from %s."),
			BundledFurNoiseObjectPath),
		MaterialGuid(Material),
		MaterialPath(Material));
	return nullptr;
}

UTexture2D* ResolveFurNoiseMask(
	FlilToonUnityPackageImportContext& Context,
	FUnityMaterialData& Material)
{
	static constexpr const TCHAR* Key = TEXT("_FurNoiseMask");
	static constexpr const TCHAR* OfficialFurNoiseGuid = TEXT("8a7dbcb2f4a32ec4297486403aee5f74");
	if (const FUnityTexEnvLite* TexEnv = Material.Textures.Find(Key))
	{
		Material.UsedProperties.Add(Key);
		if (TexEnv->Texture.IsValid())
		{
			if (UTexture2D* Texture = FindImportedTextureByGuid(Context, TexEnv->Texture.Guid))
			{
				return Texture;
			}
			if (!TexEnv->Texture.Guid.Equals(OfficialFurNoiseGuid, ESearchCase::IgnoreCase))
			{
				return ResolveTexture(Context, Material, Key);
			}
			return LoadBundledOfficialFurNoise(Context, Material);
		}
	}

	// An empty slot samples lts_fur's declared "white" default, as an unbound mask does.
	return nullptr;
}

void TranslateSourceShaderContract(FUnityMaterialData& UnityMaterial, FlilToonMaterialDefinition& Params)
{
	const FUnitylilToonVariant& Variant = GetUnitylilToonVariant(UnityMaterial);
	if (Variant.bFakeShadow)
	{
		Params.RenderState.MaterialRole = ElilToonMaterialRole::FakeShadowOnly;
	}
	else if (!Variant.bSurface && Variant.bFurPasses)
	{
		Params.RenderState.MaterialRole = ElilToonMaterialRole::FurOnly;
	}
	else
	{
		Params.RenderState.MaterialRole = ElilToonMaterialRole::Surface;
	}
	Params.Import.GemShaderVariant = Variant.bGem && Variant.bMulti
		? ElilToonGemShaderVariant::Multi : ElilToonGemShaderVariant::Full;
	Params.Import.ShaderProfile = Variant.bLite
		? ElilToonShaderProfile::Lite
		: ElilToonShaderProfile::Full;
	Params.Tessellation.bEnabled =
		Params.RenderState.MaterialRole == ElilToonMaterialRole::Surface &&
		Variant.bTessellation;
	Params.Tessellation.TessEdge = ResolveFloat(
		UnityMaterial,
		TEXT("_TessEdge"),
		Params.Tessellation.TessEdge);
	Params.Tessellation.TessStrength = ResolveFloat(
		UnityMaterial,
		TEXT("_TessStrength"),
		Params.Tessellation.TessStrength);
	Params.Tessellation.TessShrink = ResolveFloat(
		UnityMaterial,
		TEXT("_TessShrink"),
		Params.Tessellation.TessShrink);
	Params.Tessellation.TessFactorMax = ResolveFloat(
		UnityMaterial,
		TEXT("_TessFactorMax"),
		Params.Tessellation.TessFactorMax);
}

namespace
{
struct FShaderLabLiteral
{
	const TCHAR* Name;
	float Value;
};

const FShaderLabLiteral NoLiterals[] = {{TEXT(""), 0}};
const FShaderLabLiteral CullLiterals[] = {{TEXT("Off"), 0}, {TEXT("Front"), 1}, {TEXT("Back"), 2}};
const FShaderLabLiteral SwitchLiterals[] = {{TEXT("Off"), 0}, {TEXT("On"), 1}, {TEXT("False"), 0}, {TEXT("True"), 1}};
const FShaderLabLiteral CompareLiterals[] = {
	{TEXT("Disabled"), 0}, {TEXT("Never"), 1}, {TEXT("Less"), 2}, {TEXT("Equal"), 3}, {TEXT("LEqual"), 4},
	{TEXT("Greater"), 5}, {TEXT("NotEqual"), 6}, {TEXT("GEqual"), 7}, {TEXT("Always"), 8}};
const FShaderLabLiteral BlendFactorLiterals[] = {
	{TEXT("Zero"), 0}, {TEXT("One"), 1}, {TEXT("DstColor"), 2}, {TEXT("SrcColor"), 3}, {TEXT("OneMinusDstColor"), 4},
	{TEXT("SrcAlpha"), 5}, {TEXT("OneMinusSrcColor"), 6}, {TEXT("DstAlpha"), 7}, {TEXT("OneMinusDstAlpha"), 8},
	{TEXT("SrcAlphaSaturate"), 9}, {TEXT("OneMinusSrcAlpha"), 10}};
const FShaderLabLiteral BlendOpLiterals[] = {{TEXT("Add"), 0}, {TEXT("Sub"), 1}, {TEXT("RevSub"), 2}, {TEXT("Min"), 3}, {TEXT("Max"), 4}};
const FShaderLabLiteral StencilOpLiterals[] = {
	{TEXT("Keep"), 0}, {TEXT("Zero"), 1}, {TEXT("Replace"), 2}, {TEXT("IncrSat"), 3}, {TEXT("DecrSat"), 4},
	{TEXT("Invert"), 5}, {TEXT("IncrWrap"), 6}, {TEXT("DecrWrap"), 7}};

/** A render-state token: "[_Property]" reads the material (saved or shader default); a literal is ShaderLab's value. */
template <int32 N>
TOptional<float> ResolvePassToken(FUnityMaterialData& Material, FString Token, const FShaderLabLiteral (&Literals)[N])
{
	Token.TrimStartAndEndInline();
	if (Token.IsEmpty())
	{
		return TOptional<float>();
	}
	if (Token.StartsWith(TEXT("[")) && Token.EndsWith(TEXT("]")))
	{
		const FString Key = Token.Mid(1, Token.Len() - 2).TrimStartAndEnd();
		if (const float* Value = Material.Floats.Find(Key))
		{
			Material.UsedProperties.Add(Key);
			return *Value;
		}
		return TOptional<float>();
	}
	for (const FShaderLabLiteral& Literal : Literals)
	{
		if (Literal.Name[0] != TEXT('\0') && Token.Equals(Literal.Name, ESearchCase::IgnoreCase))
		{
			return Literal.Value;
		}
	}
	float Number = 0.0f;
	if (LexTryParseString(Number, *Token))
	{
		return Number;
	}
	return TOptional<float>();
}

TArray<FString> SplitPassArguments(const FString& Text)
{
	TArray<FString> Groups;
	Text.ParseIntoArray(Groups, TEXT(","), true);
	for (FString& Group : Groups)
	{
		Group.TrimStartAndEndInline();
	}
	return Groups;
}

struct FPassStateTargets
{
	ElilToonCullMode* Cull;
	bool* bZClip;
	bool* bZWrite;
	ElilToonZTest* ZTest;
	int32* ColorMask;
	float* OffsetFactor;
	float* OffsetUnits;
	ElilToonRenderBlendOperation* BlendOp;
	ElilToonRenderBlendOperation* BlendOpAlpha;
	ElilToonRenderBlendFactor* SrcBlend;
	ElilToonRenderBlendFactor* DstBlend;
	ElilToonRenderBlendFactor* SrcBlendAlpha;
	ElilToonRenderBlendFactor* DstBlendAlpha;
	bool* bAlphaToMask;
	int32* StencilRef;
	int32* StencilReadMask;
	int32* StencilWriteMask;
	ElilToonStencilCompare* StencilComp;
	ElilToonStencilOperation* StencilPass;
	ElilToonStencilOperation* StencilFail;
	ElilToonStencilOperation* StencilZFail;
};

/** ShaderLab ColorMask: 0, or letters R, G, B, A (Unity ColorWriteMask bits R=8, G=4, B=2, A=1). */
TOptional<float> ParseColorMaskLiteral(const FString& Token)
{
	if (Token == TEXT("0"))
	{
		return 0.0f;
	}
	int32 Bits = 0;
	for (const TCHAR C : Token.ToUpper())
	{
		switch (C)
		{
		case TEXT('R'): Bits |= 8; break;
		case TEXT('G'): Bits |= 4; break;
		case TEXT('B'): Bits |= 2; break;
		case TEXT('A'): Bits |= 1; break;
		default: return TOptional<float>();
		}
	}
	return static_cast<float>(Bits);
}

void ApplyPassState(FUnityMaterialData& Material, const FUnitylilToonShaderPass& Pass, const FPassStateTargets& T)
{
	if (const TOptional<float> Value = ResolvePassToken(Material, Pass.Cull, CullLiterals))
	{
		*T.Cull = ConvertUnityCullMode(*Value);
	}
	if (const TOptional<float> Value = ResolvePassToken(Material, Pass.ZClip, SwitchLiterals))
	{
		*T.bZClip = *Value > 0.5f;
	}
	if (const TOptional<float> Value = ResolvePassToken(Material, Pass.ZWrite, SwitchLiterals))
	{
		*T.bZWrite = *Value > 0.5f;
	}
	if (const TOptional<float> Value = ResolvePassToken(Material, Pass.ZTest, CompareLiterals))
	{
		ElilToonZTest ZTest = ElilToonZTest::LessEqual;
		if (::lilToon::UnityRenderState::TryConvertZTest(*Value, ZTest))
		{
			*T.ZTest = ZTest;
		}
	}
	const FString ColorMask = FString(Pass.ColorMask).TrimStartAndEnd();
	if (!ColorMask.IsEmpty())
	{
		const TOptional<float> Value = ColorMask.StartsWith(TEXT("["))
			? ResolvePassToken(Material, ColorMask, NoLiterals)
			: ParseColorMaskLiteral(ColorMask);
		if (Value)
		{
			*T.ColorMask = ::lilToon::UnityRenderState::ConvertColorMask(*Value);
		}
	}
	const TArray<FString> Offset = SplitPassArguments(Pass.Offset);
	if (Offset.Num() == 2)
	{
		if (const TOptional<float> Value = ResolvePassToken(Material, Offset[0], NoLiterals)) { *T.OffsetFactor = *Value; }
		if (const TOptional<float> Value = ResolvePassToken(Material, Offset[1], NoLiterals)) { *T.OffsetUnits = *Value; }
	}
	// "BlendOp Color[, Alpha]" and "Blend Src Dst[, SrcAlpha DstAlpha]": a single group applies to both.
	const TArray<FString> BlendOps = SplitPassArguments(Pass.BlendOp);
	if (BlendOps.Num() >= 1)
	{
		const TOptional<float> Color = ResolvePassToken(Material, BlendOps[0], BlendOpLiterals);
		const TOptional<float> Alpha = BlendOps.Num() >= 2 ? ResolvePassToken(Material, BlendOps[1], BlendOpLiterals) : Color;
		if (Color) { *T.BlendOp = ConvertRenderBlendOperation(*Color); }
		if (Alpha) { *T.BlendOpAlpha = ConvertRenderBlendOperation(*Alpha); }
	}
	const FString Blend = FString(Pass.Blend).TrimStartAndEnd();
	if (Blend.Equals(TEXT("Off"), ESearchCase::IgnoreCase))
	{
		*T.SrcBlend = ElilToonRenderBlendFactor::One;
		*T.SrcBlendAlpha = ElilToonRenderBlendFactor::One;
		*T.DstBlend = ElilToonRenderBlendFactor::Zero;
		*T.DstBlendAlpha = ElilToonRenderBlendFactor::Zero;
	}
	else if (!Blend.IsEmpty())
	{
		const TArray<FString> Groups = SplitPassArguments(Blend);
		TArray<FString> ColorFactors;
		TArray<FString> AlphaFactors;
		if (Groups.Num() >= 1)
		{
			Groups[0].ParseIntoArrayWS(ColorFactors);
		}
		if (Groups.Num() >= 2)
		{
			Groups[1].ParseIntoArrayWS(AlphaFactors);
		}
		else
		{
			AlphaFactors = ColorFactors;
		}
		if (ColorFactors.Num() == 2)
		{
			if (const TOptional<float> Value = ResolvePassToken(Material, ColorFactors[0], BlendFactorLiterals)) { *T.SrcBlend = ConvertRenderBlendFactor(*Value); }
			if (const TOptional<float> Value = ResolvePassToken(Material, ColorFactors[1], BlendFactorLiterals)) { *T.DstBlend = ConvertRenderBlendFactor(*Value); }
		}
		if (AlphaFactors.Num() == 2)
		{
			if (const TOptional<float> Value = ResolvePassToken(Material, AlphaFactors[0], BlendFactorLiterals)) { *T.SrcBlendAlpha = ConvertRenderBlendFactor(*Value); }
			if (const TOptional<float> Value = ResolvePassToken(Material, AlphaFactors[1], BlendFactorLiterals)) { *T.DstBlendAlpha = ConvertRenderBlendFactor(*Value); }
		}
	}
	if (const TOptional<float> Value = ResolvePassToken(Material, Pass.AlphaToMask, SwitchLiterals))
	{
		*T.bAlphaToMask = *Value > 0.5f;
	}
	if (const TOptional<float> Value = ResolvePassToken(Material, Pass.Stencil.Ref, NoLiterals)) { *T.StencilRef = FMath::Clamp(FMath::RoundToInt(*Value), 0, 255); }
	if (const TOptional<float> Value = ResolvePassToken(Material, Pass.Stencil.ReadMask, NoLiterals)) { *T.StencilReadMask = FMath::Clamp(FMath::RoundToInt(*Value), 0, 255); }
	if (const TOptional<float> Value = ResolvePassToken(Material, Pass.Stencil.WriteMask, NoLiterals)) { *T.StencilWriteMask = FMath::Clamp(FMath::RoundToInt(*Value), 0, 255); }
	if (const TOptional<float> Value = ResolvePassToken(Material, Pass.Stencil.Comp, CompareLiterals)) { *T.StencilComp = ConvertStencilCompare(*Value); }
	if (const TOptional<float> Value = ResolvePassToken(Material, Pass.Stencil.Pass, StencilOpLiterals)) { *T.StencilPass = ConvertStencilOperation(*Value); }
	if (const TOptional<float> Value = ResolvePassToken(Material, Pass.Stencil.Fail, StencilOpLiterals)) { *T.StencilFail = ConvertStencilOperation(*Value); }
	if (const TOptional<float> Value = ResolvePassToken(Material, Pass.Stencil.ZFail, StencilOpLiterals)) { *T.StencilZFail = ConvertStencilOperation(*Value); }
}
}

void ApplyUnitylilToonPassRenderStates(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& Material, FlilToonMaterialDefinition& Params)
{
	const FUnitylilToonMaterialShader* Shader = Material.lilToonShader.Get();
	if (!Shader || !Shader->TableShader)
	{
		return;
	}
	FlilToonRenderStateMaterialParameters& R = Params.RenderState;
	FlilToonOutlineMaterialParameters& O = Params.Outline;
	FlilToonFurMaterialParameters& F = Params.Fur;
	const FPassStateTargets Surface{&R.CullMode, &R.bZClip, &R.bZWrite, &R.ZTest, &R.ColorMask, &R.OffsetFactor, &R.OffsetUnits,
		&R.BlendOp, &R.BlendOpAlpha, &R.SrcBlend, &R.DstBlend, &R.SrcBlendAlpha, &R.DstBlendAlpha, &R.bAlphaToMask,
		&R.StencilRef, &R.StencilReadMask, &R.StencilWriteMask, &R.StencilComp, &R.StencilPass, &R.StencilFail, &R.StencilZFail};
	const FPassStateTargets Back{&R.PreCullMode, &R.bPreZClip, &R.bPreZWrite, &R.PreZTest, &R.PreColorMask, &R.PreOffsetFactor, &R.PreOffsetUnits,
		&R.PreBlendOp, &R.PreBlendOpAlpha, &R.PreSrcBlend, &R.PreDstBlend, &R.PreSrcBlendAlpha, &R.PreDstBlendAlpha, &R.bPreAlphaToMask,
		&R.PreStencilRef, &R.PreStencilReadMask, &R.PreStencilWriteMask, &R.PreStencilComp, &R.PreStencilPass, &R.PreStencilFail, &R.PreStencilZFail};
	const FPassStateTargets Outline{&O.OutlineCullMode, &O.bOutlineZClip, &O.bOutlineZWrite, &O.OutlineZTest, &O.OutlineColorMask, &O.OutlineOffsetFactor, &O.OutlineOffsetUnits,
		&O.OutlineBlendOp, &O.OutlineBlendOpAlpha, &O.OutlineSrcBlend, &O.OutlineDstBlend, &O.OutlineSrcBlendAlpha, &O.OutlineDstBlendAlpha, &O.bOutlineAlphaToMask,
		&O.OutlineStencilRef, &O.OutlineStencilReadMask, &O.OutlineStencilWriteMask, &O.OutlineStencilComp, &O.OutlineStencilPass, &O.OutlineStencilFail, &O.OutlineStencilZFail};
	const FPassStateTargets Fur{&F.FurCullMode, &F.bFurZClip, &F.bFurZWrite, &F.FurZTest, &F.FurColorMask, &F.FurOffsetFactor, &F.FurOffsetUnits,
		&F.FurBlendOp, &F.FurBlendOpAlpha, &F.FurSrcBlend, &F.FurDstBlend, &F.FurSrcBlendAlpha, &F.FurDstBlendAlpha, &F.bFurAlphaToMask,
		&F.FurStencilRef, &F.FurStencilReadMask, &F.FurStencilWriteMask, &F.FurStencilComp, &F.FurStencilPass, &F.FurStencilFail, &F.FurStencilZFail};
	for (const FUnitylilToonShaderPass& Pass : GetUnitylilToonShaderPasses(*Shader->TableShader))
	{
		const FString Name = Pass.Name;
		if (Name == TEXT("FORWARD") && (Pass.Defines & UnitylilToonDefine::FAKESHADOW) == 0)
		{
			ApplyPassState(Material, Pass, Surface);
		}
		else if (Name == TEXT("FORWARD_OUTLINE"))
		{
			ApplyPassState(Material, Pass, Outline);
		}
		else if (Name == TEXT("FORWARD_BACK"))
		{
			ApplyPassState(Material, Pass, Back);
		}
		else if (Name == TEXT("FORWARD_FUR"))
		{
			ApplyPassState(Material, Pass, Fur);
		}
	}
}

void ApplyUnityMultiKeywords(const FUnityMaterialData& Material, FlilToonMaterialDefinition& Params)
{
	const FUnitylilToonVariant& Variant = GetUnitylilToonVariant(Material);
	if (!Variant.bMulti)
	{
		return;
	}
	// lil_replace_keywords.hlsl: a Multi variant compiles a feature only with its keyword. The
	// keywords are the ones lilToon sets from the material's properties on import.
	const auto Has = [&Material](const TCHAR* Keyword) { return HasUnityShaderKeyword(Material, Keyword); };
	const FLinearColor DefaultHSVG(0.0f, 1.0f, 1.0f, 1.0f);
	const FLinearColor DefaultDecalAnim(1.0f, 1.0f, 1.0f, 30.0f);
	if (!Has(TEXT("EFFECT_HUE_VARIATION")))
	{
		Params.Main.MainTexHSVG = DefaultHSVG;
		Params.Main.MainGradationStrength = 0.0f;
	}
	Params.Main.bUseMain2ndTex &= Has(TEXT("_COLORADDSUBDIFF_ON"));
	Params.Main.bUseMain3rdTex &= Has(TEXT("_COLORCOLOR_ON"));
	if (!Has(TEXT("_SUNDISK_NONE")))
	{
		Params.Main.Main2ndTexDecalAnimation = DefaultDecalAnim;
		Params.Main.Main3rdTexDecalAnimation = DefaultDecalAnim;
	}
	if (!Has(TEXT("GEOM_TYPE_FROND")))
	{
		Params.Main.Main2ndDissolveMode = ElilToonDissolveMode::None;
		Params.Main.Main3rdDissolveMode = ElilToonDissolveMode::None;
	}
	if (!Has(TEXT("_COLOROVERLAY_ON")))
	{
		Params.Main.AlphaMaskMode = ElilToonLayerAlphaMode::None;
	}
	Params.Main.bUseDither &= Has(TEXT("ETC1_EXTERNAL_ALPHA"));
	Params.Lighting.bUseShadow &= Has(TEXT("_REQUIRE_UV2"));
	Params.Lighting.bUseRimShade &= Has(TEXT("AUTO_KEY_VALUE"));
	Params.Lighting.bUseBacklight &= Has(TEXT("ANTI_FLICKER"));
	if (!Has(TEXT("_FADING_ON")))
	{
		Params.Lighting.DistanceFade.B = 0.0f;
	}
	Params.Emission.bUseEmission &= Has(TEXT("_EMISSION"));
	Params.Emission.bUseEmission2nd &= Has(TEXT("GEOM_TYPE_BRANCH"));
	if (!Has(TEXT("_SUNDISK_SIMPLE")))
	{
		Params.Emission.EmissionBlendMask = nullptr;
		Params.Emission.Emission2ndBlendMask = nullptr;
	}
	Params.Normal.bUseBumpMap &= Has(TEXT("_NORMALMAP"));
	Params.Normal.bUseBump2ndMap &= Has(TEXT("EFFECT_BUMP"));
	Params.Normal.bUseParallax &= Has(TEXT("_PARALLAXMAP"));
	Params.Normal.bUsePOM &= Has(TEXT("PIXELSNAP_ON"));
	Params.Reflection.bUseAnisotropy &= Has(TEXT("SOURCE_GBUFFER"));
	Params.Reflection.bUseReflection &= Has(TEXT("_GLOSSYREFLECTIONS_OFF"));
	Params.MatCap.bUseMatCap &= Has(TEXT("_SMOOTHNESS_TEXTURE_ALBEDO_CHANNEL_A"));
	Params.MatCap.bUseMatCap2nd &= Has(TEXT("_SPECULARHIGHLIGHTS_OFF"));
	if (!Has(TEXT("GEOM_TYPE_MESH")))
	{
		Params.MatCap.bMatCapCustomNormal = false;
		Params.MatCap.bMatCap2ndCustomNormal = false;
	}
	Params.Rim.bUseRim &= Has(TEXT("_METALLICGLOSSMAP"));
	if (!Has(TEXT("GEOM_TYPE_LEAF")))
	{
		Params.Rim.RimDirStrength = 0.0f;
	}
	Params.Glitter.bUseGlitter &= Has(TEXT("_SPECGLOSSMAP"));
	Params.AudioLink.bUseAudioLink &= Has(TEXT("_MAPPING_6_FRAMES_LAYOUT"));
	Params.AudioLink.bAudioLinkAsLocal &= Has(TEXT("_SUNDISK_HIGH_QUALITY"));
	if (!Has(TEXT("GEOM_TYPE_BRANCH_DETAIL")))
	{
		Params.Dissolve.DissolveMode = ElilToonDissolveMode::None;
	}
	if (!Has(TEXT("_DETAIL_MULX2")))
	{
		Params.Outline.OutlineTexHSVG = DefaultHSVG;
	}
}

}
