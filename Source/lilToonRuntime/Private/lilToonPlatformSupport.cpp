#include "lilToonPlatformSupport.h"

#include "Engine/World.h"
#include "RHI.h"

EShaderPlatform lilToon::Platform::GetWorldShaderPlatform(const UWorld* World)
{
	return World ? GShaderPlatformForFeatureLevel[World->GetFeatureLevel()] : GMaxRHIShaderPlatform;
}

bool lilToon::Platform::SupportsDedicatedRendering(const UWorld* World)
{
	return SupportsDedicatedRendering(GetWorldShaderPlatform(World));
}
