#pragma once

#include "CoreMinimal.h"
#include "UnityPackageImportContext.h"

/** First SubShader's RenderType and forward-pass state: a ShaderLab literal or a "[_Property]" reference, empty when absent. */
struct FUnityShaderRenderStateSource
{
	FString RenderType;
	FString Cull;
	FString ZWrite;
	FString ZTest;
	FString Blend;
};

bool UnityShaderSourceDefinesFakeShadow(const FString& ShaderSource);
TOptional<int32> ParseUnityShaderDefaultRenderQueue(const FString& ShaderSource);
FUnityShaderRenderStateSource ParseUnityShaderRenderState(const FString& ShaderSource);

void ParseUnityMaterial(FlilToonUnityPackageImportContext& Context, FUnityPackageFileEntry& Entry);
/** A .mat, or a .asset that holds at least one Material (class 21) document. */
bool UnityAssetContainsMaterialDocument(const FUnityPackageFileEntry& Entry);
/**
 * Material Variants (Unity 2022.1+): every Material whose m_Parent names a
 * parsed Material inherits the shader and every saved value it does not set
 * itself. Run once after all Materials are parsed.
 */
void ResolveUnityMaterialVariants(FlilToonUnityPackageImportContext& Context);
