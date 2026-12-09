#pragma once

#include "CoreMinimal.h"

namespace lilToon::SkeletalMesh::Internal
{
bool ShouldIncludeRayTracingSectionGeometry(
	bool bMaterialHidden,
	bool bSectionDisabled,
	bool bVisibleInRayTracing);

bool ShouldCastRayTracedSceneShadowForSection(
	bool bSectionShadowCastingEnabled,
	bool bPrimitiveCastsRayTracedSceneShadow,
	bool bMaterialEligible);

bool ShouldEmitAdditionalMaterialPassSection(
	bool bMaterialHidden,
	bool bSectionDisabled,
	int32 NumTriangles);

}
