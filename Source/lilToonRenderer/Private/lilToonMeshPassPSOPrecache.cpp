#include "lilToonMeshPassProcessorInternal.h"
#include "lilToonPlatformSupport.h"
#include "lilToonDepthShaders.h"
#include "lilToonBaseShaders.h"
#include "lilToonFakeShadowShaders.h"
#include "lilToonFurShaders.h"
#include "lilToonOutlineShaders.h"
#include "lilToonRenderPassesInternal.h"

#include "PSOPrecacheMaterial.h"
#include "RHIStaticStates.h"
#include "SceneTexturesConfig.h"
#include "lilToonPSOPrecacheState.h"

namespace
{
constexpr ETextureCreateFlags GlilToonColorTargetFlags =
	TexCreate_RenderTargetable | TexCreate_ShaderResource;

constexpr uint32 GlilToonPrecacheSampleCounts[] = { 1u, 2u, 4u, 8u };
constexpr ERasterizerCullMode GlilToonPrecacheCullModes[] = { CM_None, CM_CW, CM_CCW };

enum class ElilToonCanonicalPass : uint8
{
	Opaque,
	OpaqueFused,
	Overlay,
	TransparentPre,
	Transparent,
	Depth,
	SceneShadowDepth,
	Receiver,
	FakeShadow,
	FurPre,
	Fur,
	Outline,
};

FExclusiveDepthStencil GetlilToonCanonicalDepthAccess(
	const ElilToonCanonicalPass Pass,
	const bool bMaterialWritesDepth = false)
{
	switch (Pass)
	{
	case ElilToonCanonicalPass::Opaque:
		return FExclusiveDepthStencil::DepthRead_StencilWrite;
	case ElilToonCanonicalPass::FakeShadow:
		return bMaterialWritesDepth
			? FExclusiveDepthStencil::DepthWrite_StencilWrite
			: FExclusiveDepthStencil::DepthRead_StencilWrite;
	case ElilToonCanonicalPass::OpaqueFused:
		return FExclusiveDepthStencil::DepthWrite_StencilWrite;
	case ElilToonCanonicalPass::Overlay:
	case ElilToonCanonicalPass::Outline:
		return lilToon::Renderer::Internal::GetlilToonMaterialControlledPassDepthAccess();
	case ElilToonCanonicalPass::Receiver:
		return FExclusiveDepthStencil::DepthWrite_StencilNop;
	case ElilToonCanonicalPass::TransparentPre:
	case ElilToonCanonicalPass::Transparent:
	case ElilToonCanonicalPass::Depth:
	case ElilToonCanonicalPass::SceneShadowDepth:
	case ElilToonCanonicalPass::FurPre:
	case ElilToonCanonicalPass::Fur:
	default:
		return FExclusiveDepthStencil::DepthWrite_StencilWrite;
	}
}

FlilToonBlendRenderParameters Make_lilToonBlendParameters(
	const FlilToonPSOPrecachePassState& State)
{
	FlilToonBlendRenderParameters Blend;
	Blend.SrcBlend = State.SrcBlend;
	Blend.DstBlend = State.DstBlend;
	Blend.SrcBlendAlpha = State.SrcBlendAlpha;
	Blend.DstBlendAlpha = State.DstBlendAlpha;
	Blend.BlendOp = State.BlendOp;
	Blend.BlendOpAlpha = State.BlendOpAlpha;
	return Blend;
}

FlilToonStencilRenderParameters Make_lilToonStencilParameters(
	const FlilToonPSOPrecachePassState& State)
{
	FlilToonStencilRenderParameters Stencil;
	Stencil.Ref = State.StencilRef;
	Stencil.ReadMask = State.StencilReadMask;
	Stencil.WriteMask = State.StencilWriteMask;
	Stencil.Compare = State.StencilCompare;
	Stencil.Pass = State.StencilPass;
	Stencil.Fail = State.StencilFail;
	Stencil.ZFail = State.StencilZFail;
	return Stencil;
}

bool Has_lilToonPrecachePass(
	const FlilToonPSOPrecacheState& State,
	const ElilToonMaterialPassMask Pass,
	const bool bDefaultFallback)
{
	return bDefaultFallback ||
		(State.PassMask & static_cast<uint16>(Pass)) != 0u;
}

ERasterizerCullMode Get_lilToonPrecacheCullMode(
	const ElilToonCanonicalPass Pass,
	const FlilToonPSOPrecacheState& MaterialState)
{
	const FlilToonPSOPrecachePassState* PassState = &MaterialState.Main;
	if (Pass == ElilToonCanonicalPass::TransparentPre && MaterialState.BlendMode != ElilToonBlendMode::Gem)
	{
		PassState = &MaterialState.Pre;
	}
	else if (Pass == ElilToonCanonicalPass::Outline)
	{
		PassState = &MaterialState.Outline;
	}
	else if (Pass == ElilToonCanonicalPass::Fur ||
		Pass == ElilToonCanonicalPass::FurPre)
	{
		PassState = &MaterialState.Fur;
	}


	return GetlilToonCullMode(PassState->CullMode);
}

FMeshPassProcessorRenderState Make_lilToonMaterialRenderState(
	const ElilToonCanonicalPass Pass,
	const FlilToonPSOPrecacheState& MaterialState,
	const bool bExpandedDebugLayout)
{
	FMeshPassProcessorRenderState DrawRenderState;
	const FlilToonPSOPrecachePassState& Main = MaterialState.Main;
	const FlilToonPSOPrecachePassState& Pre = MaterialState.Pre;
	const FlilToonPSOPrecachePassState& Outline = MaterialState.Outline;
	const FlilToonPSOPrecachePassState& Fur = MaterialState.Fur;

	switch (Pass)
	{
	case ElilToonCanonicalPass::Opaque:
	case ElilToonCanonicalPass::OpaqueFused:
		DrawRenderState.SetBlendState(GetlilToonOpaqueBlendState(
			Main.ColorMask,
			Main.bAlphaToMask != 0u,
			bExpandedDebugLayout));
		SetlilToonDepthStencilState(
			DrawRenderState,
			Pass == ElilToonCanonicalPass::OpaqueFused && Main.bZWrite != 0u,
			GetlilToonCompareFunction(Main.ZTest),
			Make_lilToonStencilParameters(Main));
		break;
	case ElilToonCanonicalPass::Overlay:
	case ElilToonCanonicalPass::Transparent:
		DrawRenderState.SetBlendState(GetlilToonBlendState(
			Main.ColorMask,
			Main.bAlphaToMask != 0u,
			Make_lilToonBlendParameters(Main),
			true,
			bExpandedDebugLayout,
			MaterialState.BlendMode == ElilToonBlendMode::Refraction || MaterialState.BlendMode == ElilToonBlendMode::RefractionBlur));
		SetlilToonDepthStencilState(
			DrawRenderState,
			Main.bZWrite != 0u,
			GetlilToonCompareFunction(Main.ZTest),
			Make_lilToonStencilParameters(Main));
		break;
	case ElilToonCanonicalPass::TransparentPre:
		if (MaterialState.BlendMode == ElilToonBlendMode::Gem)
		{
			DrawRenderState.SetBlendState(GetlilToonGemPreBlendState(Main.bAlphaToMask != 0u, bExpandedDebugLayout));
			SetlilToonDepthStencilState(DrawRenderState, Main.bZWrite != 0u,
				CF_DepthNearOrEqual, Make_lilToonStencilParameters(Main));
			break;
		}
		DrawRenderState.SetBlendState(GetlilToonBlendState(
			Pre.ColorMask,
			Pre.bAlphaToMask != 0u,
			Make_lilToonBlendParameters(Pre),
			false));
		SetlilToonDepthStencilState(
			DrawRenderState,
			Pre.bZWrite != 0u,
			GetlilToonCompareFunction(Pre.ZTest),
			Make_lilToonStencilParameters(Pre));
		break;
	case ElilToonCanonicalPass::Depth:
		DrawRenderState.SetBlendState(TStaticBlendState<CW_NONE>::GetRHI());
		SetlilToonDepthStencilState(
			DrawRenderState,
			Main.bZWrite != 0u,
			GetlilToonCompareFunction(Main.ZTest),
			Make_lilToonStencilParameters(Main));
		break;
	case ElilToonCanonicalPass::SceneShadowDepth:
		DrawRenderState.SetBlendState(TStaticBlendState<CW_NONE>::GetRHI());
		SetlilToonDepthStencilState(
			DrawRenderState,
			true,
			CF_DepthNearOrEqual,
			Make_lilToonStencilParameters(Main));
		break;
	case ElilToonCanonicalPass::Receiver:
		DrawRenderState.SetBlendState(TStaticBlendState<>::GetRHI());
		SetlilToonDepthStencilState(
			DrawRenderState,
			true,
			CF_DepthNearOrEqual,
			FlilToonStencilRenderParameters());
		break;
	case ElilToonCanonicalPass::Fur:
		DrawRenderState.SetBlendState(GetlilToonBlendState(
			Fur.ColorMask,
			Fur.bAlphaToMask != 0u,
			Make_lilToonBlendParameters(Fur),
			false));
		SetlilToonDepthStencilState(
			DrawRenderState,
			Fur.bZWrite != 0u,
			GetlilToonCompareFunction(Fur.ZTest),
			Make_lilToonStencilParameters(Fur));
		break;
	case ElilToonCanonicalPass::FurPre:
	{
		FlilToonBlendRenderParameters FurPreBlend;
		FurPreBlend.SrcBlend = ElilToonRenderBlendFactor::One;
		FurPreBlend.DstBlend = ElilToonRenderBlendFactor::Zero;
		FurPreBlend.SrcBlendAlpha = ElilToonRenderBlendFactor::One;
		FurPreBlend.DstBlendAlpha = ElilToonRenderBlendFactor::OneMinusSrcAlpha;
		FurPreBlend.BlendOp = ElilToonRenderBlendOperation::Add;
		FurPreBlend.BlendOpAlpha = ElilToonRenderBlendOperation::Add;
		DrawRenderState.SetBlendState(GetlilToonBlendState(
			Fur.ColorMask,
			true,
			FurPreBlend,
			false));
		SetlilToonDepthStencilState(
			DrawRenderState,
			true,
			GetlilToonCompareFunction(Fur.ZTest),
			Make_lilToonStencilParameters(Fur));
		break;
	}
	case ElilToonCanonicalPass::FakeShadow:
		DrawRenderState.SetBlendState(GetlilToonBlendState(
			Main.ColorMask,
			Main.bAlphaToMask != 0u,
			Make_lilToonBlendParameters(Main),
			false));
		SetlilToonDepthStencilState(
			DrawRenderState,
			lilToon::Renderer::Internal::ShouldFakeShadowWriteDepth(
				MaterialState.MaterialRole,
				Main.bZWrite != 0u),
			GetlilToonCompareFunction(Main.ZTest),
			Make_lilToonStencilParameters(Main));
		break;
	case ElilToonCanonicalPass::Outline:
	default:
		DrawRenderState.SetBlendState(GetlilToonBlendState(
			Outline.ColorMask,
			Outline.bAlphaToMask != 0u,
			Make_lilToonBlendParameters(Outline),
			Outline.bAlphaToMask != 0u && (MaterialState.BlendMode == ElilToonBlendMode::Cutout || MaterialState.BlendMode == ElilToonBlendMode::FurCutout)));
		SetlilToonDepthStencilState(
			DrawRenderState,
			Outline.bZWrite != 0u,
			GetlilToonCompareFunction(Outline.ZTest),
			Make_lilToonStencilParameters(Outline));
		break;
	}

	return DrawRenderState;
}

ETextureCreateFlags GetlilToonDepthTargetFlags(const FSceneTexturesConfig& SceneTexturesConfig)
{
	return SceneTexturesConfig.DepthCreateFlags |
		TexCreate_DepthStencilTargetable |
		TexCreate_ShaderResource;
}

FGraphicsPipelineRenderTargetsInfo Make_lilToonDepthTargets(
	const FSceneTexturesConfig& SceneTexturesConfig,
	const uint32 NumSamples,
	const FExclusiveDepthStencil DepthStencilAccess)
{
	FGraphicsPipelineRenderTargetsInfo RenderTargetsInfo;
	RenderTargetsInfo.NumSamples = NumSamples;
	SetupDepthStencilInfo(
		PF_DepthStencil,
		GetlilToonDepthTargetFlags(SceneTexturesConfig),
		ERenderTargetLoadAction::ELoad,
		ERenderTargetLoadAction::ELoad,
		DepthStencilAccess,
		RenderTargetsInfo);
	return RenderTargetsInfo;
}

FGraphicsPipelineRenderTargetsInfo Make_lilToonColorTargets(
	const FSceneTexturesConfig& SceneTexturesConfig,
	const uint32 NumSamples,
	const FExclusiveDepthStencil DepthStencilAccess)
{
	FGraphicsPipelineRenderTargetsInfo RenderTargetsInfo;
	RenderTargetsInfo.NumSamples = NumSamples;
	AddRenderTargetInfo(PF_FloatRGBA, GlilToonColorTargetFlags, RenderTargetsInfo);
	SetupDepthStencilInfo(
		PF_DepthStencil,
		GetlilToonDepthTargetFlags(SceneTexturesConfig),
		ERenderTargetLoadAction::ELoad,
		ERenderTargetLoadAction::ELoad,
		DepthStencilAccess,
		RenderTargetsInfo);
	return RenderTargetsInfo;
}

FGraphicsPipelineRenderTargetsInfo Make_lilToonBaseTargets(
	const FSceneTexturesConfig& SceneTexturesConfig,
	const uint32 NumSamples,
	const bool bExpandedDebugLayout,
	const bool bIncludeStencilMask,
	const FExclusiveDepthStencil DepthStencilAccess)
{
	check(!bExpandedDebugLayout || bIncludeStencilMask);
	FGraphicsPipelineRenderTargetsInfo RenderTargetsInfo;
	RenderTargetsInfo.NumSamples = NumSamples;
	AddRenderTargetInfo(PF_FloatRGBA, GlilToonColorTargetFlags, RenderTargetsInfo);
	if (bExpandedDebugLayout)
	{
		AddRenderTargetInfo(PF_FloatRGBA, GlilToonColorTargetFlags, RenderTargetsInfo);
		AddRenderTargetInfo(PF_R8G8, GlilToonColorTargetFlags, RenderTargetsInfo);
		for (int32 DebugTargetIndex = 0; DebugTargetIndex < 5; ++DebugTargetIndex)
		{
			AddRenderTargetInfo(PF_FloatRGBA, GlilToonColorTargetFlags, RenderTargetsInfo);
		}
	}
	else if (bIncludeStencilMask)
	{
		AddRenderTargetInfo(PF_R8G8, GlilToonColorTargetFlags, RenderTargetsInfo);
	}
	SetupDepthStencilInfo(
		PF_DepthStencil,
		GetlilToonDepthTargetFlags(SceneTexturesConfig),
		ERenderTargetLoadAction::ELoad,
		ERenderTargetLoadAction::ELoad,
		DepthStencilAccess,
		RenderTargetsInfo);
	return RenderTargetsInfo;
}

FGraphicsPipelineRenderTargetsInfo Make_lilToonReceiverTargets(
	const FSceneTexturesConfig& SceneTexturesConfig)
{
	FGraphicsPipelineRenderTargetsInfo RenderTargetsInfo;
	RenderTargetsInfo.NumSamples = 1;
	AddRenderTargetInfo(PF_G16R16F, GlilToonColorTargetFlags, RenderTargetsInfo);
	AddRenderTargetInfo(PF_R8_UINT, GlilToonColorTargetFlags, RenderTargetsInfo);
	SetupDepthStencilInfo(
		PF_DepthStencil,
		GetlilToonDepthTargetFlags(SceneTexturesConfig),
		ERenderTargetLoadAction::ELoad,
		ERenderTargetLoadAction::ENoAction,
		FExclusiveDepthStencil::DepthWrite_StencilNop,
		RenderTargetsInfo);
	return RenderTargetsInfo;
}

class FlilToonMeshPassPSOCollector final : public IPSOCollector
{
public:
	explicit FlilToonMeshPassPSOCollector(const ERHIFeatureLevel::Type InFeatureLevel)
		: IPSOCollector(FPSOCollectorCreateManager::GetIndex(
			GetFeatureLevelShadingPath(InFeatureLevel),
			GlilToonMeshPassPSOCollectorName))
		, FeatureLevel(InFeatureLevel)
	{
	}

	virtual void CollectPSOInitializers(
		const FSceneTexturesConfig& SceneTexturesConfig,
		const FMaterial& Material,
		const FPSOPrecacheVertexFactoryData& VertexFactoryData,
		const FPSOPrecacheParams& PreCacheParams,
		TArray<FPSOPrecacheData>& PSOInitializers) override;

private:
	template <typename PassShadersType>
	void AddPSOForCullModes(
		const FPSOPrecacheVertexFactoryData& VertexFactoryData,
		const FMaterial& Material,
		const FPSOPrecacheParams& PreCacheParams,
		const ElilToonCanonicalPass Pass,
		const FMeshPassProcessorRenderState& DrawRenderState,
		const FGraphicsPipelineRenderTargetsInfo& RenderTargetsInfo,
		const PassShadersType& PassShaders,
		const ERasterizerFillMode MeshFillMode,
		TArray<FPSOPrecacheData>& PSOInitializers,
		bool bZeroBias = false) const
	{
		const ERasterizerCullMode ExactCullMode =
			Get_lilToonPrecacheCullMode(Pass, MaterialState);
		const ERasterizerCullMode OrderedCullModes[] = {
			ExactCullMode,
			GlilToonPrecacheCullModes[0],
			GlilToonPrecacheCullModes[1],
			GlilToonPrecacheCullModes[2],
		};
		for (int32 CullModeIndex = 0; CullModeIndex < UE_ARRAY_COUNT(OrderedCullModes); ++CullModeIndex)
		{
			const ERasterizerCullMode MeshCullMode = OrderedCullModes[CullModeIndex];
			bool bAlreadyAdded = false;
			for (int32 PriorIndex = 0; PriorIndex < CullModeIndex; ++PriorIndex)
			{
				bAlreadyAdded |= OrderedCullModes[PriorIndex] == MeshCullMode;
			}
			if (bAlreadyAdded)
			{
				continue;
			}
			const int32 FirstAddedPSOIndex = PSOInitializers.Num();
			FMeshPassProcessor::AddGraphicsPipelineStateInitializer(
				VertexFactoryData,
				Material,
				DrawRenderState,
				RenderTargetsInfo,
				PassShaders,
				MeshFillMode,
				MeshCullMode,
				static_cast<EPrimitiveType>(PreCacheParams.PrimitiveType),
				EMeshPassFeatures::Default,
				ESubpassHint::None,
				0,
				true,
				PSOCollectorIndex,
				PSOInitializers);
			const bool bFurPass = Pass == ElilToonCanonicalPass::Fur || Pass == ElilToonCanonicalPass::FurPre;
			const bool bOutlinePass = Pass == ElilToonCanonicalPass::Outline;
			const bool bPrePass = Pass == ElilToonCanonicalPass::TransparentPre;
			const bool bGemPre = bPrePass && MaterialState.BlendMode == ElilToonBlendMode::Gem;
			const float OffsetFactor = bZeroBias || bGemPre ? 0.0f : bFurPass ? MaterialState.FurOffsetFactor :
				bOutlinePass ? MaterialState.OutlineOffsetFactor : bPrePass ? MaterialState.PreOffsetFactor : MaterialState.MainOffsetFactor;
			const float OffsetUnits = bZeroBias || bGemPre ? 0.0f : bFurPass ? MaterialState.FurOffsetUnits :
				bOutlinePass ? MaterialState.OutlineOffsetUnits : bPrePass ? MaterialState.PreOffsetUnits : MaterialState.MainOffsetUnits;
			{
				for (int32 AddedPSOIndex = FirstAddedPSOIndex;
					AddedPSOIndex < PSOInitializers.Num();
					++AddedPSOIndex)
				{
					FPSOPrecacheData& AddedPSO = PSOInitializers[AddedPSOIndex];
					if (AddedPSO.Type == FPSOPrecacheData::EType::Graphics &&
						AddedPSO.GraphicsPSOInitializer.RasterizerState)
					{
						AddedPSO.GraphicsPSOInitializer.RasterizerState =
							GetlilToonRasterizerState(
								MeshFillMode,
								MeshCullMode,
								OffsetFactor,
								OffsetUnits,
								!bFurPass || MaterialState.bFurZClip != 0u);
						AddedPSO.GraphicsPSOInitializer.StatePrecachePSOHash =
							RHIComputeStatePrecachePSOHash(
								AddedPSO.GraphicsPSOInitializer);
					}
				}
			}
			const int32 EndAddedPSOIndex = PSOInitializers.Num();
			for (int32 Index = FirstAddedPSOIndex; Index < EndAddedPSOIndex; ++Index)
			{
				FPSOPrecacheData ReferencePSO = PSOInitializers[Index];
				if (Pass == ElilToonCanonicalPass::SceneShadowDepth &&
					ReferencePSO.Type == FPSOPrecacheData::EType::Graphics)
				{
					const float SlopeBiases[2] = {1.0f, 1.5f};
					const float ConstBiases[2] = {1.0f, 1.0f};
					for (int32 BiasIdx = 0; BiasIdx < 2; ++BiasIdx)
					{
						FPSOPrecacheData ShadowPSO = ReferencePSO;
						ShadowPSO.GraphicsPSOInitializer.RasterizerState = GetlilToonRasterizerState(
							MeshFillMode, MeshCullMode, SlopeBiases[BiasIdx], ConstBiases[BiasIdx], true);
						ShadowPSO.GraphicsPSOInitializer.StatePrecachePSOHash = RHIComputeStatePrecachePSOHash(ShadowPSO.GraphicsPSOInitializer);
						PSOInitializers.Add(MoveTemp(ShadowPSO));
					}
				}
				if (ReferencePSO.Type == FPSOPrecacheData::EType::Graphics &&
					ReferencePSO.GraphicsPSOInitializer.RenderTargetFormats[0] == PF_FloatRGBA)
				{
					ReferencePSO.GraphicsPSOInitializer.RenderTargetFormats[0] = PF_A32B32G32R32F;
					ReferencePSO.GraphicsPSOInitializer.StatePrecachePSOHash = RHIComputeStatePrecachePSOHash(ReferencePSO.GraphicsPSOInitializer);
					PSOInitializers.Add(MoveTemp(ReferencePSO));
				}
			}
		}
	}

	// The receive mask of the ambient occlusion: an R8 target over the read-only lilToon depth, depth test for equality.
	template <typename PassShadersType>
	void AddAmbientOcclusionReceivePSOs(
		const FSceneTexturesConfig& SceneTexturesConfig,
		const FPSOPrecacheVertexFactoryData& VertexFactoryData,
		const FMaterial& Material,
		const FPSOPrecacheParams& PreCacheParams,
		const PassShadersType& PassShaders,
		const ERasterizerFillMode MeshFillMode,
		const ERasterizerCullMode MeshCullMode,
		const float OffsetFactor,
		const float OffsetUnits,
		const bool bDepthClip,
		TArray<FPSOPrecacheData>& PSOInitializers) const
	{
		FMeshPassProcessorRenderState DrawRenderState;
		DrawRenderState.SetBlendState(TStaticBlendState<>::GetRHI());
		DrawRenderState.SetDepthStencilState(TStaticDepthStencilState<false, CF_Equal>::GetRHI());
		for (const uint32 NumSamples : GlilToonPrecacheSampleCounts)
		{
			FGraphicsPipelineRenderTargetsInfo RenderTargetsInfo;
			RenderTargetsInfo.NumSamples = NumSamples;
			AddRenderTargetInfo(PF_R8, GlilToonColorTargetFlags, RenderTargetsInfo);
			SetupDepthStencilInfo(
				PF_DepthStencil,
				GetlilToonDepthTargetFlags(SceneTexturesConfig),
				ERenderTargetLoadAction::ELoad,
				ERenderTargetLoadAction::ENoAction,
				FExclusiveDepthStencil::DepthRead_StencilNop,
				RenderTargetsInfo);
			const int32 FirstAddedPSOIndex = PSOInitializers.Num();
			FMeshPassProcessor::AddGraphicsPipelineStateInitializer(
				VertexFactoryData,
				Material,
				DrawRenderState,
				RenderTargetsInfo,
				PassShaders,
				MeshFillMode,
				MeshCullMode,
				static_cast<EPrimitiveType>(PreCacheParams.PrimitiveType),
				EMeshPassFeatures::Default,
				ESubpassHint::None,
				0,
				true,
				PSOCollectorIndex,
				PSOInitializers);
			for (int32 AddedPSOIndex = FirstAddedPSOIndex; AddedPSOIndex < PSOInitializers.Num(); ++AddedPSOIndex)
			{
				FPSOPrecacheData& AddedPSO = PSOInitializers[AddedPSOIndex];
				if (AddedPSO.Type == FPSOPrecacheData::EType::Graphics &&
					AddedPSO.GraphicsPSOInitializer.RasterizerState)
				{
					AddedPSO.GraphicsPSOInitializer.RasterizerState =
						GetlilToonRasterizerState(MeshFillMode, MeshCullMode, OffsetFactor, OffsetUnits, bDepthClip);
					AddedPSO.GraphicsPSOInitializer.StatePrecachePSOHash =
						RHIComputeStatePrecachePSOHash(AddedPSO.GraphicsPSOInitializer);
				}
			}
		}
	}

	void CollectTemporalPSOs(const FSceneTexturesConfig& SceneTexturesConfig, const FMaterial& Material,
		const FPSOPrecacheVertexFactoryData& VertexFactoryData, const FPSOPrecacheParams& PreCacheParams,
		ERasterizerFillMode MeshFillMode, TArray<FPSOPrecacheData>& PSOInitializers) const;

	void CollectBasePassPSOs(
		const FSceneTexturesConfig& SceneTexturesConfig,
		const FMaterial& Material,
		const FPSOPrecacheVertexFactoryData& VertexFactoryData,
		const FPSOPrecacheParams& PreCacheParams,
		ERasterizerFillMode MeshFillMode,
		TArray<FPSOPrecacheData>& PSOInitializers) const;
	void CollectDepthPassPSOs(
		const FSceneTexturesConfig& SceneTexturesConfig,
		const FMaterial& Material,
		const FPSOPrecacheVertexFactoryData& VertexFactoryData,
		const FPSOPrecacheParams& PreCacheParams,
		ERasterizerFillMode MeshFillMode,
		TArray<FPSOPrecacheData>& PSOInitializers) const;
	void CollectAuxiliaryPassPSOs(
		const FSceneTexturesConfig& SceneTexturesConfig,
		const FMaterial& Material,
		const FPSOPrecacheVertexFactoryData& VertexFactoryData,
		const FPSOPrecacheParams& PreCacheParams,
		ERasterizerFillMode MeshFillMode,
		TArray<FPSOPrecacheData>& PSOInitializers) const;

	ERHIFeatureLevel::Type FeatureLevel;
	FlilToonPSOPrecacheState MaterialState;
	bool bDefaultStateFallback = false;
};

void FlilToonMeshPassPSOCollector::CollectPSOInitializers(
	const FSceneTexturesConfig& SceneTexturesConfig,
	const FMaterial& Material,
	const FPSOPrecacheVertexFactoryData& VertexFactoryData,
	const FPSOPrecacheParams& PreCacheParams,
	TArray<FPSOPrecacheData>& PSOInitializers)
{
	const bool bDedicatedlilToonHostRequest =
		PreCacheParams.bDefaultMaterial &&
		(PreCacheParams.bSkinnedMesh ||
		 PreCacheParams.Unused != lilToon::PSOPrecacheState::DefaultStateId) &&
		!PreCacheParams.bRenderInMainPass &&
		!PreCacheParams.bRenderInDepthPass &&
		!PreCacheParams.bCastShadow &&
		!PreCacheParams.bRenderCustomDepth &&
		!PreCacheParams.bAffectDynamicIndirectLighting;
	if (!lilToon::Platform::SupportsDedicatedRendering(GShaderPlatformForFeatureLevel[FeatureLevel]) ||
		!bDedicatedlilToonHostRequest ||
		!Material.IsDefaultMaterial() ||
		Material.GetMaterialDomain() != MD_Surface ||
		!IslilToonSupportedVertexFactory(VertexFactoryData.VertexFactoryType))
	{
		return;
	}

	bDefaultStateFallback = PreCacheParams.Unused == lilToon::PSOPrecacheState::DefaultStateId;
	if (!lilToon::PSOPrecacheState::Find(
		static_cast<uint16>(PreCacheParams.Unused),
		MaterialState))
	{
		return;
	}

	const FMeshPassProcessor::FMeshDrawingPolicyOverrideSettings OverrideSettings =
		FMeshPassProcessor::ComputeMeshOverrideSettings(PreCacheParams);
	const ERasterizerFillMode MeshFillMode =
		FMeshPassProcessor::ComputeMeshFillMode(Material, OverrideSettings);

	CollectTemporalPSOs(SceneTexturesConfig, Material, VertexFactoryData, PreCacheParams, MeshFillMode, PSOInitializers);
	CollectBasePassPSOs(
		SceneTexturesConfig,
		Material,
		VertexFactoryData,
		PreCacheParams,
		MeshFillMode,
		PSOInitializers);
	CollectDepthPassPSOs(
		SceneTexturesConfig,
		Material,
		VertexFactoryData,
		PreCacheParams,
		MeshFillMode,
		PSOInitializers);
	CollectAuxiliaryPassPSOs(
		SceneTexturesConfig,
		Material,
		VertexFactoryData,
		PreCacheParams,
		MeshFillMode,
		PSOInitializers);
}

void FlilToonMeshPassPSOCollector::CollectBasePassPSOs(
	const FSceneTexturesConfig& SceneTexturesConfig,
	const FMaterial& Material,
	const FPSOPrecacheVertexFactoryData& VertexFactoryData,
	const FPSOPrecacheParams& PreCacheParams,
	const ERasterizerFillMode MeshFillMode,
	TArray<FPSOPrecacheData>& PSOInitializers) const
{
	const bool bUseTessellation = MaterialState.bTessellation != 0u &&
		lilToon::Platform::SupportsGeometryRendering(GShaderPlatformForFeatureLevel[FeatureLevel]);
	struct FlilToonBasePassPrecacheEntry
	{
		ElilToonCanonicalPass Pass;
		ElilToonMaterialPassMask PassMask;
	};
	constexpr FlilToonBasePassPrecacheEntry BasePasses[] = {
		{ ElilToonCanonicalPass::Opaque, ElilToonMaterialPassMask::Opaque },
		{ ElilToonCanonicalPass::OpaqueFused, ElilToonMaterialPassMask::Opaque },
		{ ElilToonCanonicalPass::Overlay, ElilToonMaterialPassMask::Overlay },
		{ ElilToonCanonicalPass::TransparentPre, ElilToonMaterialPassMask::TransparentPre },
		{ ElilToonCanonicalPass::Transparent, ElilToonMaterialPassMask::Transparent },
	};

	for (int32 FamilyIndex = 0; FamilyIndex < 4; ++FamilyIndex)
	{
		const ElilToonShaderFamily ShaderFamily = static_cast<ElilToonShaderFamily>(FamilyIndex);
		if (MaterialState.ShaderProfile == ElilToonShaderProfile::Lite &&
			ShaderFamily != ElilToonShaderFamily::Normal)
		{
			continue;
		}
		for (int32 TierIndex = 0; TierIndex < 3; ++TierIndex)
		{
			const ElilToonShaderTier ShaderTier = static_cast<ElilToonShaderTier>(TierIndex);
			if (MaterialState.ShaderProfile == ElilToonShaderProfile::Lite &&
				ShaderTier != ElilToonShaderTier::Standard)
			{
				continue;
			}
			if (ShaderFamily != ElilToonShaderFamily::Normal &&
				ShaderTier != ElilToonShaderTier::Full)
			{
				continue;
			}

			for (const bool bUseInlineRayTracingSceneShadow : { false, true })
			{
				if (bUseInlineRayTracingSceneShadow &&
					!lilToon::Platform::AllowsRayTracing(GShaderPlatformForFeatureLevel[FeatureLevel]))
				{
					continue;
				}
				for (const bool bWriteDebugOutputs : { false, true })
				{
					if (bWriteDebugOutputs &&
						MaterialState.ShaderProfile != ElilToonShaderProfile::Lite &&
						ShaderTier != ElilToonShaderTier::Full)
					{
						continue;
					}

					TMeshProcessorShaders<FlilToonBaseVS, FlilToonBasePS, FlilToonBaseGS> PassShaders;
					if (!GetlilToonBasePassShaders(
						Material,
						VertexFactoryData.VertexFactoryType,
						ShaderFamily,
						ShaderTier,
						MaterialState.ShaderProfile,
						bUseInlineRayTracingSceneShadow,
						bWriteDebugOutputs,
						MaterialState.MaterialRole == ElilToonMaterialRole::Surface &&
							MaterialState.BlendMode == ElilToonBlendMode::FurCutout,
						bUseTessellation,
						PassShaders.VertexShader,
						PassShaders.GeometryShader,
						PassShaders.PixelShader))
					{
						continue;
					}

					for (const FlilToonBasePassPrecacheEntry& BasePass : BasePasses)
					{
						if (!Has_lilToonPrecachePass(
							MaterialState,
							BasePass.PassMask,
							bDefaultStateFallback))
						{
							continue;
						}
						const ElilToonCanonicalPass Pass = BasePass.Pass;
						const FMeshPassProcessorRenderState DrawRenderState =
							Make_lilToonMaterialRenderState(
								Pass,
								MaterialState,
								bWriteDebugOutputs);
						const FExclusiveDepthStencil DepthStencilAccess =
							GetlilToonCanonicalDepthAccess(Pass);
						for (const uint32 NumSamples : GlilToonPrecacheSampleCounts)
						{
							// The compact pixel shader serves both the normal color-only
							// layout and the Color + Mask diagnostic layout.
							for (const bool bIncludeStencilMask : { false, true })
							{
								if (bWriteDebugOutputs && !bIncludeStencilMask)
								{
									continue;
								}

								const FGraphicsPipelineRenderTargetsInfo RenderTargetsInfo =
									Make_lilToonBaseTargets(
										SceneTexturesConfig,
										NumSamples,
										bWriteDebugOutputs,
										bIncludeStencilMask,
										DepthStencilAccess);
								AddPSOForCullModes(
									VertexFactoryData,
									Material,
									PreCacheParams,
									Pass,
									DrawRenderState,
									RenderTargetsInfo,
									PassShaders,
									MeshFillMode,
									PSOInitializers);
								if (ShaderFamily == ElilToonShaderFamily::RefractionBlur && Pass == ElilToonCanonicalPass::Transparent)
								{
									// The anonymous GrabPass follows a separate opaque horizontal blur draw.
									FMeshPassProcessorRenderState BlurState = DrawRenderState;
									BlurState.SetBlendState(GetlilToonOpaqueBlendState(15, MaterialState.Main.bAlphaToMask != 0u, bWriteDebugOutputs));
									auto Stencil = Make_lilToonStencilParameters(MaterialState.Main);
									Stencil.ReadMask = 255;
									Stencil.WriteMask = 255;
									SetlilToonDepthStencilState(BlurState, MaterialState.Main.bZWrite != 0u,
										GetlilToonCompareFunction(MaterialState.Main.ZTest), Stencil);
									AddPSOForCullModes(VertexFactoryData, Material, PreCacheParams, Pass,
										BlurState, RenderTargetsInfo, PassShaders, MeshFillMode, PSOInitializers, true);
								}
							}
						}
					}
				}
			}
		}
	}

	TMeshProcessorShaders<FlilToonDepthVS, FlilToonBasePS, FlilToonDepthGS> ReceiverPassShaders;
	if (Has_lilToonPrecachePass(
		MaterialState,
		ElilToonMaterialPassMask::RayTracedSoftReceiver,
		bDefaultStateFallback) &&
		GetlilToonRayTracedSoftReceiverPassShaders(
		Material,
		VertexFactoryData.VertexFactoryType,
		bUseTessellation,
		ReceiverPassShaders.VertexShader,
		ReceiverPassShaders.GeometryShader,
		ReceiverPassShaders.PixelShader))
	{
		const FMeshPassProcessorRenderState DrawRenderState =
			Make_lilToonMaterialRenderState(
				ElilToonCanonicalPass::Receiver,
				MaterialState,
				false);
		const FGraphicsPipelineRenderTargetsInfo RenderTargetsInfo =
			Make_lilToonReceiverTargets(SceneTexturesConfig);
		AddPSOForCullModes(
			VertexFactoryData,
			Material,
			PreCacheParams,
			ElilToonCanonicalPass::Receiver,
			DrawRenderState,
			RenderTargetsInfo,
			ReceiverPassShaders,
			MeshFillMode,
			PSOInitializers);
	}
}

void FlilToonMeshPassPSOCollector::CollectDepthPassPSOs(
	const FSceneTexturesConfig& SceneTexturesConfig,
	const FMaterial& Material,
	const FPSOPrecacheVertexFactoryData& VertexFactoryData,
	const FPSOPrecacheParams& PreCacheParams,
	const ERasterizerFillMode MeshFillMode,
	TArray<FPSOPrecacheData>& PSOInitializers) const
{
	const bool bUseTessellation = MaterialState.bTessellation != 0u &&
		lilToon::Platform::SupportsGeometryRendering(GShaderPlatformForFeatureLevel[FeatureLevel]);
	struct FlilToonDepthPassPrecacheEntry
	{
		ElilToonCanonicalPass Pass;
		ElilToonMaterialPassMask PassMask;
	};
	constexpr FlilToonDepthPassPrecacheEntry DepthPasses[] = {
		{ ElilToonCanonicalPass::Depth, ElilToonMaterialPassMask::Depth },
		{ ElilToonCanonicalPass::SceneShadowDepth, ElilToonMaterialPassMask::SceneShadowDepth },
	};

	if (MaterialState.bAmbientOcclusionReceiveMask != 0u)
	{
		// The surface draw of the receive mask: the prepass vertex stage, both faces, the main pass's rasterizer bias.
		TMeshProcessorShaders<FlilToonDepthVS, FlilToonAmbientOcclusionReceivePS, FlilToonDepthGS> MaskPassShaders;
		if (GetlilToonAmbientOcclusionReceivePassShaders(
			Material,
			VertexFactoryData.VertexFactoryType,
			bUseTessellation,
			MaskPassShaders.VertexShader,
			MaskPassShaders.GeometryShader,
			MaskPassShaders.PixelShader))
		{
			AddAmbientOcclusionReceivePSOs(
				SceneTexturesConfig,
				VertexFactoryData,
				Material,
				PreCacheParams,
				MaskPassShaders,
				MeshFillMode,
				CM_None,
				MaterialState.MainOffsetFactor,
				MaterialState.MainOffsetUnits,
				true,
				PSOInitializers);
		}
	}

	for (const FlilToonDepthPassPrecacheEntry& DepthPass : DepthPasses)
	{
		if (!Has_lilToonPrecachePass(
			MaterialState,
			DepthPass.PassMask,
			bDefaultStateFallback))
		{
			continue;
		}
		const FMeshPassProcessorRenderState DrawRenderState =
			Make_lilToonMaterialRenderState(DepthPass.Pass, MaterialState, false);
		// Both passes draw lil_pass_shadowcaster_gem.ush; only the vertex stage differs.
		TMeshProcessorShaders<FlilToonDepthVS, FlilToonBasePS, FlilToonDepthGS> PassShaders;
		if (!GetlilToonGemShadowPassShaders(
			Material,
			VertexFactoryData.VertexFactoryType,
			bUseTessellation,
			DepthPass.Pass == ElilToonCanonicalPass::SceneShadowDepth,
			PassShaders.VertexShader,
			PassShaders.GeometryShader,
			PassShaders.PixelShader))
		{
			continue;
		}

		for (const uint32 NumSamples : GlilToonPrecacheSampleCounts)
		{
			const FGraphicsPipelineRenderTargetsInfo RenderTargetsInfo =
				Make_lilToonDepthTargets(
					SceneTexturesConfig,
					NumSamples,
					FExclusiveDepthStencil::DepthWrite_StencilWrite);
			AddPSOForCullModes(
				VertexFactoryData,
				Material,
				PreCacheParams,
				DepthPass.Pass,
				DrawRenderState,
				RenderTargetsInfo,
				PassShaders,
				MeshFillMode,
				PSOInitializers);

			if (DepthPass.Pass != ElilToonCanonicalPass::Depth ||
				!lilToon::Platform::AllowsEarlySceneDepth(GShaderPlatformForFeatureLevel[FeatureLevel]))
			{
				continue;
			}
			// The early scene depth candidate draws the same shaders with its own states.
			for (const ElilToonEarlySceneDepthDraw Draw : {
				ElilToonEarlySceneDepthDraw::Occluder,
				ElilToonEarlySceneDepthDraw::MarkingOccluder,
				ElilToonEarlySceneDepthDraw::UnmarkedOccluder,
				ElilToonEarlySceneDepthDraw::Hazard })
			{
				FMeshPassProcessorRenderState EarlyRenderState = DrawRenderState;
				SetlilToonEarlySceneDepthDrawState(EarlyRenderState, Draw);
				AddPSOForCullModes(
					VertexFactoryData,
					Material,
					PreCacheParams,
					DepthPass.Pass,
					EarlyRenderState,
					Make_lilToonDepthTargets(
						SceneTexturesConfig,
						NumSamples,
						GetlilToonEarlySceneDepthDrawAccess(Draw)),
					PassShaders,
					MeshFillMode,
					PSOInitializers);
			}
		}
	}
}

void FlilToonMeshPassPSOCollector::CollectAuxiliaryPassPSOs(
	const FSceneTexturesConfig& SceneTexturesConfig,
	const FMaterial& Material,
	const FPSOPrecacheVertexFactoryData& VertexFactoryData,
	const FPSOPrecacheParams& PreCacheParams,
	const ERasterizerFillMode MeshFillMode,
	TArray<FPSOPrecacheData>& PSOInitializers) const
{
	const bool bUseTessellation = MaterialState.bTessellation != 0u &&
		lilToon::Platform::SupportsGeometryRendering(GShaderPlatformForFeatureLevel[FeatureLevel]);
	if (Has_lilToonPrecachePass(
		MaterialState,
		ElilToonMaterialPassMask::FakeShadow,
		bDefaultStateFallback))
	{
		TMeshProcessorShaders<FlilToonFakeShadowVS, FlilToonFakeShadowPS> PassShaders;
		if (GetlilToonFakeShadowPassShaders(
			Material,
			VertexFactoryData.VertexFactoryType,
			PassShaders.VertexShader,
			PassShaders.PixelShader))
		{
			const FMeshPassProcessorRenderState DrawRenderState =
				Make_lilToonMaterialRenderState(
					ElilToonCanonicalPass::FakeShadow,
					MaterialState,
					false);
			for (const uint32 NumSamples : GlilToonPrecacheSampleCounts)
			{
				const FGraphicsPipelineRenderTargetsInfo RenderTargetsInfo =
					Make_lilToonColorTargets(
						SceneTexturesConfig,
						NumSamples,
						GetlilToonCanonicalDepthAccess(
							ElilToonCanonicalPass::FakeShadow,
							lilToon::Renderer::Internal::ShouldFakeShadowWriteDepth(
								MaterialState.MaterialRole,
								MaterialState.Main.bZWrite != 0u)));
				AddPSOForCullModes(
					VertexFactoryData,
					Material,
					PreCacheParams,
					ElilToonCanonicalPass::FakeShadow,
					DrawRenderState,
					RenderTargetsInfo,
					PassShaders,
					MeshFillMode,
					PSOInitializers);
			}
		}
	}

	for (const TPair<ElilToonCanonicalPass, ElilToonMaterialPassMask>& FurPass : {
		TPair<ElilToonCanonicalPass, ElilToonMaterialPassMask>(
			ElilToonCanonicalPass::FurPre,
			ElilToonMaterialPassMask::FurPre),
		TPair<ElilToonCanonicalPass, ElilToonMaterialPassMask>(
			ElilToonCanonicalPass::Fur,
			ElilToonMaterialPassMask::Fur) })
	{
		if (!Has_lilToonPrecachePass(
			MaterialState,
			FurPass.Value,
			bDefaultStateFallback))
		{
			continue;
		}
		const bool bPrePass = FurPass.Key == ElilToonCanonicalPass::FurPre;
		TMeshProcessorShaders<FlilToonFurVS, FlilToonFurPS, FlilToonFurGS> PassShaders;
		if (lilToon::Platform::SupportsGeometryRendering(GShaderPlatformForFeatureLevel[FeatureLevel]) && GetlilToonFurPassShaders(
			Material,
			VertexFactoryData.VertexFactoryType,
			bPrePass,
			MaterialState.bFurZClip != 0u,
			PassShaders.VertexShader,
			PassShaders.GeometryShader,
			PassShaders.PixelShader))
		{
			const FMeshPassProcessorRenderState DrawRenderState =
				Make_lilToonMaterialRenderState(
					FurPass.Key,
					MaterialState,
					false);
			for (const uint32 NumSamples : GlilToonPrecacheSampleCounts)
			{
				const FGraphicsPipelineRenderTargetsInfo RenderTargetsInfo =
					Make_lilToonColorTargets(
						SceneTexturesConfig,
						NumSamples,
						GetlilToonCanonicalDepthAccess(
							FurPass.Key));
				AddPSOForCullModes(
					VertexFactoryData,
					Material,
					PreCacheParams,
					FurPass.Key,
					DrawRenderState,
					RenderTargetsInfo,
					PassShaders,
					MeshFillMode,
					PSOInitializers);
			}
			// The shell draw of the receive mask: the vertex stages, cull modes and rasterizer state of the shells.
			TMeshProcessorShaders<FlilToonFurVS, FlilToonAmbientOcclusionReceivePS, FlilToonFurGS> MaskPassShaders;
			if (MaterialState.bAmbientOcclusionReceiveMask != 0u &&
				GetlilToonAmbientOcclusionReceivePixelShader(Material, VertexFactoryData.VertexFactoryType, MaskPassShaders.PixelShader))
			{
				MaskPassShaders.VertexShader = PassShaders.VertexShader;
				MaskPassShaders.GeometryShader = PassShaders.GeometryShader;
				for (const ERasterizerCullMode MeshCullMode : GlilToonPrecacheCullModes)
				{
					AddAmbientOcclusionReceivePSOs(
						SceneTexturesConfig,
						VertexFactoryData,
						Material,
						PreCacheParams,
						MaskPassShaders,
						MeshFillMode,
						MeshCullMode,
						MaterialState.FurOffsetFactor,
						MaterialState.FurOffsetUnits,
						MaterialState.bFurZClip != 0u,
						PSOInitializers);
				}
			}
		}
	}

	if (!Has_lilToonPrecachePass(
		MaterialState,
		ElilToonMaterialPassMask::Outline,
		bDefaultStateFallback))
	{
		return;
	}

	if (MaterialState.bAmbientOcclusionReceiveMask != 0u)
	{
		// The outline draw of the receive mask: the outline's vertex stage, cull modes and rasterizer bias.
		TMeshProcessorShaders<FlilToonOutlineVS, FlilToonOutlinePS, FlilToonOutlineGS> OutlinePassShaders;
		TMeshProcessorShaders<FlilToonOutlineVS, FlilToonAmbientOcclusionReceivePS, FlilToonOutlineGS> MaskPassShaders;
		if (GetlilToonOutlinePassShaders(
				Material,
				VertexFactoryData.VertexFactoryType,
				MaterialState.ShaderProfile,
				MaterialState.bOutlineDeleteMesh != 0u,
				false,
				false,
				bUseTessellation,
				OutlinePassShaders.VertexShader,
				OutlinePassShaders.GeometryShader,
				OutlinePassShaders.PixelShader) &&
			GetlilToonAmbientOcclusionReceivePixelShader(Material, VertexFactoryData.VertexFactoryType, MaskPassShaders.PixelShader))
		{
			MaskPassShaders.VertexShader = OutlinePassShaders.VertexShader;
			MaskPassShaders.GeometryShader = OutlinePassShaders.GeometryShader;
			for (const ERasterizerCullMode MeshCullMode : GlilToonPrecacheCullModes)
			{
				AddAmbientOcclusionReceivePSOs(
					SceneTexturesConfig,
					VertexFactoryData,
					Material,
					PreCacheParams,
					MaskPassShaders,
					MeshFillMode,
					MeshCullMode,
					MaterialState.OutlineOffsetFactor,
					MaterialState.OutlineOffsetUnits,
					true,
					PSOInitializers);
			}
		}
	}

	// The outline's draws into the early scene depth candidate: an Opaque material's outline that writes depth, with
	// its own vertex stages, cull modes and rasterizer bias, in the candidate's states.
	TMeshProcessorShaders<FlilToonOutlineVS, FlilToonOutlinePS, FlilToonOutlineGS> EarlyPassShaders;
	if (MaterialState.BlendMode == ElilToonBlendMode::Opaque && MaterialState.Outline.bZWrite != 0u &&
		lilToon::Platform::AllowsEarlySceneDepth(GShaderPlatformForFeatureLevel[FeatureLevel]) &&
		GetlilToonOutlineEarlySceneDepthPassShaders(
			Material,
			VertexFactoryData.VertexFactoryType,
			MaterialState.ShaderProfile,
			MaterialState.bOutlineDeleteMesh != 0u,
			bUseTessellation,
			EarlyPassShaders.VertexShader,
			EarlyPassShaders.GeometryShader,
			EarlyPassShaders.PixelShader))
	{
		for (const ElilToonEarlySceneDepthDraw Draw : {
			ElilToonEarlySceneDepthDraw::Occluder,
			ElilToonEarlySceneDepthDraw::MarkingOccluder,
			ElilToonEarlySceneDepthDraw::UnmarkedOccluder })
		{
			FMeshPassProcessorRenderState EarlyRenderState;
			EarlyRenderState.SetBlendState(TStaticBlendState<CW_NONE>::GetRHI());
			SetlilToonEarlySceneDepthDrawState(EarlyRenderState, Draw);
			for (const uint32 NumSamples : GlilToonPrecacheSampleCounts)
			{
				AddPSOForCullModes(
					VertexFactoryData,
					Material,
					PreCacheParams,
					ElilToonCanonicalPass::Outline,
					EarlyRenderState,
					Make_lilToonDepthTargets(
						SceneTexturesConfig,
						NumSamples,
						GetlilToonEarlySceneDepthDrawAccess(Draw)),
					EarlyPassShaders,
					MeshFillMode,
					PSOInitializers);
			}
		}
	}

	for (const bool bUseInlineRayTracingSceneShadow : { false, true })
	{
		if (bUseInlineRayTracingSceneShadow &&
			!lilToon::Platform::AllowsRayTracing(GShaderPlatformForFeatureLevel[FeatureLevel]))
		{
			continue;
		}
		for (const bool bOpaqueCoverage : { false, true })
		{
			TMeshProcessorShaders<FlilToonOutlineVS, FlilToonOutlinePS, FlilToonOutlineGS> PassShaders;
			if (!GetlilToonOutlinePassShaders(
				Material,
				VertexFactoryData.VertexFactoryType,
				MaterialState.ShaderProfile,
				MaterialState.bOutlineDeleteMesh != 0u,
				bUseInlineRayTracingSceneShadow,
				bOpaqueCoverage,
				bUseTessellation,
				PassShaders.VertexShader,
				PassShaders.GeometryShader,
				PassShaders.PixelShader))
			{
				continue;
			}

			const FMeshPassProcessorRenderState DrawRenderState =
				Make_lilToonMaterialRenderState(
					ElilToonCanonicalPass::Outline,
					MaterialState,
					false);
			for (const uint32 NumSamples : GlilToonPrecacheSampleCounts)
			for (const bool bIncludeStencilMask : { false, true })
			{
				const FGraphicsPipelineRenderTargetsInfo RenderTargetsInfo =
					Make_lilToonBaseTargets(
						SceneTexturesConfig,
						NumSamples,
						false,
						bIncludeStencilMask,
						GetlilToonCanonicalDepthAccess(
							ElilToonCanonicalPass::Outline));
				AddPSOForCullModes(
					VertexFactoryData,
					Material,
					PreCacheParams,
					ElilToonCanonicalPass::Outline,
					DrawRenderState,
					RenderTargetsInfo,
					PassShaders,
					MeshFillMode,
					PSOInitializers);
			}
		}
	}
}

IPSOCollector* CreatelilToonMeshPassPSOCollector(const ERHIFeatureLevel::Type FeatureLevel)
{
	return new FlilToonMeshPassPSOCollector(FeatureLevel);
}

FRegisterPSOCollectorCreateFunction RegisterlilToonMeshPassPSOCollector(
	&CreatelilToonMeshPassPSOCollector,
	EShadingPath::Deferred,
	GlilToonMeshPassPSOCollectorName);
}

void FlilToonMeshPassPSOCollector::CollectTemporalPSOs(const FSceneTexturesConfig& SceneTexturesConfig,
	const FMaterial& Material, const FPSOPrecacheVertexFactoryData& VertexFactoryData,
	const FPSOPrecacheParams& PreCacheParams, ERasterizerFillMode MeshFillMode,
	TArray<FPSOPrecacheData>& PSOInitializers) const
{
	if (MaterialState.bTessellation || IsMobilePlatform(GShaderPlatformForFeatureLevel[FeatureLevel]) ||
		(MaterialState.BlendMode != ElilToonBlendMode::Opaque && MaterialState.BlendMode != ElilToonBlendMode::Cutout)) return;
	for (int32 DepthMode : {0, 1, 2})
	for (bool bSurfaceDepth : {false, true})
	for (bool bVelocity2D : {false, true})
	{
		if (DepthMode != 0 && bSurfaceDepth) continue;
		FGraphicsPipelineRenderTargetsInfo Targets;
		Targets.NumSamples = 1;
		AddRenderTargetInfo(bVelocity2D ? PF_G16R16 : PF_A16B16G16R16, GlilToonColorTargetFlags, Targets);
		if (bSurfaceDepth) AddRenderTargetInfo(PF_R32_FLOAT, GlilToonColorTargetFlags, Targets);
		if (DepthMode != 2) SetupDepthStencilInfo(PF_DepthStencil, DepthMode == 1 ? GetlilToonDepthTargetFlags(SceneTexturesConfig) : TexCreate_DepthStencilTargetable | TexCreate_ShaderResource,
			ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ELoad, DepthMode == 1 ? FExclusiveDepthStencil::DepthRead_StencilRead : FExclusiveDepthStencil::DepthWrite_StencilWrite, Targets);
		for (const auto Pass : { ElilToonCanonicalPass::Opaque, ElilToonCanonicalPass::OpaqueFused, ElilToonCanonicalPass::Overlay, ElilToonCanonicalPass::Outline })
		{
			const bool bOutline = Pass == ElilToonCanonicalPass::Outline;
			if (!(bOutline ? MaterialState.Outline.bZWrite : MaterialState.Main.bZWrite)) continue;
			auto State = Make_lilToonMaterialRenderState(Pass, MaterialState, false);
			if (DepthMode == 1) State.SetDepthStencilState(TStaticDepthStencilState<false, CF_Equal>::GetRHI());
			else if (DepthMode == 2) State.SetDepthStencilState(TStaticDepthStencilState<false, CF_Always>::GetRHI());
			State.SetBlendState(bSurfaceDepth
				? TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_Zero, BO_Add, BF_One, BF_Zero, CW_RED>::GetRHI()
				: TStaticBlendState<>::GetRHI());
			if (bOutline)
			{
				for (bool bCoverage : {false, true}) for (bool bDeleteClip : {false, true})
				{
					TMeshProcessorShaders<FlilToonOutlineVS, FlilToonOutlinePS, FlilToonOutlineGS> Shaders;
					if (GetlilToonOutlinePassShaders(Material, VertexFactoryData.VertexFactoryType, MaterialState.ShaderProfile,
						bDeleteClip, false, bCoverage, false, Shaders.VertexShader, Shaders.GeometryShader, Shaders.PixelShader,
						false, false, false, true, bSurfaceDepth, bVelocity2D, DepthMode))
						AddPSOForCullModes(VertexFactoryData, Material, PreCacheParams, Pass, State, Targets, Shaders, MeshFillMode, PSOInitializers);
				}
			}
			else for (int Tier = 0; Tier < 3; ++Tier)
			{
				if (MaterialState.ShaderProfile == ElilToonShaderProfile::Lite && Tier != int(ElilToonShaderTier::Standard)) continue;
				TMeshProcessorShaders<FlilToonBaseVS, FlilToonBasePS, FlilToonBaseGS> Shaders;
				if (GetlilToonBasePassShaders(Material, VertexFactoryData.VertexFactoryType, ElilToonShaderFamily::Normal,
					ElilToonShaderTier(Tier), MaterialState.ShaderProfile, false, false, false, false,
					Shaders.VertexShader, Shaders.GeometryShader, Shaders.PixelShader, false, false, false, true, bSurfaceDepth, bVelocity2D, DepthMode))
					AddPSOForCullModes(VertexFactoryData, Material, PreCacheParams, Pass, State, Targets, Shaders, MeshFillMode, PSOInitializers);
			}
		}
	}
}
