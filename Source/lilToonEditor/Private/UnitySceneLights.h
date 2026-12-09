#pragma once

#include "UnityPackageImportContext.h"

class AActor;
struct FUnitySceneData;

bool IsUnityLightProperty(const FString& Property);
void CaptureUnityLightProperties(FUnityPrefabObjectAliasData& Object, const FString& Block);
int32 CreateUnitySceneLights(FlilToonUnityPackageImportContext& Context, const FUnitySceneData& Scene,
	TFunctionRef<AActor*(int64)> EnsureActor, FlilToonImportProgress Progress, bool& bCanceled);

/** Canonical linear RGB illuminance; conversion is performed once at Unity import, never on UE-authored lights. */
FLinearColor ConvertUnityDirectionalLightToIlluminance(const FlilToonUnityPackageImportContext& Context,
    const FLinearColor& SerializedColor, float AuthoredIntensity);
