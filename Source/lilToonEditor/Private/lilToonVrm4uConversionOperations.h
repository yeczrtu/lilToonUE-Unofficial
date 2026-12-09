#pragma once

#include "CoreMinimal.h"
#include "lilToonEditorOperationReport.h"
#include "lilToonVrm4uSchema.h"

class UMaterialInterface;
class USkeletalMesh;
struct FAssetData;

/**
 * Converting VRM4U materials to lilToon and back. Sources are never changed: outputs go to a
 * lilToon/ or VRM4U/ folder next to the source material, the mesh-level operations add a preview
 * Blueprint next to the mesh, and only an explicit option rewrites the mesh's own slots (undoably).
 */
namespace lilToon::Vrm4u
{
struct FConversionOptions
{
	/** The VRM4U material type to convert lilToon materials to. */
	ETarget Target = ETarget::MToonUnlit;
	/** Also assign the converted materials to the skeletal mesh's own slots, as one undoable transaction. */
	bool bReplaceMeshSlots = false;
	/** Create or update a Blueprint that shows the mesh with the converted materials. */
	bool bCreatePreviewBlueprint = true;
	/** Rewrite outputs that were edited by hand since they were generated; otherwise they are skipped. */
	bool bOverwriteEditedOutputs = false;
};

enum class EDirection : uint8
{
	Vrm4uTolilToon,
	lilToonToVrm4u,
};

/** True when the asset is a material this direction converts, judged from its registry data alone. */
bool CanConvertAsset(const FAssetData& Asset, EDirection Direction);

/** Converts one material, or every slot of a skeletal mesh; other assets fail with a message. */
FlilToonEditorOperationResult Convert(UObject& Source, EDirection Direction, const FConversionOptions& Options);

/** Outputs that converting Sources would rewrite although they were edited by hand since they were generated. */
TArray<FString> FindEditedOutputs(TConstArrayView<UObject*> Sources, EDirection Direction, const FConversionOptions& Options);
}
