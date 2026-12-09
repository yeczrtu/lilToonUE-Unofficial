#pragma once

#include "CoreMinimal.h"
#include "DataDrivenShaderPlatformInfo.h"

class UWorld;

/** Shared by component selection, mesh passes, shader compilation and PSO collection. */
namespace lilToon::Platform
{
inline EShaderPlatform GetTargetShaderPlatform(EShaderPlatform Platform)
{
#if WITH_EDITOR
	return FDataDrivenShaderPlatformInfo::GetIsPreviewPlatform(Platform)
		? FDataDrivenShaderPlatformInfo::GetPreviewShaderPlatformParent(Platform) : Platform;
#else
	return Platform;
#endif
}

inline bool IsAndroid(EShaderPlatform Platform)
{
	return IsAndroidPlatform(GetTargetShaderPlatform(Platform));
}

inline bool SupportsDedicatedRendering(EShaderPlatform Platform)
{
	return IsFeatureLevelSupported(GetTargetShaderPlatform(Platform), ERHIFeatureLevel::SM5);
}

inline bool SupportsGeometryRendering(EShaderPlatform Platform)
{
	return SupportsDedicatedRendering(Platform) && RHISupportsGeometryShaders(GetTargetShaderPlatform(Platform));
}

inline bool AllowsRayTracing(EShaderPlatform Platform)
{
	// Android SM5 supports ray queries on some devices, but the plugin's Android
	// profile deliberately excludes both RT backends until separately validated.
	return SupportsDedicatedRendering(Platform) && !IsAndroid(Platform);
}

inline bool AllowsEarlySceneDepth(EShaderPlatform Platform)
{
	// Needs the deferred renderer's post-base-pass hook and desktop scene depth; mobile has neither.
	return SupportsDedicatedRendering(Platform) && !IsAndroid(Platform) &&
		!IsMobilePlatform(GetTargetShaderPlatform(Platform));
}

LILTOONRUNTIME_API EShaderPlatform GetWorldShaderPlatform(const UWorld* World);
LILTOONRUNTIME_API bool SupportsDedicatedRendering(const UWorld* World);
}
