#pragma once

#include "CoreMinimal.h"
#include "UnityPackageImportContext.h"

bool IsUnityProjectSettingsEntry(const FUnityPackageFileEntry& Entry);
bool ParseUnityProjectSettings(FlilToonUnityPackageImportContext& Context, const FUnityPackageFileEntry& Entry);

