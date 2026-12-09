#pragma once

#include "CoreMinimal.h"
#include "UnityPackageImportContext.h"

bool IsUnityProjectSettingsEntry(const FUnityPackageFileEntry& Entry);
bool IsUnitySceneEntry(const FUnityPackageFileEntry& Entry);
void ParseUnitySceneRenderSettings(FlilToonUnityPackageImportContext& Context, const FUnityPackageFileEntry& Entry);
void ApplyUnityPackageColorSpaceFallbackPolicy(FlilToonUnityPackageImportContext& Context);
bool ParseUnityProjectSettings(FlilToonUnityPackageImportContext& Context, const FUnityPackageFileEntry& Entry);

/** Resolve active Graphics/Quality settings after every package entry is indexed. */
void ResolveUnityPipelineSettings(FlilToonUnityPackageImportContext& Context);
