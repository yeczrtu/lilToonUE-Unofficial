#pragma once

#include "CoreMinimal.h"
#include "lilToonVrm4uConversionOperations.h"

namespace lilToon::Vrm4u
{
/**
 * Asks for the conversion options; false when cancelled. The VRM4U material type is asked for
 * lilToon-to-VRM4U conversions only, the mesh options only when bMeshes. Unattended sessions keep
 * InOutOptions and return true.
 */
bool ShowConversionDialog(EDirection Direction, bool bMeshes, FConversionOptions& InOutOptions);
}
