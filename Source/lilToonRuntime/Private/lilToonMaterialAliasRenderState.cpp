#include "lilToonMaterialAliasSync.h"
#include "lilToonUnityRenderState.h"

#if WITH_EDITOR
namespace lilToon::MaterialAliases
{
void FUnityAliasSynchronizer::SynchronizeRenderState()
{
	SyncScalar(TEXT("_Cutoff"), SyncedParameters.Main.AlphaCutoff);
	SyncScalar(TEXT("_SubpassCutoff"), SyncedParameters.Main.SubpassCutoff);
	SyncColor(TEXT("_PreColor"), SyncedParameters.RenderState.PreColor);
	SyncTransparentPreOutType(TEXT("_PreOutType"), SyncedParameters.RenderState.PreOutType);
	SyncScalar(TEXT("_PreCutoff"), SyncedParameters.RenderState.PreCutoff);
	SyncCullMode(TEXT("_PreCull"), SyncedParameters.RenderState.PreCullMode);
	SyncBlendFactor(TEXT("_PreSrcBlend"), SyncedParameters.RenderState.PreSrcBlend);
	SyncBlendFactor(TEXT("_PreDstBlend"), SyncedParameters.RenderState.PreDstBlend);
	SyncBlendFactor(TEXT("_PreSrcBlendAlpha"), SyncedParameters.RenderState.PreSrcBlendAlpha);
	SyncBlendFactor(TEXT("_PreDstBlendAlpha"), SyncedParameters.RenderState.PreDstBlendAlpha);
	SyncBlendOp(TEXT("_PreBlendOp"), SyncedParameters.RenderState.PreBlendOp);
	SyncBlendOp(TEXT("_PreBlendOpAlpha"), SyncedParameters.RenderState.PreBlendOpAlpha);
	SyncBool(TEXT("_PreZClip"), SyncedParameters.RenderState.bPreZClip);
	SyncBool(TEXT("_PreZWrite"), SyncedParameters.RenderState.bPreZWrite);
	SyncZTest(TEXT("_PreZTest"), SyncedParameters.RenderState.PreZTest);
	SyncScalar(TEXT("_PreOffsetFactor"), SyncedParameters.RenderState.PreOffsetFactor);
	SyncScalar(TEXT("_PreOffsetUnits"), SyncedParameters.RenderState.PreOffsetUnits);
	SyncBool(TEXT("_PreAlphaToMask"), SyncedParameters.RenderState.bPreAlphaToMask);
	SyncColorMask(TEXT("_PreColorMask"), SyncedParameters.RenderState.PreColorMask);
	SyncInt(TEXT("_PreStencilRef"), SyncedParameters.RenderState.PreStencilRef, 0, 255);
	SyncInt(TEXT("_PreStencilReadMask"), SyncedParameters.RenderState.PreStencilReadMask, 0, 255);
	SyncInt(TEXT("_PreStencilWriteMask"), SyncedParameters.RenderState.PreStencilWriteMask, 0, 255);
	SyncStencilCompare(TEXT("_PreStencilComp"), SyncedParameters.RenderState.PreStencilComp);
	SyncStencilOperation(TEXT("_PreStencilPass"), SyncedParameters.RenderState.PreStencilPass);
	SyncStencilOperation(TEXT("_PreStencilFail"), SyncedParameters.RenderState.PreStencilFail);
	SyncStencilOperation(TEXT("_PreStencilZFail"), SyncedParameters.RenderState.PreStencilZFail);
	SyncCullMode(TEXT("_Cull"), SyncedParameters.RenderState.CullMode);
	SyncBlendFactor(TEXT("_SrcBlend"), SyncedParameters.RenderState.SrcBlend);
	SyncBlendFactor(TEXT("_DstBlend"), SyncedParameters.RenderState.DstBlend);
	SyncBlendFactor(TEXT("_SrcBlendAlpha"), SyncedParameters.RenderState.SrcBlendAlpha);
	SyncBlendFactor(TEXT("_DstBlendAlpha"), SyncedParameters.RenderState.DstBlendAlpha);
	SyncBlendOp(TEXT("_BlendOp"), SyncedParameters.RenderState.BlendOp);
	SyncBlendOp(TEXT("_BlendOpAlpha"), SyncedParameters.RenderState.BlendOpAlpha);
	SyncBool(TEXT("_ZWrite"), SyncedParameters.RenderState.bZWrite);
	SyncZTest(TEXT("_ZTest"), SyncedParameters.RenderState.ZTest);
	SyncForwardAddBlend(TEXT("_SrcBlendFA"), TEXT("_DstBlendFA"), TEXT("_BlendOpFA"), SyncedParameters.Lighting.AdditionalLightBlendMode);
	SyncBool(TEXT("_UseClippingCanceller"), SyncedParameters.RenderState.bUseClippingCanceller);
	SyncBool(TEXT("_ZClip"), SyncedParameters.RenderState.bZClip);
	SyncBool(TEXT("_OutlineZClip"), SyncedParameters.Outline.bOutlineZClip);
	SyncScalar(TEXT("_OffsetFactor"), SyncedParameters.RenderState.OffsetFactor);
	SyncScalar(TEXT("_OffsetUnits"), SyncedParameters.RenderState.OffsetUnits);
	SyncBool(TEXT("_AlphaToMask"), SyncedParameters.RenderState.bAlphaToMask);
	SyncColorMask(TEXT("_ColorMask"), SyncedParameters.RenderState.ColorMask);
	SyncInt(TEXT("_StencilRef"), SyncedParameters.RenderState.StencilRef, 0, 255);
	SyncInt(TEXT("_StencilReadMask"), SyncedParameters.RenderState.StencilReadMask, 0, 255);
	SyncInt(TEXT("_StencilWriteMask"), SyncedParameters.RenderState.StencilWriteMask, 0, 255);
	SyncStencilCompare(TEXT("_StencilComp"), SyncedParameters.RenderState.StencilComp);
	SyncStencilOperation(TEXT("_StencilPass"), SyncedParameters.RenderState.StencilPass);
	SyncStencilOperation(TEXT("_StencilFail"), SyncedParameters.RenderState.StencilFail);
	SyncStencilOperation(TEXT("_StencilZFail"), SyncedParameters.RenderState.StencilZFail);
	SyncScalar(TEXT("_VertexLightStrength"), SyncedParameters.Lighting.VertexLightStrength);
	SyncScalar(TEXT("_lilDirectionalLightStrength"), SyncedParameters.Lighting.DirectionalLightStrength);
	SyncColor(TEXT("_LightDirectionOverride"), SyncedParameters.Lighting.LightDirectionOverride);
	SyncScalar(TEXT("_LightMinLimit"), SyncedParameters.Lighting.LightMinLimit);
	SyncScalar(TEXT("_LightMaxLimit"), SyncedParameters.Lighting.LightMaxLimit);
	SyncScalar(TEXT("_AsUnlit"), SyncedParameters.Lighting.AsUnlit);
	SyncScalar(TEXT("_MonochromeLighting"), SyncedParameters.Lighting.MonochromeLighting);
	SyncScalar(TEXT("_BeforeExposureLimit"), SyncedParameters.Lighting.BeforeExposureLimit);
	SyncScalar(TEXT("_AAStrength"), SyncedParameters.Lighting.AAStrength);

	const ElilToonOutlineVertexColorMode OldOutlineVertexR2Width = SyncedParameters.Outline.OutlineVertexR2Width;
	lilToon::CompiledMaterial::NormalizeDefinition(SyncedParameters);
	if (SyncedParameters.Outline.OutlineVertexR2Width != OldOutlineVertexR2Width)
	{
		bChanged = true;
	}

}
}
#endif
