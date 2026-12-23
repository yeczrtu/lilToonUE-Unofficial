#pragma once

#include "CoreMinimal.h"
#include "lilToonMaterialDefinition.h"

struct FlilToonUnityPackageImportContext;
struct FUnityMaterialData;

FlilToonMaterialDefinition BuildlilToonMaterialDefinitionFromUnityMaterial(
	FlilToonUnityPackageImportContext& Context,
	FUnityMaterialData& UnityMaterial);

bool IsUnityTransparentLikeBlendMode(ElilToonBlendMode BlendMode);
