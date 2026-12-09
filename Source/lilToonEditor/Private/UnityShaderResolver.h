#pragma once

#include "CoreMinimal.h"
#include "UnityShaderConversion.h"

struct FlilToonUnityPackageImportContext;

/** Identifiers of a published shader variant, generated from its public source by dev/Generate-UnityKnownShaders.py. */
struct FUnityKnownShader
{
	const TCHAR* Guid;
	EUnityToonShader Family;
	const TCHAR* DeclaredName;
	int32 Queue;
	const TCHAR* RenderType;
	const TCHAR* Cull;
	const TCHAR* ZWrite;
	const TCHAR* ZTest;
	const TCHAR* Blend;
	/** Space-separated render-state property names declared by any scanned version. */
	const TCHAR* RenderStateProperties;
	/** Repository, revision and path the entry was read from. */
	const TCHAR* Source;
};

const FUnityKnownShader* FindKnownUnityShader(const FString& Guid);

/**
 * Resolves Material.ShaderGuid from the package, then the configured Unity project folders,
 * then the known shader catalog, and records what the resolved shader declares.
 */
void ResolveUnityMaterialShader(FlilToonUnityPackageImportContext& Context, FUnityMaterialData& Material);
