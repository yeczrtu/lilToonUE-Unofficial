#include "lilToonCoreMeshProcessor.h"

#include "Materials/MaterialInterface.h"
#include "MaterialShared.h"
#include "Materials/MaterialRenderProxy.h"
#include "MeshPassProcessor.inl"
#include "PSOPrecache.h"
#include "PrimitiveSceneProxy.h"
#include "ScenePrivate.h"
#include "lilToonHostMaterial.h"

namespace lilToon::Core
{
namespace
{
EBlendFactor ToBlendFactor(const ElilToonRenderBlendFactor Factor)
{
	static constexpr EBlendFactor Factors[] = {
		BF_Zero, BF_One, BF_DestColor, BF_SourceColor, BF_InverseDestColor, BF_SourceAlpha, BF_InverseSourceColor,
		BF_DestAlpha, BF_InverseDestAlpha, BF_SourceAlpha, BF_InverseSourceAlpha};
	return Factors[FMath::Min<int32>(static_cast<int32>(Factor), UE_ARRAY_COUNT(Factors) - 1)];
}

EBlendOperation ToBlendOperation(const ElilToonRenderBlendOperation Operation)
{
	static constexpr EBlendOperation Operations[] = {BO_Add, BO_Subtract, BO_ReverseSubtract, BO_Min, BO_Max};
	return Operations[FMath::Min<int32>(static_cast<int32>(Operation), UE_ARRAY_COUNT(Operations) - 1)];
}

ECompareFunction ToDepthTest(const ElilToonZTest Test)
{
	// Nearer is greater in the engine's depth.
	switch (Test)
	{
	case ElilToonZTest::Always: return CF_Always;
	case ElilToonZTest::Less: return CF_DepthNear;
	case ElilToonZTest::Equal: return CF_Equal;
	case ElilToonZTest::GreaterEqual: return CF_DepthFartherOrEqual;
	case ElilToonZTest::Greater: return CF_DepthFarther;
	case ElilToonZTest::Never: return CF_Never;
	case ElilToonZTest::NotEqual: return CF_NotEqual;
	default: return CF_DepthNearOrEqual;
	}
}

ECompareFunction ToStencilTest(const ElilToonStencilCompare Compare)
{
	switch (Compare)
	{
	case ElilToonStencilCompare::Never: return CF_Never;
	case ElilToonStencilCompare::Less: return CF_Less;
	case ElilToonStencilCompare::Equal: return CF_Equal;
	case ElilToonStencilCompare::LessEqual: return CF_LessEqual;
	case ElilToonStencilCompare::Greater: return CF_Greater;
	case ElilToonStencilCompare::NotEqual: return CF_NotEqual;
	case ElilToonStencilCompare::GreaterEqual: return CF_GreaterEqual;
	default: return CF_Always;
	}
}

EStencilOp ToStencilOp(const ElilToonStencilOperation Operation)
{
	static constexpr EStencilOp Operations[] = {
		SO_Keep, SO_Zero, SO_Replace, SO_SaturatedIncrement, SO_SaturatedDecrement, SO_Invert, SO_Increment, SO_Decrement};
	return Operations[FMath::Min<int32>(static_cast<int32>(Operation), UE_ARRAY_COUNT(Operations) - 1)];
}

/** RHI states are created once per combination a material uses. Mesh passes are set up on several threads. */
template <typename StateType, typename CreateType>
auto FindOrCreateState(const uint64 Key, CreateType&& Create) -> decltype(DeclVal<StateType>().GetReference())
{
	static FRWLock Lock;
	static TMap<uint64, StateType> States;
	{
		FReadScopeLock Read(Lock);
		if (const StateType* Found = States.Find(Key))
		{
			return Found->GetReference();
		}
	}
	FWriteScopeLock Write(Lock);
	StateType& State = States.FindOrAdd(Key);
	if (!State.IsValid())
	{
		State = Create();
	}
	return State.GetReference();
}

FRHIDepthStencilState* GetDepthStencilState(const FPassState& Pass, const bool bEngineDepth)
{
	// A surface the engine drew into scene depth is shaded where it is the nearest one.
	const bool bWrite = !bEngineDepth && Pass.bDepthWrite;
	const ECompareFunction DepthTest = bEngineDepth ? CF_Equal : ToDepthTest(Pass.ZTest);
	const bool bStencil = Pass.UsesStencil();
	uint64 Key = (bWrite ? 1ull : 0ull) | (static_cast<uint64>(DepthTest) << 1);
	if (bStencil)
	{
		Key |= 1ull << 5 | static_cast<uint64>(Pass.StencilCompare) << 8 | static_cast<uint64>(Pass.StencilPass) << 12 |
			static_cast<uint64>(Pass.StencilFail) << 16 | static_cast<uint64>(Pass.StencilZFail) << 20 |
			static_cast<uint64>(Pass.StencilReadMask) << 24 | static_cast<uint64>(Pass.StencilWriteMask) << 32;
	}
	return FindOrCreateState<FDepthStencilStateRHIRef>(Key, [&]()
	{
		const ECompareFunction Test = ToStencilTest(Pass.StencilCompare);
		const EStencilOp Fail = ToStencilOp(Pass.StencilFail);
		const EStencilOp ZFail = ToStencilOp(Pass.StencilZFail);
		const EStencilOp PassOp = ToStencilOp(Pass.StencilPass);
		return RHICreateDepthStencilState(FDepthStencilStateInitializerRHI(
			bWrite, DepthTest,
			bStencil, Test, Fail, ZFail, PassOp,
			bStencil, Test, Fail, ZFail, PassOp,
			Pass.StencilReadMask, Pass.StencilWriteMask));
	});
}

FRHIBlendState* GetBlendState(const FPassState& Pass, const bool bBlended, const bool bVelocity)
{
	const uint8 Mask = Pass.ColorMask & CW_RGB;
	const uint64 Key = Mask | (bVelocity ? 1ull << 4 : 0ull) | (!bBlended ? 1ull << 5 :
		static_cast<uint64>(Pass.SourceBlend) << 8 | static_cast<uint64>(Pass.DestinationBlend) << 12 | static_cast<uint64>(Pass.BlendOperation) << 16);
	return FindOrCreateState<FBlendStateRHIRef>(Key, [&]()
	{
		// Scene color's alpha belongs to the engine.
		TStaticArray<FBlendStateInitializerRHI::FRenderTarget, 8> Targets;
		Targets[0] = FBlendStateInitializerRHI::FRenderTarget(
			bBlended ? ToBlendOperation(Pass.BlendOperation) : BO_Add,
			bBlended ? ToBlendFactor(Pass.SourceBlend) : BF_One,
			bBlended ? ToBlendFactor(Pass.DestinationBlend) : BF_Zero,
			BO_Add, BF_One, BF_Zero, static_cast<EColorWriteMask>(Mask));
		Targets[1] = FBlendStateInitializerRHI::FRenderTarget(
			BO_Add, BF_One, BF_Zero, BO_Add, BF_One, BF_Zero, bVelocity ? CW_RGBA : CW_NONE);
		return RHICreateBlendState(FBlendStateInitializerRHI(Targets, false));
	});
}

void ReadStencil(const FLinearColor& Stencil, const FLinearColor& Ops, FPassState& Out)
{
	Out.StencilRef = static_cast<uint8>(Stencil.R);
	Out.StencilReadMask = static_cast<uint8>(Stencil.G);
	Out.StencilWriteMask = static_cast<uint8>(Stencil.B);
	Out.StencilCompare = static_cast<ElilToonStencilCompare>(Stencil.A);
	Out.StencilPass = static_cast<ElilToonStencilOperation>(Ops.R);
	Out.StencilFail = static_cast<ElilToonStencilOperation>(Ops.G);
	Out.StencilZFail = static_cast<ElilToonStencilOperation>(Ops.B);
}

void ReadBlend(const FLinearColor& Blend, FPassState& Out)
{
	Out.SourceBlend = static_cast<ElilToonRenderBlendFactor>(Blend.R);
	Out.DestinationBlend = static_cast<ElilToonRenderBlendFactor>(Blend.G);
	Out.BlendOperation = static_cast<ElilToonRenderBlendOperation>(Blend.B);
	Out.ColorMask = static_cast<uint8>(Blend.A);
}

/** Reads the state through Get(name, value), which returns false for a parameter the material does not have. */
template <typename GetType>
bool ReadMaterialState(const FMaterial& Material, const GetType& Get, FMaterialState& Out)
{
	if (!Material.GetShadingModels().IsUnlit())
	{
		return false;
	}
	FLinearColor Render, Value, Ops;
	if (!Get(Host::State::Render, Render))
	{
		return false;
	}

	const bool bTranslucent = IsTranslucentBlendMode(Material);
	Out.Class = !bTranslucent ? ElilToonCoreClass::Engine : Render.R < 1.5f ? ElilToonCoreClass::Late : ElilToonCoreClass::Blended;
	Out.bFakeShadow = bTranslucent && Get(Host::FakeShadowVector, Value);
	Out.Queue = static_cast<uint16>(FMath::Clamp(Render.G, 0.0f, 5000.0f));
	Out.Surface.bEnabled = true;
	Out.Surface.bDepthWrite = Render.B > 0.5f;
	Out.Surface.ZTest = static_cast<ElilToonZTest>(Render.A);
	if (Get(Host::State::Blend, Value)) ReadBlend(Value, Out.Surface);
	if (Get(Host::State::Stencil, Value) && Get(Host::State::StencilOps, Ops))
	{
		ReadStencil(Value, Ops, Out.Surface);
	}
	if (Get(Host::State::Surface, Value))
	{
		Out.Surface.Cull = static_cast<ElilToonCullMode>(Value.R);
		Out.bReceivesShadow = Value.G > 0.5f;
	}

	if (Get(Host::State::Outline, Value) && Value.R > 0.5f)
	{
		Out.Outline.bEnabled = true;
		Out.Outline.bDepthWrite = Value.G > 0.5f;
		Out.Outline.ZTest = static_cast<ElilToonZTest>(Value.B);
		Out.Outline.Cull = static_cast<ElilToonCullMode>(Value.A);
		if (Get(Host::State::OutlineBlend, Value)) ReadBlend(Value, Out.Outline);
		if (Get(Host::State::OutlineStencil, Value) && Get(Host::State::OutlineStencilOps, Ops)) ReadStencil(Value, Ops, Out.Outline);
	}
	return true;
}
}

bool GetMaterialState(const FMaterialRenderProxy* Proxy, const ERHIFeatureLevel::Type FeatureLevel, FMaterialState& Out)
{
	const FMaterial* Material = Proxy ? Proxy->GetMaterialNoFallback(FeatureLevel) : nullptr;
	if (!Material)
	{
		return false;
	}
	const FMaterialRenderContext Context(Proxy, *Material, nullptr);
	return ReadMaterialState(*Material, [Proxy, &Context](const FName Name, FLinearColor& Value)
	{
		return Proxy->GetVectorValue(FHashedMaterialParameterInfo(Name), &Value, Context);
	}, Out);
}

FMeshProcessor::FMeshProcessor(
	const FScene* Scene, const ERHIFeatureLevel::Type FeatureLevel, const FSceneView* View, const EMeshPass InPass, const bool bInVelocityTarget, FMeshPassDrawListContext* DrawListContext)
	// The named constructor is the one the Renderer module exports.
	: FMeshPassProcessor(TEXT("lilToonCore"), Scene, FeatureLevel, View, DrawListContext)
	, Pass(InPass)
	, bVelocityTarget(bInVelocityTarget)
{
}

bool FMeshProcessor::WritesVelocity(const FMaterialState& State, const bool bOutline) const
{
	return bVelocityTarget && State.Class != ElilToonCoreClass::Blended && (bOutline || State.Class == ElilToonCoreClass::Late);
}

ERasterizerCullMode FMeshProcessor::GetCullMode(const ERasterizerCullMode MeshCullMode, const ElilToonCullMode Cull)
{
	switch (Cull)
	{
	case ElilToonCullMode::Off: return CM_None;
	case ElilToonCullMode::Front: return MeshCullMode == CM_CW ? CM_CCW : CM_CW;
	default: return MeshCullMode;
	}
}

void FMeshProcessor::SetState(const FMaterialState& State, const bool bOutline, FMeshPassProcessorRenderState& Out) const
{
	const FPassState& PassState = bOutline ? State.Outline : State.Surface;
	Out.SetBlendState(GetBlendState(PassState, State.Class == ElilToonCoreClass::Blended && !State.bFakeShadow, WritesVelocity(State, bOutline)));
	Out.SetDepthStencilState(GetDepthStencilState(PassState, !bOutline && State.Class == ElilToonCoreClass::Engine));
	Out.SetStencilRef(PassState.StencilRef);
}

void FMeshProcessor::AddDraw(const FDraw& Draw, const FDrawRange& Range)
{
	const FMaterialRenderProxy* MaterialProxy = Draw.Mesh->MaterialRenderProxy;
	const FMaterial* Material = MaterialProxy ? MaterialProxy->GetMaterialNoFallback(FeatureLevel) : nullptr;
	if (!Material || !Draw.Mesh->VertexFactory)
	{
		return;
	}
	if (Pass == EMeshPass::ShadowPages)
	{
		if (Draw.State.bReceivesShadow && Draw.State.Class == ElilToonCoreClass::Engine) TryDrawShadowPages(Draw, *MaterialProxy, *Material);
		return;
	}
	if (Draw.State.Surface.bEnabled && Range.Contains(GetDrawKey(Draw.State, false))) TryDraw(Draw, *MaterialProxy, *Material, false);
	if (Draw.State.Outline.bEnabled && Range.Contains(GetDrawKey(Draw.State, true))) TryDraw(Draw, *MaterialProxy, *Material, true);
}

bool FMeshProcessor::TryDrawShadowPages(const FDraw& Draw, const FMaterialRenderProxy& MaterialProxy, const FMaterial& Material)
{
	FMaterialShaderTypes Types;
	Types.AddShaderType<FlilToonCoreVS>(FlilToonCoreShader::FPermutationDomain().ToDimensionValueId());
	Types.AddShaderType<FlilToonCorePagesPS>(FlilToonCoreShader::FPermutationDomain().ToDimensionValueId());
	FMaterialShaders Shaders;
	if (!Material.TryGetShaders(Types, Draw.Mesh->VertexFactory->GetType(), Shaders))
	{
		return false;
	}
	TMeshProcessorShaders<FlilToonCoreVS, FlilToonCorePagesPS> PassShaders;
	Shaders.TryGetVertexShader(PassShaders.VertexShader);
	Shaders.TryGetPixelShader(PassShaders.PixelShader);
	FMeshPassProcessorRenderState RenderState;
	RenderState.SetBlendState(TStaticBlendState<>::GetRHI());
	RenderState.SetDepthStencilState(TStaticDepthStencilState<false, CF_Equal>::GetRHI());
	FlilToonCoreElementData ElementData;
	ElementData.InitializeMeshMaterialData(ViewIfDynamicMeshCommand, Draw.Proxy, *Draw.Mesh, Draw.StaticMeshId, false);
	BuildMeshDrawCommands(
		*Draw.Mesh, ~0ull, Draw.Proxy, MaterialProxy, Material, RenderState, PassShaders,
		FM_Solid, GetCullMode(Draw.Mesh->ReverseCulling ? CM_CCW : CM_CW, Draw.State.Surface.Cull),
		CalculateMeshStaticSortKey(PassShaders.VertexShader, PassShaders.PixelShader), EMeshPassFeatures::Default, ElementData);
	return true;
}

bool FMeshProcessor::TryDraw(const FDraw& Draw, const FMaterialRenderProxy& MaterialProxy, const FMaterial& Material, const bool bOutline)
{
	FlilToonCoreShader::FPermutationDomain Permutation;
	Permutation.Set<FlilToonCoreShader::FClass>(static_cast<int32>(Draw.State.Class));
	Permutation.Set<FlilToonCoreShader::FOutline>(bOutline);
	Permutation.Set<FlilToonCoreShader::FVelocity>(WritesVelocity(Draw.State, bOutline));
	FMaterialShaderTypes Types;
	Types.AddShaderType<FlilToonCoreVS>(Permutation.ToDimensionValueId());
	Types.AddShaderType<FlilToonCorePS>(Permutation.ToDimensionValueId());
	FMaterialShaders Shaders;
	if (!Material.TryGetShaders(Types, Draw.Mesh->VertexFactory->GetType(), Shaders))
	{
		return false;
	}
	TMeshProcessorShaders<FlilToonCoreVS, FlilToonCorePS> PassShaders;
	Shaders.TryGetVertexShader(PassShaders.VertexShader);
	Shaders.TryGetPixelShader(PassShaders.PixelShader);

	const FPassState& PassState = bOutline ? Draw.State.Outline : Draw.State.Surface;
	FMeshPassProcessorRenderState RenderState;
	SetState(Draw.State, bOutline, RenderState);

	const FMeshDrawingPolicyOverrideSettings Override = ComputeMeshOverrideSettings(*Draw.Mesh);
	const ERasterizerFillMode FillMode = ComputeMeshFillMode(Material, Override);
	// The mesh's own winding, mirrored scale included; the material's Two Sided flag is for the engine's passes.
	const ERasterizerCullMode Winding = Draw.Mesh->ReverseCulling ? CM_CCW : CM_CW;
	const ERasterizerCullMode CullMode = GetCullMode(Winding, PassState.Cull);

	FlilToonCoreElementData ElementData;
	ElementData.InitializeMeshMaterialData(ViewIfDynamicMeshCommand, Draw.Proxy, *Draw.Mesh, Draw.StaticMeshId, false);
	ElementData.LocalLightMask = Draw.LocalLightMask;

	FMeshDrawCommandSortKey SortKey;
	SortKey.PackedData = static_cast<uint64>(GetDrawKey(Draw.State, bOutline)) << 32 | Draw.Order;

	BuildMeshDrawCommands(
		*Draw.Mesh, ~0ull, Draw.Proxy, MaterialProxy, Material, RenderState, PassShaders,
		FillMode, CullMode, SortKey, EMeshPassFeatures::Default, ElementData);
	return true;
}

void FMeshProcessor::CollectPSOInitializers(
	const FSceneTexturesConfig& SceneTexturesConfig, const FMaterial& Material, const FPSOPrecacheVertexFactoryData& VertexFactory,
	const FPSOPrecacheParams& Params, TArray<FPSOPrecacheData>& OutInitializers)
{
	// The host materials' instances have static values of their own, so each has its own shader map and is its owner.
	const UMaterialInterface* Interface = Material.GetMaterialInterface();
	FMaterialState State;
	if (!Interface || Params.bDefaultMaterial || !ReadMaterialState(Material, [Interface](const FName Name, FLinearColor& Value)
		{
			return Interface->GetVectorParameterValue(FHashedMaterialParameterInfo(Name), Value);
		}, State))
	{
		return;
	}
	// Temporal anti-aliasing and motion blur add the velocity target; a project may turn either on at any time.
	for (const bool bVelocity : {true, false})
	{
		FMeshProcessor(nullptr, FeatureLevel, nullptr, Pass, bVelocity, nullptr)
			.CollectStates(SceneTexturesConfig, Material, State, VertexFactory, Params, OutInitializers);
	}
}

void FMeshProcessor::CollectStates(
	const FSceneTexturesConfig& SceneTexturesConfig, const FMaterial& Material, const FMaterialState& State,
	const FPSOPrecacheVertexFactoryData& VertexFactory, const FPSOPrecacheParams& Params, TArray<FPSOPrecacheData>& OutInitializers)
{
	FGraphicsPipelineRenderTargetsInfo Targets;
	Targets.NumSamples = 1;
	AddRenderTargetInfo(SceneTexturesConfig.ColorFormat, SceneTexturesConfig.ColorCreateFlags, Targets);
	if (bVelocityTarget)
	{
		// The engine does not export its velocity format; a wrong guess costs the precached state only.
		AddRenderTargetInfo(VelocityEncodeDepth(FStaticShaderPlatform(SceneTexturesConfig.ShaderPlatform)) ? PF_A16B16G16R16 : PF_G16R16,
			TexCreate_RenderTargetable | TexCreate_UAV | TexCreate_ShaderResource, Targets);
	}
	SetupDepthStencilInfo(PF_DepthStencil, SceneTexturesConfig.DepthCreateFlags, ERenderTargetLoadAction::ELoad,
		ERenderTargetLoadAction::ELoad, FExclusiveDepthStencil::DepthWrite_StencilWrite, Targets);
	for (const bool bOutline : {false, true})
	{
		const FPassState& PassState = bOutline ? State.Outline : State.Surface;
		if (!PassState.bEnabled)
		{
			continue;
		}
		FlilToonCoreShader::FPermutationDomain Permutation;
		Permutation.Set<FlilToonCoreShader::FClass>(static_cast<int32>(State.Class));
		Permutation.Set<FlilToonCoreShader::FOutline>(bOutline);
		Permutation.Set<FlilToonCoreShader::FVelocity>(WritesVelocity(State, bOutline));
		FMaterialShaderTypes Types;
		Types.AddShaderType<FlilToonCoreVS>(Permutation.ToDimensionValueId());
		Types.AddShaderType<FlilToonCorePS>(Permutation.ToDimensionValueId());
		FMaterialShaders Shaders;
		TMeshProcessorShaders<FlilToonCoreVS, FlilToonCorePS> PassShaders;
		if (!Material.TryGetShaders(Types, VertexFactory.VertexFactoryType, Shaders) ||
			!Shaders.TryGetVertexShader(PassShaders.VertexShader) || !Shaders.TryGetPixelShader(PassShaders.PixelShader))
		{
			continue;
		}
		FMeshPassProcessorRenderState RenderState;
		SetState(State, bOutline, RenderState);
		const ERasterizerCullMode Winding = Params.bReverseCulling ? CM_CCW : CM_CW;
		AddGraphicsPipelineStateInitializer(
			VertexFactory, Material, RenderState, Targets, PassShaders, FM_Solid, GetCullMode(Winding, PassState.Cull),
			static_cast<EPrimitiveType>(Params.PrimitiveType), EMeshPassFeatures::Default, true, OutInitializers);
	}
}

namespace
{
FRegisterPSOCollectorCreateFunction RegisterPSOCollector(
	[](const ERHIFeatureLevel::Type FeatureLevel) -> IPSOCollector*
	{
		return FeatureLevel >= ERHIFeatureLevel::SM6 ? new FMeshProcessor(nullptr, FeatureLevel, nullptr, EMeshPass::Color, true, nullptr) : nullptr;
	},
	EShadingPath::Deferred, TEXT("lilToonCore"));
}
}
