
#include "UnityToLilToonMaterialTranslator.h"

#include "UnityExternalReferences.h"
#include "UnitylilToonShaders.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackageImportContext.h"
#include "UnityTextureAssetImporter.h"
#include "UnityYamlPrimitives.h"

#include "Engine/Texture2D.h"
#include "Engine/TextureCube.h"
#include "lilToonCompiledMaterial.h"
#include "lilToonMaterialDefinition.h"
#include "lilToonUnityPackageImportData.h"
#include "lilToonUnityRenderState.h"
#include "UObject/UObjectGlobals.h"

#include <initializer_list>

#include "UnityToLilToonMaterialTranslatorInternal.h"

namespace UE::lilToon::UnityMaterial::Private
{
bool HasUnityMaterialTextureRefNoMark(const FUnityMaterialData& Material, const FString& Key)
{
	if (const FUnityTexEnvLite* TexEnv = Material.Textures.Find(Key))
	{
		return TexEnv->Texture.IsValid();
	}
	return false;
}

UTexture2D* FindImportedTextureByGuid(const FlilToonUnityPackageImportContext& Context, const FString& Guid)
{
	if (UTexture2D* const* Texture = Context.TexturesByGuid.Find(Guid))
	{
		return *Texture;
	}
	if (UObject* const* ImportedAsset = Context.ImportedAssetsByGuid.Find(Guid))
	{
		return Cast<UTexture2D>(*ImportedAsset);
	}
	return nullptr;
}

/** The texture Unity samples for the property while its texture is missing: the default the shader declares. */
EUnityExternalTextureDefault GetDeclaredTextureDefault(const FUnityMaterialData& Material, const FString& Key)
{
	const FUnitylilToonShader* Shader = Material.lilToonShader ? Material.lilToonShader->TableShader : nullptr;
	if (!Shader)
	{
		return EUnityExternalTextureDefault::White;
	}
	for (const FUnitylilToonShaderProperty* Property : GetUnitylilToonShaderProperties(*Shader))
	{
		if (Property->TextureDefault && Key.Equals(Property->Name, ESearchCase::CaseSensitive))
		{
			const FString Default = Property->TextureDefault;
			return Default == TEXT("bump") ? EUnityExternalTextureDefault::Bump
				: Default == TEXT("black") ? EUnityExternalTextureDefault::Black
				: Default == TEXT("gray") ? EUnityExternalTextureDefault::Gray
				: EUnityExternalTextureDefault::White;
		}
	}
	return EUnityExternalTextureDefault::White;
}

UTexture2D* ResolveTexture(const FlilToonUnityPackageImportContext& Context, const FUnityMaterialData& Material, const FString& Key)
{
	if (const FUnityTexEnvLite* TexEnv = Material.Textures.Find(Key))
	{
		if (UTexture2D* Texture = FindImportedTextureByGuid(Context, TexEnv->Texture.Guid))
		{
			return Texture;
		}
		if (TexEnv->Texture.IsValid())
		{
			if (UTexture2D* ExternalTexture = ResolveExternalUnityTexture(
				Context, TexEnv->Texture, GetDeclaredTextureDefault(Material, Key), Material.Name + TEXT(".") + Key))
			{
				return ExternalTexture;
			}
			Context.Report->MissingDependencies.AddUnique(FString::Printf(TEXT("%s -> %s"), *Key, *TexEnv->Texture.Guid));
			// Report each material property once, even when fallback chains read it again.
			const FString Dependency = FString::Printf(
				TEXT("Material %s: %s -> %s:%lld"),
				*Material.Name,
				*Key,
				*TexEnv->Texture.Guid,
				TexEnv->Texture.FileId);
			const int32 PreviousCount = Context.Report->MissingDependencies.Num();
			Context.Report->MissingDependencies.AddUnique(Dependency);
			if (Context.Report->MissingDependencies.Num() != PreviousCount)
			{
				AddDiagnostic(
					const_cast<FlilToonUnityPackageImportContext&>(Context),
					ElilToonUnityPackageDiagnosticSeverity::Warning,
					TEXT("MaterialTextureUnresolved"),
					FString::Printf(
						TEXT("%s: %s references texture guid %s (fileID %lld), which is not in the package or could not be imported; the texture is left empty."),
						*Material.Name,
						*Key,
						*TexEnv->Texture.Guid,
						TexEnv->Texture.FileId),
					Material.Source ? Material.Source->UnityGuid : FString(),
					Material.Source ? Material.Source->UnityPath : FString());
			}
		}
	}
	return nullptr;
}

FLinearColor ResolveST(const FUnityMaterialData& Material, const FString& Key)
{
	if (const FUnityTexEnvLite* TexEnv = Material.Textures.Find(Key))
	{
		return ToST(TexEnv->Scale, TexEnv->Offset);
	}
	return FLinearColor(1.0f, 1.0f, 0.0f, 0.0f);
}

float ResolveFloat(FUnityMaterialData& Material, const FString& Key, float DefaultValue)
{
	if (const float* Value = Material.Floats.Find(Key))
	{
		Material.UsedProperties.Add(Key);
		return *Value;
	}
	return DefaultValue;
}

FLinearColor ResolveColor(FUnityMaterialData& Material, const FString& Key, const FLinearColor& DefaultValue)
{
	if (const FLinearColor* Value = Material.Colors.Find(Key))
	{
		Material.UsedProperties.Add(Key);
		return *Value;
	}
	return DefaultValue;
}

FLinearColor ResolveMaterialColor(FUnityMaterialData& Material, const FString& Key, const FLinearColor& DefaultValue)
{
	if (const FLinearColor* Value = Material.Colors.Find(Key))
	{
		Material.UsedProperties.Add(Key);
		return *Value;
	}
	return DefaultValue;
}

UTexture2D* ResolveTextureAndMark(const FlilToonUnityPackageImportContext& Context, FUnityMaterialData& Material, const FString& Key)
{
	if (Material.Textures.Contains(Key))
	{
		Material.UsedProperties.Add(Key);
		return ResolveTexture(Context, Material, Key);
	}
	return nullptr;
}

UTextureCube* ResolveTextureCubeAndMark(
	const FlilToonUnityPackageImportContext& Context,
	FUnityMaterialData& Material,
	const FString& Key)
{
	const FUnityTexEnvLite* TexEnv = Material.Textures.Find(Key);
	if (!TexEnv)
	{
		return nullptr;
	}

	Material.UsedProperties.Add(Key);
	if (TexEnv->Texture.Guid.IsEmpty())
	{
		return nullptr;
	}

	if (UTextureCube* const* TextureCube = Context.TextureCubesByGuid.Find(TexEnv->Texture.Guid))
	{
		return *TextureCube;
	}
	if (UObject* const* ImportedAsset = Context.ImportedAssetsByGuid.Find(TexEnv->Texture.Guid))
	{
		return Cast<UTextureCube>(*ImportedAsset);
	}

	return ResolveExternalUnityTextureCube(Context, TexEnv->Texture, Material.Name + TEXT(".") + Key);
}

void MarkUnityPropertiesUsed(FUnityMaterialData& Material, std::initializer_list<const TCHAR*> Keys)
{
	for (const TCHAR* Key : Keys)
	{
		const FString KeyString(Key);
		if (Material.Textures.Contains(KeyString) || Material.Floats.Contains(KeyString) || Material.Colors.Contains(KeyString))
		{
			Material.UsedProperties.Add(KeyString);
		}
	}
}

void MarkDeferredlilToonProperties(
	FlilToonUnityPackageImportContext& Context,
	FUnityMaterialData& Material,
	std::initializer_list<const TCHAR*> Keys,
	const TCHAR* Reason)
{
	for (const TCHAR* Key : Keys)
	{
		const FString KeyString(Key);
		if (Material.Textures.Contains(KeyString) || Material.Floats.Contains(KeyString) || Material.Colors.Contains(KeyString))
		{
			Material.UsedProperties.Add(KeyString);
			Context.Report->DeferredlilToonProperties.AddUnique(FString::Printf(
				TEXT("%s: %s (%s)"),
				*Material.Name,
				*KeyString,
				Reason));
		}
	}
}

void MarkUnityGradientPropertiesUsed(
	FUnityMaterialData& Material,
	const TCHAR* ColorPrefix,
	const TCHAR* AlphaPrefix,
	const TCHAR* ColorCountKey,
	const TCHAR* AlphaCountKey)
{
	MarkUnityPropertiesUsed(Material, { ColorCountKey, AlphaCountKey });
	for (int32 Index = 0; Index < 8; ++Index)
	{
		const FString ColorKey = FString::Printf(TEXT("%s%d"), ColorPrefix, Index);
		const FString AlphaKey = FString::Printf(TEXT("%s%d"), AlphaPrefix, Index);
		if (Material.Colors.Contains(ColorKey) || Material.Floats.Contains(ColorKey) || Material.Textures.Contains(ColorKey))
		{
			Material.UsedProperties.Add(ColorKey);
		}
		if (Material.Colors.Contains(AlphaKey) || Material.Floats.Contains(AlphaKey) || Material.Textures.Contains(AlphaKey))
		{
			Material.UsedProperties.Add(AlphaKey);
		}
	}
}

bool ResolveFeatureToggleWithTextureFallback(
	FUnityMaterialData& Material,
	const FString& UseKey,
	bool bDefaultValue,
	std::initializer_list<const TCHAR*> TextureKeys)
{
	if (Material.Floats.Contains(UseKey))
	{
		return ResolveFloat(Material, UseKey, bDefaultValue ? 1.0f : 0.0f) > 0.5f;
	}

	// Unity keeps old TexEnv references even when a lilToon feature foldout is disabled.
	// The serialized _Use* flag is the source of truth; missing flags stay at the default.
	(void)TextureKeys;
	return bDefaultValue;
}

bool ResolvelilToonBool(FUnityMaterialData& Material, const FString& Key, bool bDefaultValue)
{
	return ResolveFloat(Material, Key, bDefaultValue ? 1.0f : 0.0f) > 0.5f;
}

}
