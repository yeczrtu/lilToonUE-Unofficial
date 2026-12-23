
#include "UnityToLilToonMaterialTranslator.h"

#include "UnitylilToonShaders.h"
#include "UnityPackageDiagnostics.h"
#include "UnityPackageImportContext.h"
#include "UnityTextureAssetImporter.h"
#include "UnityYamlPrimitives.h"

#include "Engine/Texture2D.h"
#include "Engine/TextureCube.h"
#include "lilToonMaterialDefinition.h"
#include "lilToonImportReport.h"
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
		return *Value;
	}
	return DefaultValue;
}

FLinearColor ResolveColor(FUnityMaterialData& Material, const FString& Key, const FLinearColor& DefaultValue)
{
	if (const FLinearColor* Value = Material.Colors.Find(Key))
	{
		return *Value;
	}
	return DefaultValue;
}

FLinearColor ResolveMaterialColor(FUnityMaterialData& Material, const FString& Key, const FLinearColor& DefaultValue)
{
	if (const FLinearColor* Value = Material.Colors.Find(Key))
	{
		return *Value;
	}
	return DefaultValue;
}

UTexture2D* ResolveTextureAndMark(const FlilToonUnityPackageImportContext& Context, FUnityMaterialData& Material, const FString& Key)
{
	if (Material.Textures.Contains(Key))
	{
		return ResolveTexture(Context, Material, Key);
	}
	return nullptr;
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
