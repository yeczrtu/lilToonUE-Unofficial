#pragma once

#include "CoreMinimal.h"
#include "lilToonEditorOperationReport.h"
#include "lilToonMaterialDefinition.h"
#include "lilToonVrm4uSchema.h"

class UMaterialInstance;
class UMaterialInstanceConstant;
class UTexture2D;

/**
 * Material conversion between VRM4U's MToon instances and lilToon Definitions, in MToon terms:
 * values mean what the MToon 0.x / 1.0 specification says for the instance's mode (EParam::Vrm10Mode),
 * the same reference as the Unity MToon importer (ConvertMToon).
 */
namespace lilToon::Vrm4u
{
/** An opaque white texture outside VRM4U's content; null when it cannot be made. */
using FWhiteTextureProvider = TFunctionRef<UTexture2D*()>;

/** A texture whose RGB all hold one channel (0 R, 1 G) of Texture; Texture itself when R and G already agree. */
using FChannelMaskProvider = TFunctionRef<UTexture2D*(UTexture2D& Texture, int32 Channel)>;

/**
 * The Definition for a VRM4U MToon instance. False with an error when Source is not one.
 * Approximations and every override the conversion does not read are added to Result.
 */
bool BuildlilToonDefinition(const UMaterialInstance& Source, FWhiteTextureProvider GetWhiteTexture, FChannelMaskProvider GetChannelMask,
	FlilToonMaterialDefinition& OutDefinition, FlilToonEditorOperationResult& Result);

/** A copy of a normal map with normal-map compression, for VRM4U's Normal sampler; null when it cannot be made. */
using FNormalMapResolver = TFunctionRef<UTexture2D*(UTexture2D& Texture)>;

/**
 * Rewrites Output (a VRM4U instance generated earlier, or new) from a lilToon Definition: picks
 * Target's parent for the blend mode and sidedness, then writes MToon 1.0 values. False with an
 * error when no parent can be resolved. Features VRM4U's MToon cannot draw are reported.
 */
bool WriteVrm4uMaterial(const FlilToonMaterialDefinition& Definition, ETarget Target, UMaterialInstanceConstant& Output,
	FNormalMapResolver ResolveNormalMap, FChannelMaskProvider GetChannelMask, FlilToonEditorOperationResult& Result);
}
