#pragma once

#include "CoreMinimal.h"

class UlilToonUnityPackageImportReport;

// Registers only newly generated, not-yet-persisted packages. Does not save anything.
void RegisterUnitySceneSaveDependencies(const TArray<UObject*>& Assets, UlilToonUnityPackageImportReport* Report);
void ShutdownUnitySceneSaveCoordinator();
