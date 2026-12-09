#pragma once

#include "CoreMinimal.h"
#include "UnityPackageImportContext.h"

// Reads only Entry, so different entries can be parsed in parallel.
TArray<FUnityAnimationClipData> ParseUnityAnimationClips(FUnityPackageFileEntry& Entry);
