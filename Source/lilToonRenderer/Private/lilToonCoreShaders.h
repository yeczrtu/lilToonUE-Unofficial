#pragma once

#include "CoreMinimal.h"
#include "MeshMaterialShader.h"

/** How a draw relates to the engine's passes. LILTOON_CORE_CLASS of lilToonCore.usf. */
enum class ElilToonCoreClass : uint8
{
	/** Opaque or cutout. The engine draws depth and velocity; the color pass shades the nearest surface only. */
	Engine,
	/** Opaque or cutout, but tested against stencil: in the engine's depth it would hide what shows through it. */
	Late,
	/** Blended. */
	Blended,
	Count
};

struct FlilToonCoreElementData : public FMeshMaterialShaderElementData
{
	uint32 LocalLightMask = 0u;
};

class FlilToonCoreShader : public FMeshMaterialShader
{
	DECLARE_INLINE_TYPE_LAYOUT(FlilToonCoreShader, NonVirtual);

public:
	class FClass : SHADER_PERMUTATION_INT("LILTOON_CORE_CLASS", static_cast<int32>(ElilToonCoreClass::Count));
	class FOutline : SHADER_PERMUTATION_BOOL("LILTOON_CORE_OUTLINE");
	class FVelocity : SHADER_PERMUTATION_BOOL("LILTOON_CORE_VELOCITY");
	using FPermutationDomain = TShaderPermutationDomain<FClass, FOutline, FVelocity>;

	FlilToonCoreShader() = default;
	FlilToonCoreShader(const FMeshMaterialShaderType::CompiledShaderInitializerType& Initializer);

	static bool ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& Parameters);
	static void ModifyCompilationEnvironment(const FMaterialShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment);

	void GetShaderBindings(
		const FScene* Scene,
		ERHIFeatureLevel::Type FeatureLevel,
		const FPrimitiveSceneProxy* PrimitiveSceneProxy,
		const FMaterialRenderProxy& MaterialRenderProxy,
		const FMaterial& Material,
		const FlilToonCoreElementData& ShaderElementData,
		FMeshDrawSingleShaderBindings& ShaderBindings) const;

private:
	LAYOUT_FIELD(FShaderParameter, LocalLightMask);
};

class FlilToonCoreVS final : public FlilToonCoreShader
{
public:
	DECLARE_SHADER_TYPE(FlilToonCoreVS, MeshMaterial);
	FlilToonCoreVS() = default;
	FlilToonCoreVS(const ShaderMetaType::CompiledShaderInitializerType& Initializer) : FlilToonCoreShader(Initializer) {}
};

class FlilToonCorePS final : public FlilToonCoreShader
{
public:
	DECLARE_SHADER_TYPE(FlilToonCorePS, MeshMaterial);
	FlilToonCorePS() = default;
	FlilToonCorePS(const ShaderMetaType::CompiledShaderInitializerType& Initializer) : FlilToonCoreShader(Initializer) {}
};

/** Default Lit normals, which make the engine request virtual shadow map pages where a surface receives shadows. */
class FlilToonCorePagesPS final : public FlilToonCoreShader
{
public:
	DECLARE_SHADER_TYPE(FlilToonCorePagesPS, MeshMaterial);
	FlilToonCorePagesPS() = default;
	FlilToonCorePagesPS(const ShaderMetaType::CompiledShaderInitializerType& Initializer) : FlilToonCoreShader(Initializer) {}

	static bool ShouldCompilePermutation(const FMeshMaterialShaderPermutationParameters& Parameters)
	{
		return Parameters.PermutationId == 0 && FlilToonCoreShader::ShouldCompilePermutation(Parameters);
	}
};
