#pragma once

#include "CoreMinimal.h"
#include "UnityPackageImportContext.h"

struct FUnityMaterialData;

/** A Unity texture file that UTextureFactory imports. */
bool IsTextureExtension(const FString& Extension);
/** A texture file or asset Unity imports that Unreal has no reader for (reported, not imported). */
bool IsUnityTextureExtensionUnsupportedByUnreal(const FString& Extension);
bool ImportTextureAssets(
	FlilToonUnityPackageImportContext& Context,
	FlilToonImportProgress EnterProgress,
	float WorkBudget);
/** The color space Unity samples the material's texture in (false when it has none). */
bool ResolveUnityTextureSRGB(
	const FlilToonUnityPackageImportContext& Context,
	const FUnityMaterialData& Material,
	const FString& Key,
	bool& bOutSRGB);
/** Whether Unity's importer decodes the texture as a normal map, and its Flip Green Channel. */
bool GetUnityTextureNormalDecoding(
	const FlilToonUnityPackageImportContext& Context,
	const FString& TextureGuid,
	bool& bOutNormalMap,
	bool& bOutUnityFlipGreenChannel);
