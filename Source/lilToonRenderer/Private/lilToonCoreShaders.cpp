#include "lilToonCoreShaders.h"

#include "ShaderCompilerCore.h"
#include "MeshDrawShaderBindings.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "MaterialDomain.h"
#include "lilToonEngineShadow.h"
#include "lilToonHostMaterial.h"

namespace
{
bool HasTag(const FMaterialShaderParameters& Material, const TCHAR* Tag)
{
	return Material.MaterialShaderTags.Contains(FName(Tag));
}

/** Skinned, static and instanced static meshes. */
bool IsSupportedVertexFactory(const FVertexFactoryType* Type)
{
	const FString Name = Type ? FString(Type->GetName()) : FString();
	return Name == TEXT("FLocalVertexFactory") || Name == TEXT("FInstancedStaticMeshVertexFactory") || Name.Contains(TEXT("GPUSkin"));
}
}

FlilToonCoreShader::FlilToonCoreShader(const FMeshMaterialShaderType::CompiledShaderInitializerType& Initializer)
	: FMeshMaterialShader(Initializer)
{
	LocalLightMask.Bind(Initializer.ParameterMap, TEXT("lilDrawLocalLightMask"));
}

bool FlilToonCoreShader::ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& Parameters)
{
	const FMaterialShaderParameters& Material = Parameters.MaterialParameters;
	const bool bFakeShadow = HasTag(Material, lilToon::Host::FakeShadowTag);
	if (!(bFakeShadow || HasTag(Material, lilToon::Host::SurfaceTag)) ||
		Material.MaterialDomain != MD_Surface ||
		!IsPCPlatform(Parameters.Platform) || !IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6) ||
		!IsSupportedVertexFactory(Parameters.VertexFactoryType))
	{
		return false;
	}
	const FPermutationDomain Permutation(Parameters.PermutationId);
	const ElilToonCoreClass Class = static_cast<ElilToonCoreClass>(Permutation.Get<FClass>());
	const bool bOutline = Permutation.Get<FOutline>();
	const bool bVelocity = Permutation.Get<FVelocity>();
	if (bFakeShadow)
	{
		return Class == ElilToonCoreClass::Blended && !bOutline && !bVelocity;
	}
	// The engine draws a translucent instance nowhere, so its blend mode says which classes it can be in.
	if (IsTranslucentBlendMode(Material.BlendMode) != (Class != ElilToonCoreClass::Engine))
	{
		return false;
	}
	// Velocity is written where the engine did not: by late surfaces and by outlines that are not blended.
	return !bVelocity || (Class != ElilToonCoreClass::Blended && (bOutline || Class == ElilToonCoreClass::Late));
}

void FlilToonCoreShader::ModifyCompilationEnvironment(const FMaterialShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
{
	FMeshMaterialShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
	OutEnvironment.SetDefine(TEXT("LILTOON_CORE_FAKE_SHADOW"), HasTag(Parameters.MaterialParameters, lilToon::Host::FakeShadowTag) ? 1 : 0);
	SetlilToonEngineVirtualShadowMapDefines(Parameters.Platform, OutEnvironment);
	OutEnvironment.CompilerFlags.Add(CFLAG_AllowTypedUAVLoads);
}

void FlilToonCoreShader::GetShaderBindings(
	const FScene* Scene,
	ERHIFeatureLevel::Type FeatureLevel,
	const FPrimitiveSceneProxy* PrimitiveSceneProxy,
	const FMaterialRenderProxy& MaterialRenderProxy,
	const FMaterial& Material,
	const FlilToonCoreElementData& ShaderElementData,
	FMeshDrawSingleShaderBindings& ShaderBindings) const
{
	FMeshMaterialShader::GetShaderBindings(Scene, FeatureLevel, PrimitiveSceneProxy, MaterialRenderProxy, Material, ShaderElementData, ShaderBindings);
	ShaderBindings.Add(LocalLightMask, ShaderElementData.LocalLightMask);
}

IMPLEMENT_MATERIAL_SHADER_TYPE(, FlilToonCoreVS, TEXT("/Plugin/lilToonUE/Private/lilToonCore.usf"), TEXT("MainVS"), SF_Vertex);
IMPLEMENT_MATERIAL_SHADER_TYPE(, FlilToonCorePS, TEXT("/Plugin/lilToonUE/Private/lilToonCore.usf"), TEXT("MainPS"), SF_Pixel);
IMPLEMENT_MATERIAL_SHADER_TYPE(, FlilToonCorePagesPS, TEXT("/Plugin/lilToonUE/Private/lilToonCore.usf"), TEXT("PagesPS"), SF_Pixel);
