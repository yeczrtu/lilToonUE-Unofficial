#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Engine/EngineTypes.h"
#include "Math/Vector.h"

struct FlilToonMaterialRenderParameters;
struct FlilToonCompiledMaterialDescriptor;
struct FlilToonViewLightParameters;
class FExclusiveDepthStencil;
enum class ElilToonMaterialRole : uint8;

namespace lilToon::Renderer::Internal
{
enum class ElilToonForwardPassKind : uint8
{
	FakeShadow,
	Opaque,
	LateFakeShadow,
	Overlay,
	TransparentPre,
	Transparent,
	Outline,
	FurPre,
	Fur,
};

struct FlilToonForwardPassOperation
{
	int32 RenderQueue = 2000;
	ElilToonForwardPassKind Kind = ElilToonForwardPassKind::Opaque;
};

struct FlilToonForwardPassGroup
{
	int32 RenderQueue = 2000;
	ElilToonForwardPassKind Kind = ElilToonForwardPassKind::Opaque;
};

struct FlilToonForwardPassSchedule
{
	TArray<FlilToonForwardPassGroup> Groups;
	bool bRequiresQueueOrderedPasses = false;
	bool bRequiresQueueLocalOpaqueDepth = false;
};

FlilToonForwardPassSchedule BuildlilToonForwardPassSchedule(
	TConstArrayView<FlilToonForwardPassOperation> Operations);

struct FlilToonQueueOrderedOpaqueDepthDecision
{
	bool bWriteOpaqueDepthInQueueLocalBase = false;
	bool bNeedsDedicatedFakeShadowReceiverDepth = false;
};

FlilToonQueueOrderedOpaqueDepthDecision ResolveQueueOrderedOpaqueDepthDecision(
	bool bRequiresQueueLocalOpaqueDepth,
	bool bHasOpaque,
	bool bHasEarlyFakeShadow);

FExclusiveDepthStencil GetlilToonMaterialControlledPassDepthAccess();

enum class ElilToonFakeShadowSchedule : uint8
{
	BeforeOpaqueBase,
	AfterOpaqueBase,
};

ElilToonFakeShadowSchedule ResolveFakeShadowSchedule(
	const FlilToonCompiledMaterialDescriptor& Descriptor);

struct FlilToonFakeShadowDepthWriteState
{
	bool bBeforeOpaqueBase = false;
	bool bAfterOpaqueBase = false;
};

void AccumulateFakeShadowDepthWriteState(
	FlilToonFakeShadowDepthWriteState& State,
	ElilToonFakeShadowSchedule Schedule,
	bool bWritesDepth);

bool DoesFakeShadowScheduleWriteDepth(
	const FlilToonFakeShadowDepthWriteState& State,
	ElilToonFakeShadowSchedule Schedule);

bool ShouldFakeShadowWriteDepth(
	ElilToonMaterialRole MaterialRole,
	bool bStoredMaterialZWrite);

bool DoesCastRayTracedShadowSettingAllowlilToonRayTracing(
	ECastRayTracedShadow::Type CastRayTracedShadow);

bool ShouldSelectMainDirectionalLightCandidate(
	bool bVisibleForView,
	float CandidateBrightness,
	float BestBrightness);

bool ShouldIncludeAdditionalLightCandidate(
	bool bHasPositiveColor,
	bool bDirectional,
	bool bHasMainLight,
	const FVector3f& MainLightDirection,
	const FVector3f& CandidateDirection);

/** Distance attenuation of a local light, as Evaluate_lilToon_PhysicalDistanceAttenuation computes it per pixel. */
inline float EvaluatelilToonLocalLightAttenuation(
	const float DistanceSquaredCm,
	const float InvRadiusCm,
	const bool bInverseSquared,
	const float FalloffExponent)
{
	const float NormalizedDistanceSquared = DistanceSquaredCm * InvRadiusCm * InvRadiusCm;
	if (bInverseSquared)
	{
		const float Window = FMath::Square(FMath::Clamp(1.0f - FMath::Square(NormalizedDistanceSquared), 0.0f, 1.0f));
		return Window / (DistanceSquaredCm * 0.0001f + 0.0001f);
	}
	return FMath::Pow(FMath::Clamp(1.0f - NormalizedDistanceSquared, 0.0f, 1.0f), FMath::Max(FalloffExponent, 0.0f));
}

bool ShouldFuselilToonOpaqueDepth(
	bool bHasDepth,
	bool bHasOpaque,
	bool bHasFakeShadow,
	bool bHasMixedDepthOpaqueMembership,
	bool bRequiresSinglePassSemantics,
	bool bBenefitsFromDepthPrepass);

struct FlilToonOpaqueDepthPrepassDecision
{
	bool bPreservesForwardSemantics = false;
	bool bCompatibleWithNearDepthPrepass = false;
	bool bCanRejectOverdraw = false;
};

FlilToonOpaqueDepthPrepassDecision Resolve_lilToonOpaqueDepthPrepassDecision(
	const FlilToonMaterialRenderParameters& RenderParameters,
	const FlilToonCompiledMaterialDescriptor& Descriptor);

bool ShouldPrefer_lilToonOpaqueDepthPrepassForShaderCost(
	bool bHasPrepassCandidate,
	bool bHasNonCorePrepassCandidate,
	bool bPromoteCoreToFull);
}
