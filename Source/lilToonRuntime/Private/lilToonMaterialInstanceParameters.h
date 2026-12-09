#pragma once

#include "CoreMinimal.h"
#include "Materials/MaterialParameters.h"

class UTexture;
class UMaterialInstanceDynamic;
struct FlilToonMaterialDefinition;

namespace lilToon::UEStandardParameters
{
/** Shared mapping; an optional baseline selects explicit/changed fields and RGBA component masks. */
void Publish(
	const FlilToonMaterialDefinition& Definition,
	TFunctionRef<void(const FMaterialParameterInfo&, float)> SetScalar,
	TFunctionRef<void(const FMaterialParameterInfo&, const FLinearColor&, uint8)> SetVector,
	TFunctionRef<void(const FMaterialParameterInfo&, UTexture*)> SetTexture,
	const FlilToonMaterialDefinition* PreviousDefinition = nullptr,
	TConstArrayView<FString> WrittenFields = {});

/** Apply explicit fields and normalization side effects, retaining unrelated MID overrides. */
void ApplyChanges(
	UMaterialInstanceDynamic* MaterialInstance,
	const FlilToonMaterialDefinition& PreviousDefinition,
	const FlilToonMaterialDefinition& Definition,
	TConstArrayView<FString> WrittenFields);

/** Historical Unlit RT-cutout aliases; only the eligible dedicated scene path opts in. */
void ApplyLegacyCutoutCoverage(
	UMaterialInstanceDynamic* MaterialInstance,
	const FlilToonMaterialDefinition& Definition,
	const FlilToonMaterialDefinition* PreviousDefinition = nullptr,
	TConstArrayView<FString> WrittenFields = {});

}
