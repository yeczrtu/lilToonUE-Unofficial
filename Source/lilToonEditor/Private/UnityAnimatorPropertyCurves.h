#pragma once
#include "CoreMinimal.h"
struct FlilToonUnityPackageImportContext;
struct FUnityNativeAnimatorBuildData;
class UlilToonUnityController;
bool BuildUnityAnimatorPropertyCurves(FlilToonUnityPackageImportContext& Context, UlilToonUnityController& Controller, FUnityNativeAnimatorBuildData& Data);
