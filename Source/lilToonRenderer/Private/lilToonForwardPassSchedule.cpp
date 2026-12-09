#include "lilToonRenderPassesInternal.h"
#include "lilToonMeshPassProcessorInternal.h"

namespace lilToon::Renderer::Internal
{
namespace
{
int32 GetlilToonUnityForwardPassOrder(const ElilToonForwardPassKind Kind)
{
	switch (Kind)
	{
	case ElilToonForwardPassKind::FakeShadow:
		return 0;
	case ElilToonForwardPassKind::Opaque:
		return 1;
	case ElilToonForwardPassKind::LateFakeShadow:
		return 2;
	case ElilToonForwardPassKind::Overlay:
		return 3;
	case ElilToonForwardPassKind::TransparentPre:
		return 4;
	case ElilToonForwardPassKind::Transparent:
		return 5;
	case ElilToonForwardPassKind::Outline:
		return 6;
	case ElilToonForwardPassKind::FurPre:
		return 7;
	case ElilToonForwardPassKind::Fur:
		return 8;
	default:
		checkNoEntry();
		return MAX_int32;
	}
}

int32 GetlilToonLegacyForwardPassOrder(const ElilToonForwardPassKind Kind)
{
	switch (Kind)
	{
	case ElilToonForwardPassKind::FakeShadow:
		return 0;
	case ElilToonForwardPassKind::Opaque:
		return 1;
	case ElilToonForwardPassKind::LateFakeShadow:
		return 2;
	case ElilToonForwardPassKind::Outline:
		return 3;
	case ElilToonForwardPassKind::Overlay:
		return 4;
	case ElilToonForwardPassKind::TransparentPre:
		return 5;
	case ElilToonForwardPassKind::Transparent:
		return 6;
	case ElilToonForwardPassKind::FurPre:
		return 7;
	case ElilToonForwardPassKind::Fur:
		return 8;
	default:
		checkNoEntry();
		return MAX_int32;
	}
}

bool AreSameForwardPassGroup(
	const FlilToonForwardPassGroup& A,
	const FlilToonForwardPassGroup& B)
{
	return A.RenderQueue == B.RenderQueue && A.Kind == B.Kind;
}
}

FlilToonForwardPassSchedule BuildlilToonForwardPassSchedule(
	const TConstArrayView<FlilToonForwardPassOperation> Operations)
{
	FlilToonForwardPassSchedule Result;
	for (const FlilToonForwardPassOperation& Operation : Operations)
	{
		const FlilToonForwardPassGroup Group{
			Operation.RenderQueue,
			Operation.Kind};
		if (!Result.Groups.ContainsByPredicate(
			[&Group](const FlilToonForwardPassGroup& Candidate)
			{
				return AreSameForwardPassGroup(Group, Candidate);
			}))
		{
			Result.Groups.Add(Group);
		}
	}

	Result.Groups.Sort(
		[](const FlilToonForwardPassGroup& A, const FlilToonForwardPassGroup& B)
		{
			if (A.RenderQueue != B.RenderQueue)
			{
				return A.RenderQueue < B.RenderQueue;
			}
			return GetlilToonUnityForwardPassOrder(A.Kind) <
				GetlilToonUnityForwardPassOrder(B.Kind);
		});

	TArray<FlilToonForwardPassGroup, TInlineAllocator<8>> LegacyGroups;
	LegacyGroups.Append(Result.Groups);
	LegacyGroups.Sort(
		[](const FlilToonForwardPassGroup& A, const FlilToonForwardPassGroup& B)
		{
			const int32 AOrder = GetlilToonLegacyForwardPassOrder(A.Kind);
			const int32 BOrder = GetlilToonLegacyForwardPassOrder(B.Kind);
			return AOrder != BOrder
				? AOrder < BOrder
				: A.RenderQueue < B.RenderQueue;
		});

	for (int32 GroupIndex = 0; GroupIndex < Result.Groups.Num(); ++GroupIndex)
	{
		const FlilToonForwardPassGroup& Group = Result.Groups[GroupIndex];
		for (int32 OtherIndex = GroupIndex + 1; OtherIndex < Result.Groups.Num(); ++OtherIndex)
		{
			const FlilToonForwardPassGroup& Other = Result.Groups[OtherIndex];
			if (Group.Kind == Other.Kind &&
				Group.RenderQueue != Other.RenderQueue)
			{
				Result.bRequiresQueueOrderedPasses = true;
				break;
			}
		}
		if (Result.bRequiresQueueOrderedPasses)
		{
			break;
		}
	}

	if (!Result.bRequiresQueueOrderedPasses)
	{
		for (int32 GroupIndex = 0; GroupIndex < Result.Groups.Num(); ++GroupIndex)
		{
			if (!AreSameForwardPassGroup(Result.Groups[GroupIndex], LegacyGroups[GroupIndex]))
			{
				Result.bRequiresQueueOrderedPasses = true;
				break;
			}
		}
	}

	int32 HighestOpaqueQueue = MIN_int32;
	for (const FlilToonForwardPassGroup& Group : Result.Groups)
	{
		if (Group.Kind == ElilToonForwardPassKind::Opaque)
		{
			HighestOpaqueQueue = FMath::Max(HighestOpaqueQueue, Group.RenderQueue);
		}
	}
	if (HighestOpaqueQueue != MIN_int32)
	{
		Result.bRequiresQueueLocalOpaqueDepth =
			Result.bRequiresQueueOrderedPasses && Result.Groups.ContainsByPredicate(
			[HighestOpaqueQueue](const FlilToonForwardPassGroup& Group)
			{
				// Early Surface FakeShadow intentionally consumes the complete
				// receiver prepass and therefore does not force queue-local depth.
				return Group.Kind != ElilToonForwardPassKind::FakeShadow &&
					Group.RenderQueue < HighestOpaqueQueue;
			});
	}
	return Result;
}

FlilToonQueueOrderedOpaqueDepthDecision ResolveQueueOrderedOpaqueDepthDecision(
	const bool bRequiresQueueLocalOpaqueDepth,
	const bool bHasOpaque,
	const bool bHasEarlyFakeShadow)
{
	FlilToonQueueOrderedOpaqueDepthDecision Result;
	Result.bWriteOpaqueDepthInQueueLocalBase =
		bRequiresQueueLocalOpaqueDepth && bHasOpaque;
	Result.bNeedsDedicatedFakeShadowReceiverDepth =
		Result.bWriteOpaqueDepthInQueueLocalBase && bHasEarlyFakeShadow;
	return Result;
}

FExclusiveDepthStencil GetlilToonMaterialControlledPassDepthAccess()
{
	// Overlay and Outline passes can contain a mixture of authored ZWrite states.
	// Render-pass depth access is shared by every draw, so it must allow the
	// strongest per-draw state on every feature level. A writable DSV does not
	// force materials with ZWrite disabled to write depth.
	return FExclusiveDepthStencil::DepthWrite_StencilWrite;
}

ElilToonFakeShadowSchedule ResolveFakeShadowSchedule(
	const FlilToonCompiledMaterialDescriptor& Descriptor)
{
	return Descriptor.MaterialRole == ElilToonMaterialRole::FakeShadowOnly
		? ElilToonFakeShadowSchedule::AfterOpaqueBase
		: ElilToonFakeShadowSchedule::BeforeOpaqueBase;
}

void AccumulateFakeShadowDepthWriteState(
	FlilToonFakeShadowDepthWriteState& State,
	const ElilToonFakeShadowSchedule Schedule,
	const bool bWritesDepth)
{
	if (!bWritesDepth)
	{
		return;
	}
	if (Schedule == ElilToonFakeShadowSchedule::AfterOpaqueBase)
	{
		State.bAfterOpaqueBase = true;
	}
	else
	{
		State.bBeforeOpaqueBase = true;
	}
}

bool DoesFakeShadowScheduleWriteDepth(
	const FlilToonFakeShadowDepthWriteState& State,
	const ElilToonFakeShadowSchedule Schedule)
{
	return Schedule == ElilToonFakeShadowSchedule::AfterOpaqueBase
		? State.bAfterOpaqueBase
		: State.bBeforeOpaqueBase;
}

bool ShouldFakeShadowWriteDepth(
	const ElilToonMaterialRole MaterialRole,
	const bool bStoredMaterialZWrite)
{
	// Surface is the legacy single-material path and historically never wrote
	// FakeShadow depth in this renderer. The imported optional FakeShadow
	// material is role-isolated and may honor its authored ZWrite safely after
	// opaque Base without changing existing Surface assets.
	return MaterialRole == ElilToonMaterialRole::FakeShadowOnly &&
		bStoredMaterialZWrite;
}

bool DoesCastRayTracedShadowSettingAllowlilToonRayTracing(
	const ECastRayTracedShadow::Type CastRayTracedShadow)
{
	// The lilToon ray-traced modes (InlineRayTracing, RayTracedSoft) are
	// themselves the project-level opt-in. Unreal's r.RayTracing.Shadows selects
	// the engine's native shadow implementation and defaults to zero, so treating
	// that unrelated CVar as this plugin's project setting makes a default
	// UseProjectSetting light silently disable them. An explicit per-light
	// Disabled value is still authoritative.
	return CastRayTracedShadow == ECastRayTracedShadow::Enabled ||
		CastRayTracedShadow == ECastRayTracedShadow::UseProjectSetting;
}

bool ShouldSelectMainDirectionalLightCandidate(
	const bool bVisibleForView,
	const float CandidateBrightness,
	const float BestBrightness)
{
	// Rejecting <= exactly preserves the old first-wins scene-order tie rule.
	return bVisibleForView && !(CandidateBrightness <= BestBrightness);
}

bool ShouldIncludeAdditionalLightCandidate(
	const bool bHasPositiveColor,
	const bool bDirectional,
	const bool bHasMainLight,
	const FVector3f& MainLightDirection,
	const FVector3f& CandidateDirection)
{
	if (!bHasPositiveColor)
	{
		return false;
	}
	return !bDirectional ||
		!bHasMainLight ||
		!(FVector3f::DotProduct(
			MainLightDirection.GetSafeNormal(),
			CandidateDirection.GetSafeNormal()) > 0.999f);
}

bool ShouldFuselilToonOpaqueDepth(
	const bool bHasDepth,
	const bool bHasOpaque,
	const bool bHasFakeShadow,
	const bool bHasMixedDepthOpaqueMembership,
	const bool bRequiresSinglePassSemantics,
	const bool bBenefitsFromDepthPrepass)
{
	return bHasDepth &&
		bHasOpaque &&
		!bHasFakeShadow &&
		!bHasMixedDepthOpaqueMembership &&
		(bRequiresSinglePassSemantics || !bBenefitsFromDepthPrepass);
}

FlilToonOpaqueDepthPrepassDecision Resolve_lilToonOpaqueDepthPrepassDecision(
	const FlilToonMaterialRenderParameters& RenderParameters,
	const FlilToonCompiledMaterialDescriptor& Descriptor)
{
	FlilToonOpaqueDepthPrepassDecision Result;
	const bool bWritesDepth = GetlilToonZWrite(RenderParameters);
	const ElilToonZTest ZTest = GetlilToonZTest(RenderParameters);
	const bool bBasePassStillPassesEqualDepth =
		!bWritesDepth ||
		ZTest == ElilToonZTest::Always ||
		ZTest == ElilToonZTest::LessEqual ||
		ZTest == ElilToonZTest::Equal ||
		ZTest == ElilToonZTest::GreaterEqual;
	const FlilToonStencilRenderParameters& Stencil = RenderParameters.Stencil;
	const bool bStencilIsReadOnly =
		Stencil.WriteMask == 0u ||
		(Stencil.Pass == ElilToonStencilOperation::Keep &&
			Stencil.Fail == ElilToonStencilOperation::Keep &&
			Stencil.ZFail == ElilToonStencilOperation::Keep);
	const bool bAlphaTested =
		Descriptor.BlendMode == ElilToonBlendMode::Cutout ||
		Descriptor.BlendMode == ElilToonBlendMode::FurCutout;
	const bool bLayerAlphaDoesNotChangeCoverage =
		RenderParameters.Shader.MainLayerControls.Y < 0.5f &&
		RenderParameters.Shader.MainLayerControls2.X < 0.5f;
	const bool bDepthCoverageMatchesBase =
		!bAlphaTested ||
		(bLayerAlphaDoesNotChangeCoverage &&
			!EnumHasAnyFlags(Descriptor.FeatureMask, ElilToonMaterialFeatureMask::DistanceFade));
	const bool bWritesEveryColorChannel = (RenderParameters.ColorMask & 0x0fu) == 0x0fu;

	// A prepass is only retained when the second Base draw is observably the
	// same authored FORWARD operation. Strict depth compares fail against the
	// prepass result, stencil mutations would run twice, partial color writes
	// expose surfaces rejected by the prepass, and AlphaToMask/sample coverage
	// cannot be reproduced by the dedicated depth shader.
	Result.bPreservesForwardSemantics =
		bBasePassStillPassesEqualDepth &&
		bStencilIsReadOnly &&
		(!bWritesDepth ||
			(bDepthCoverageMatchesBase &&
				bWritesEveryColorChannel &&
				!RenderParameters.bAlphaToMask));
	Result.bCompatibleWithNearDepthPrepass =
		Result.bPreservesForwardSemantics &&
		(!bWritesDepth ||
			ZTest == ElilToonZTest::LessEqual ||
			ZTest == ElilToonZTest::Equal);
	Result.bCanRejectOverdraw =
		Result.bCompatibleWithNearDepthPrepass &&
		bWritesDepth &&
		ZTest == ElilToonZTest::LessEqual;
	return Result;
}

bool ShouldPrefer_lilToonOpaqueDepthPrepassForShaderCost(
	const bool bHasPrepassCandidate,
	const bool bHasNonCorePrepassCandidate,
	const bool bPromoteCoreToFull)
{
	return bHasNonCorePrepassCandidate ||
		(bHasPrepassCandidate && bPromoteCoreToFull);
}

}
