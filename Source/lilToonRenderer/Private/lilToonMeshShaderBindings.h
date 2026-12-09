#pragma once
#include "lilToonTemporal.h"

#include "lilToonShadowAttenuation.h"

#include "lilToonMeshPassProcessor.h"

#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "GlobalRenderResources.h"
#include "HAL/CriticalSection.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialRenderProxy.h"
#include "MeshMaterialShader.h"
#include "MeshPassProcessor.inl"
#include "Misc/ScopeRWLock.h"
#include "RHI.h"
#include "RayTracing/RaytracingOptions.h"
#include "SceneRendering.h"
#include "ShaderCompilerCore.h"
#include "TextureResource.h"
#include "lilToonCompiledMaterialRenderer.h"
#include "lilToonMaterialRenderParameters.h"
#include "lilToonSceneProxyData.h"

inline constexpr const TCHAR* GlilToonMeshPassPSOCollectorName = TEXT("lilToonMeshPasses");

// Private cross-translation-unit contract for shader types, bindings, and pass helpers.
// Public renderer consumers must include lilToonMeshPassProcessor.h instead.
struct FlilToonMaterialDrawOverrides
{
	FVector4f DebugControls;
	FVector4f LightControls;
	FVector4f MainLightDirectionAndCutoff;
	FVector4f MainLightColor;
	FVector4f MainDirectLightColor;
	FVector4f MainDirectSHLightColor;
	FVector4f MainIndirectLightColor;
	FVector4f ReflectionControls2;
	FVector4f ShadowMaskControls;
	FVector4f OutlineControls2;
	FVector4f PreControls;
	FVector4f RenderStateControls2;
	FVector4f RenderStateControls3;
	FVector4f FurControls3;
	uint32 MaterialFeatureMask = 0u;
	FUniformBufferRHIRef AdditionalLightsUniformBuffer;
	FUniformBufferRHIRef FurTouchUniformBuffer;
	const FTexture* ReflectionCubeTextureOverride = nullptr;

	void Initialize(const FlilToonMaterialRenderParameters& Parameters)
	{
		DebugControls = Parameters.Shader.DebugControls;
		LightControls = Parameters.Shader.LightControls;
		MainLightDirectionAndCutoff = Parameters.Shader.MainLightDirectionAndCutoff;
		MainLightColor = Parameters.Shader.MainLightColor;
		MainDirectLightColor = Parameters.Shader.MainDirectLightColor;
		MainDirectSHLightColor = Parameters.Shader.MainDirectSHLightColor;
		MainIndirectLightColor = Parameters.Shader.MainIndirectLightColor;
		ReflectionControls2 = Parameters.Shader.ReflectionControls2;
		ShadowMaskControls = Parameters.Shader.ShadowMaskControls;
		OutlineControls2 = Parameters.Shader.OutlineControls2;
		PreControls = Parameters.Shader.PreControls;
		RenderStateControls2 = Parameters.Shader.RenderStateControls2;
		RenderStateControls3 = Parameters.Shader.RenderStateControls3;
		FurControls3 = Parameters.Shader.FurControls3;
		MaterialFeatureMask = Parameters.Shader.MaterialFeatureMask;
		AdditionalLightsUniformBuffer.SafeRelease();
		FurTouchUniformBuffer.SafeRelease();
		ReflectionCubeTextureOverride = Parameters.ReflectionCubeTextureOverride;
	}
};

static_assert(
	sizeof(FlilToonMaterialDrawOverrides) <= 256,
	"Per-draw lilToon data must stay a small override block; immutable material data belongs in the compiled snapshot.");

struct FlilToonMeshShaderElementData : public FMeshMaterialShaderElementData
{
	TUniformBufferRef<FlilToonTemporalUniform> TemporalUniform;
	FRHITexture* TemporalVisibleDepth = nullptr;
	TUniformBufferRef<FlilToonAttenuationExportUniform> AttenuationExportUniform;
	FRHIUniformBuffer* AttenuationOutputUniform = nullptr;
	FRHITexture* AttenuationExportDepth = nullptr;
	FRHITexture* AttenuationExportSceneDepth = nullptr;
	TUniformBufferRef<FlilToonShadowMapUniform> ShadowMapUniformBuffer;
	FVector4f ShadowMapCasterControls = FVector4f(0,0,0,0);
	FVector4f ShadowMapLightPosition = FVector4f(0,0,0,0);
	const FlilToonMaterialRenderParameters* RenderParameters = nullptr;
	FRHIUniformBuffer* MaterialUniformBuffer = nullptr;
	FlilToonMaterialDrawOverrides DrawOverrides;
	FVector4f SceneShadowControls = FVector4f(0.0f, 0.0f, 0.0f, 1.0f);
	FVector4f SceneShadowBackendControls = FVector4f(0.0f, 0.0f, 0.0f, 0.0f);
	FVector4f SceneColorUVFromSvPosition = FVector4f(0.0f, 0.0f, 0.0f, 0.0f);
	FVector4f SceneDepthUVFromViewportUV = FVector4f(1.0f, 1.0f, 0.0f, 0.0f);
	FVector4f SceneShadowUVFromViewportUV = FVector4f(1.0f, 1.0f, 0.0f, 0.0f);
	FRHITexture* SceneColorTextureRHI = nullptr;
	FRHITexture* SceneDepthTextureRHI = nullptr;
	FRHITexture* SceneShadowRawTextureRHI = nullptr;
	FRHITexture* SceneShadowFilteredTextureRHI = nullptr;
	/** ShadowMap backend: the engine's spot shadow atlas and cube map the local lights read. */
	FRHITexture* SceneShadowEngineSpotTextureRHI = nullptr;
	FRHITexture* SceneShadowEngineCubeTextureRHI = nullptr;
	FShaderResourceViewRHIRef RayTracingSceneRHI;
	FUniformBufferRHIRef EnvironmentUniformBuffer;
	FUniformBufferRHIRef PipelineOutputUniformBuffer;
	/** X: BuiltIn/URP/HDRP, Y: reciprocal reference lux, Z: camera exposure, W: physical input. */
	FVector4f PipelineControls = FVector4f(0, 1, 1, 1);
	FVector4f PipelineFilmShape = FVector4f(0.88f, 0.55f, 0.26f, 0.0f);
	float PipelineFilmWhiteClip = 0.04f;
	FVector4f HDRPDirectionalLightColor = FVector4f(0, 0, 0, 0);
	FVector4f HDRPDirectionalLightDirection = FVector4f(0, 0, 1, 0);
	FVector4f GemSkyLightParameters = FVector4f(1, 0, 2, 0);
	FVector4f GemSkyLightColor = FVector4f(0, 0, 0, 1);
	/** Scales scene SH coefficients before light-direction and profile evaluation. */
	float EnvironmentSHBoost = 1.0f;
	/** X: automatic environment, Y/Z: SH bright/dark strengths. */
	FVector4f EnvironmentControls = FVector4f(1, 1, 1, 0);
	uint32 ReceiverLightingChannelMask = 0x1u;
	float AlphaToCoverage = 0.0f;
	/** Signed UE local axis (1-based) of Unity object X, Y and Z for this primitive's mesh. */
	FVector4f UnityObjectAxes = FVector4f(-1.0f, 3.0f, 2.0f, 0.0f);
	FVector4f UnityProbeControls = FVector4f(0,0,0,0);
	FVector4f UnityProbePosition[2] = {FVector4f(0,0,0,0), FVector4f(0,0,0,0)};
	FVector4f UnityProbeMin[3] = {FVector4f(0,0,0,0), FVector4f(0,0,0,0), FVector4f(0,0,0,0)};
	FVector4f UnityProbeMax[2] = {FVector4f(0,0,0,0), FVector4f(0,0,0,0)};
	FVector4f UnityProbeHDR[3] = {FVector4f(0,0,0,0), FVector4f(0,0,0,0), FVector4f(0,0,0,0)};
	FRHITexture* UnityProbeCubes[2] = {};
	FRHITexture* UnityCustomCube = nullptr;
	/** X: number of UE Reflection Captures composited by this draw. */
	FVector4f ReflectionCaptureControls = FVector4f(0,0,0,0);
	FVector4f ReflectionCapturePositionHighAndRadius[GlilToonMaxReflectionCapturesPerDraw];
	FVector4f ReflectionCapturePositionLowAndShape[GlilToonMaxReflectionCapturesPerDraw];
	FVector4f ReflectionCaptureProperties[GlilToonMaxReflectionCapturesPerDraw];
	FVector4f ReflectionCaptureOffset[GlilToonMaxReflectionCapturesPerDraw];
	FVector4f ReflectionCaptureBoxRow0[GlilToonMaxReflectionCapturesPerDraw];
	FVector4f ReflectionCaptureBoxRow1[GlilToonMaxReflectionCapturesPerDraw];
	FVector4f ReflectionCaptureBoxRow2[GlilToonMaxReflectionCapturesPerDraw];
	FRHITexture* ReflectionCaptureCubemap = nullptr;
	FVector4f ReferenceTargetControls = FVector4f(0,0,0,0);
	FRHITexture* ReferenceShadowAtlasRHI = nullptr;
	FVector4f ReferenceShadowControls = FVector4f(0,0,0,0);
	FMatrix44f ReferenceShadowMatrix = FMatrix44f::Identity;
	float ReferenceShadowProjection = -1.0f;
	FVector4f UnityMainLightColor = FVector4f(0,0,0,0);
	FVector4f UnityMainLightSH = FVector4f(0,0,0,0);
	FVector4f UnityMainLightDirection = FVector4f(0,0,0,0);
	FVector4f UnityFog = FVector4f(0,0,0,0);
	FVector4f UnityFogProjection = FVector4f(0,0,0,0);
	FVector4f GemVertexLightPositionAndInvRadius[4] = {FVector4f(0,0,0,0), FVector4f(0,0,0,0), FVector4f(0,0,0,0), FVector4f(0,0,0,0)};
	FVector4f GemVertexLightColor[4] = {FVector4f(0,0,0,0), FVector4f(0,0,0,0), FVector4f(0,0,0,0), FVector4f(0,0,0,0)};

	void SetCompiledMaterial(const FlilToonRendererCompiledMaterial& CompiledMaterial)
	{
		const FlilToonMaterialRenderParameters& Parameters = CompiledMaterial.GetRenderParameters();
		RenderParameters = &Parameters;
		MaterialUniformBuffer = CompiledMaterial.GetMaterialUniformBuffer();
		DrawOverrides.Initialize(Parameters);
	}

	const FlilToonMaterialRenderParameters& GetRenderParameters() const
	{
		check(RenderParameters);
		return *RenderParameters;
	}
};

enum class ElilToonShaderFamily : uint8
{
	Normal = 0,
	Gem = 1,
	Refraction = 2,
	RefractionBlur = 3,
};
enum class ElilToonSamplerSemantic : uint8
{
	Texture,
	LinearRepeat,
	TrilinearRepeat,
	LinearClamp,
};

struct FlilToonTextureBinding
{
	FRHITexture* TextureRHI = nullptr;
	FRHISamplerState* SamplerStateRHI = nullptr;

	explicit operator bool() const
	{
		return TextureRHI != nullptr;
	}
};

void SetlilToonOriginalFamilyDefines(
	ElilToonShaderFamily ShaderFamily,
	FShaderCompilerEnvironment& OutEnvironment);
bool Is_lilToon_InlineRayTracingSceneShadowPermutationSupported(EShaderPlatform Platform);
inline uint32 Get_lilToon_FurMaterialTexCoordCount(const FVertexFactoryType* VertexFactoryType)
{
	return VertexFactoryType &&
		FCString::Strcmp(VertexFactoryType->GetName(), TEXT("FLocalVertexFactory")) == 0
		? 8u
		: 4u;
}
FRasterizerStateInitializerRHI MakelilToonRasterizerStateInitializer(
	ERasterizerFillMode FillMode,
	ERasterizerCullMode CullMode,
	float OffsetFactor,
	float OffsetUnits,
	bool bZClip);
FRHIRasterizerState* GetlilToonRasterizerState(
	ERasterizerFillMode FillMode,
	ERasterizerCullMode CullMode,
	float OffsetFactor,
	float OffsetUnits,
	bool bZClip);
ElilToonShaderFamily GetlilToonShaderFamily(const FlilToonMaterialRenderParameters& RenderParameters);
FlilToonTextureBinding GetlilToonTextureResource(
	const FlilToonTextureRenderResource& Texture,
	const FTexture* FallbackTexture);
FlilToonTextureBinding GetlilToonTextureResource(
	const FTexture* Texture,
	const FTexture* FallbackTexture);
/**
 * _MainTex's binding. Upstream reads several textures with sampler_MainTex; when _MainTex is
 * unassigned Unity binds its default texture, whose sampler is bilinear with repeat (measured),
 * not the point sampler of the engine's white texture.
 */
FlilToonTextureBinding GetlilToonMainTextureResource(const FlilToonTextureRenderResource& Texture);
FRHISamplerState* GetlilToonSamplerState(
	const FlilToonTextureBinding& Texture,
	ElilToonSamplerSemantic Semantic = ElilToonSamplerSemantic::Texture);
void AddlilToonTextureIfBound(
	FMeshDrawSingleShaderBindings& ShaderBindings,
	const FShaderResourceParameter& TextureParameter,
	const FShaderResourceParameter& SamplerParameter,
	const FlilToonTextureBinding& Texture,
	ElilToonSamplerSemantic SamplerSemantic = ElilToonSamplerSemantic::Texture);
// Resolve the World input while building this frame's dynamic draw commands.
// Live state never changes the compiled material, its uniform buffer or PSO key.
// An unbound LocalMapParameter means the shader reads the local map from TextureParameter.
void AddlilToonAudioLinkBindings(
	FMeshDrawSingleShaderBindings& ShaderBindings,
	const FShaderResourceParameter& TextureParameter,
	const FShaderResourceParameter& SamplerParameter,
	const FShaderResourceParameter& LocalMapParameter,
	const FShaderParameter& LiveInputParameter,
	const FScene* Scene,
	const FlilToonMaterialRenderParameters& RenderParameters);
void AddlilToonSamplerIfBound(
	FMeshDrawSingleShaderBindings& ShaderBindings,
	const FShaderResourceParameter& SamplerParameter,
	const FlilToonTextureBinding& Texture);
void AddlilToonSceneColorBindings(
	FMeshDrawSingleShaderBindings& ShaderBindings,
	const FShaderResourceParameter& SceneColorTextureParameter,
	const FShaderResourceParameter& SceneColorSamplerParameter,
	const FlilToonMeshShaderElementData& ShaderElementData);
void AddlilToonSceneShadowBindings(
	FMeshDrawSingleShaderBindings& ShaderBindings,
	const FShaderParameter& ControlsParameter,
	const FShaderParameter& BackendControlsParameter,
	const FShaderParameter& UVFromViewportUVParameter,
	const FShaderResourceParameter& DepthTextureParameter,
	const FShaderResourceParameter& DepthSamplerParameter,
	const FShaderResourceParameter& RawTextureParameter,
	const FShaderResourceParameter& FilteredTextureParameter,
	const FShaderResourceParameter& EngineSpotTextureParameter,
	const FShaderResourceParameter& EngineCubeTextureParameter,
	const FShaderResourceParameter& ShadowSamplerParameter,
	const FShaderResourceParameter& RayTracingSceneParameter,
	const FlilToonMeshShaderElementData& ShaderElementData);
// The primitive's transform as per-draw constants, for a pixel shader that cannot afford
// GPUScene's two buffers (LIL_PRIMITIVE_DRAW_CONSTANTS). Only for draw commands that are
// rebuilt every frame: a cached command would keep a moved primitive's old transform.
void AddlilToonPrimitiveTransformBindings(
	FMeshDrawSingleShaderBindings& ShaderBindings,
	const FShaderParameter& LocalToWorldParameter,
	const FShaderParameter& DeterminantSignParameter,
	const FPrimitiveSceneProxy* PrimitiveSceneProxy);
bool IslilToonSupportedVertexFactory(const FVertexFactoryType* VertexFactoryType);
bool IslilToonShaderHostMaterial(const FMaterialShaderParameters& MaterialParameters);
void ApplylilToonViewMainLight(
	FlilToonMeshShaderElementData& ShaderElementData,
	const FlilToonViewLightParameters& ViewLightParameters,
	uint32 PrimitiveLightingChannelMask,
	bool bApplyDirection);

inline void AddlilToonUnityObjectAxes(
	FMeshDrawSingleShaderBindings& ShaderBindings,
	const FShaderParameter& Parameter,
	const FlilToonMeshShaderElementData& ShaderElementData)
{
	if (Parameter.IsBound())
	{
		ShaderBindings.Add(Parameter, ShaderElementData.UnityObjectAxes);
	}
}

/** Copies the primitive's per-mesh lilToon data (Unity object axes) into the element data. */
inline void InitializelilToonPrimitiveData(
	FlilToonMeshShaderElementData& ShaderElementData,
	const FPrimitiveSceneProxy* PrimitiveSceneProxy)
{
	if (const IlilToonSceneProxy* lilToonProxy = lilToon::SceneProxy::TryGet(PrimitiveSceneProxy))
	{
		ShaderElementData.UnityObjectAxes = lilToonProxy->GetUnityObjectAxes();
	}
}

inline void AddlilToonMaterialUniformBuffer(
	FMeshDrawSingleShaderBindings& ShaderBindings,
	const FShaderUniformBufferParameter& Parameter,
	const FlilToonMeshShaderElementData& ShaderElementData)
{
	if (Parameter.IsBound())
	{
		check(ShaderElementData.MaterialUniformBuffer);
		ShaderBindings.Add(Parameter, ShaderElementData.MaterialUniformBuffer);
	}
}

class FlilToonTessellationGS;
class FlilToonDepthGS;
class FlilToonBaseGS;
class FlilToonOutlineGS;
class FlilToonDepthVS;
class FlilToonAmbientOcclusionReceivePS;
class FlilToonFakeShadowVS;
class FlilToonFakeShadowPS;
class FlilToonBaseVS;
class FlilToonBasePS;
class FlilToonFurVS;
class FlilToonFurGS;
class FlilToonFurPS;
class FlilToonOutlineVS;
class FlilToonOutlinePS;
