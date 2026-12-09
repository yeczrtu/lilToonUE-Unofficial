#pragma once

#include "CoreMinimal.h"
#include "lilToonTypes.h"

struct FlilToonMaterialDefinition;
struct FlilToonUnityPackageImportContext;
struct FUnityMaterialData;

FlilToonMaterialDefinition BuildlilToonMaterialDefinitionFromUnityMaterial(
	FlilToonUnityPackageImportContext& Context,
	FUnityMaterialData& UnityMaterial);

void RecordUnsupportedMaterialProperties(
	FlilToonUnityPackageImportContext& Context,
	const FUnityMaterialData& UnityMaterial);

bool IsUnityTransparentLikeBlendMode(ElilToonBlendMode BlendMode);
