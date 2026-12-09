#include "lilToonMeshPassProcessorInternal.h"

#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"
#include "RenderResource.h"
#include "RHIStaticStates.h"

namespace
{
template <ERasterizerDepthClipMode DepthClipMode>
FRHIRasterizerState* GetStaticlilToonRasterizerState(
	const ERasterizerFillMode FillMode,
	const ERasterizerCullMode CullMode)
{
#define LILTOON_STATIC_RASTERIZER(Fill, Cull) \
	TStaticRasterizerState<Fill, Cull, DepthClipMode, true>::GetRHI()
	switch (FillMode)
	{
	case FM_Wireframe:
		switch (CullMode)
		{
		case CM_CW: return LILTOON_STATIC_RASTERIZER(FM_Wireframe, CM_CW);
		case CM_CCW: return LILTOON_STATIC_RASTERIZER(FM_Wireframe, CM_CCW);
		default: return LILTOON_STATIC_RASTERIZER(FM_Wireframe, CM_None);
		}
	case FM_Point:
		switch (CullMode)
		{
		case CM_CW: return LILTOON_STATIC_RASTERIZER(FM_Point, CM_CW);
		case CM_CCW: return LILTOON_STATIC_RASTERIZER(FM_Point, CM_CCW);
		default: return LILTOON_STATIC_RASTERIZER(FM_Point, CM_None);
		}
	default:
		switch (CullMode)
		{
		case CM_CW: return LILTOON_STATIC_RASTERIZER(FM_Solid, CM_CW);
		case CM_CCW: return LILTOON_STATIC_RASTERIZER(FM_Solid, CM_CCW);
		default: return LILTOON_STATIC_RASTERIZER(FM_Solid, CM_None);
		}
	}
#undef LILTOON_STATIC_RASTERIZER
}

class FlilToonRasterizerStatePool : public FRenderResource
{
public:
	FRHIRasterizerState* FindOrCreate(const FRasterizerStateInitializerRHI& Initializer)
	{
		FScopeLock ScopeLock(&Lock);
		FRasterizerStateRHIRef& State = States.FindOrAdd(Initializer);
		if (!State.IsValid())
		{
			State = RHICreateRasterizerState(Initializer);
		}
		return State.GetReference();
	}

	virtual void ReleaseRHI() override
	{
		FScopeLock ScopeLock(&Lock);
		States.Empty();
	}

	virtual FString GetFriendlyName() const override
	{
		return TEXT("lilToon Rasterizer State Pool");
	}

private:
	mutable FCriticalSection Lock;
	TMap<FRasterizerStateInitializerRHI, FRasterizerStateRHIRef> States;
};

TGlobalResource<FlilToonRasterizerStatePool> GlilToonRasterizerStatePool;
}

FRasterizerStateInitializerRHI MakelilToonRasterizerStateInitializer(
	const ERasterizerFillMode FillMode,
	const ERasterizerCullMode CullMode,
	const float OffsetFactor,
	const float OffsetUnits,
	const bool bZClip)
{
	// Positive Unity Offset pushes a surface away from the camera. UE uses
	// reversed Z, so both the slope and constant bias must have the opposite sign.
	// UE's D3D11State.cpp and D3D12State.cpp convert the RHI constant bias with
	// FloorToInt(DepthBias * 2^24). Dividing Units here restores native depth-bias
	// units; 2^24 is the RHI conversion scale, not an assumed depth-buffer format.
	return FRasterizerStateInitializerRHI(
		FillMode,
		CullMode,
		-OffsetUnits / 16777216.0f,
		-OffsetFactor,
		bZClip
			? ERasterizerDepthClipMode::DepthClip
			: ERasterizerDepthClipMode::DepthClamp,
		true);
}

FRHIRasterizerState* GetlilToonRasterizerState(
	const ERasterizerFillMode FillMode,
	const ERasterizerCullMode CullMode,
	const float OffsetFactor,
	const float OffsetUnits,
	const bool bZClip)
{
	if (OffsetFactor == 0.0f && OffsetUnits == 0.0f)
	{
		return bZClip
			? GetStaticlilToonRasterizerState<ERasterizerDepthClipMode::DepthClip>(FillMode, CullMode)
			: GetStaticlilToonRasterizerState<ERasterizerDepthClipMode::DepthClamp>(FillMode, CullMode);
	}

	return GlilToonRasterizerStatePool.FindOrCreate(MakelilToonRasterizerStateInitializer(
		FillMode,
		CullMode,
		OffsetFactor,
		OffsetUnits,
		bZClip));
}
