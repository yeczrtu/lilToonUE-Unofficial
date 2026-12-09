#include "lilToonMeshPassProcessor.h"
#include "lilToonMeshPassProcessorInternal.h"

static const FlilToonSceneProxyMaterialData* FindlilToonMaterialData(
	const IlilToonSceneProxy& SceneProxy,
	const FMeshBatch& MeshBatch)
{
	if (const FlilToonSceneProxyMaterialData* MaterialData = SceneProxy.FindlilToonMaterial(MeshBatch))
	{
		return MaterialData;
	}
	return nullptr;
}

bool ResolvelilToonMeshBatch(
	const FMeshBatch& MeshBatch,
	const FPrimitiveSceneProxy* PrimitiveSceneProxy,
	FlilToonResolvedMeshBatch& OutResolvedMesh)
{
	OutResolvedMesh = {};
	const IlilToonSceneProxy* SceneProxy = lilToon::SceneProxy::TryGet(PrimitiveSceneProxy);
	if (!SceneProxy || !SceneProxy->IslilToonPassEnabled())
	{
		return false;
	}

	const FlilToonSceneProxyMaterialData* MaterialData =
		FindlilToonMaterialData(*SceneProxy, MeshBatch);
	const FlilToonRendererCompiledMaterial* CompiledMaterial = MaterialData
		? GetlilToonRendererCompiledMaterial(MaterialData->CompiledMaterial)
		: nullptr;
	if (!CompiledMaterial)
	{
		return false;
	}
	// Resolve the material-lifetime UB once on the render thread. Subsequent
	// shader bindings, including parallel setup, take the atomic warm path.
	CompiledMaterial->GetMaterialUniformBuffer();

	OutResolvedMesh.MeshBatch = &MeshBatch;
	OutResolvedMesh.PrimitiveSceneProxy = PrimitiveSceneProxy;
	OutResolvedMesh.SceneProxy = SceneProxy;
	OutResolvedMesh.Descriptor = &MaterialData->CompiledMaterial->GetDescriptor();
	OutResolvedMesh.CompiledMaterial = CompiledMaterial;
	OutResolvedMesh.RenderParameters = &CompiledMaterial->GetRenderParameters();
	return true;
}

bool GetlilToonDefaultSurfaceMaterial(
	ERHIFeatureLevel::Type FeatureLevel,
	const FMaterialRenderProxy*& OutMaterialRenderProxy,
	const FMaterial*& OutMaterial)
{
	UMaterial* DefaultMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
	OutMaterialRenderProxy = DefaultMaterial ? DefaultMaterial->GetRenderProxy() : nullptr;
	OutMaterial = OutMaterialRenderProxy ? OutMaterialRenderProxy->GetMaterialNoFallback(FeatureLevel) : nullptr;
	return OutMaterialRenderProxy && OutMaterial && OutMaterial->GetRenderingThreadShaderMap();
}

uint32 PacklilToonTranslucentSortDistance(float Distance)
{
	uint32 DistanceBits = 0;
	FMemory::Memcpy(&DistanceBits, &Distance, sizeof(DistanceBits));
	const uint32 SignMask = static_cast<uint32>(-static_cast<int32>(DistanceBits >> 31)) | 0x80000000u;
	return ~static_cast<uint32>(DistanceBits ^ SignMask);
}

uint32 PacklilToonFrontToBackSortDistance(float Distance)
{
	uint32 DistanceBits = 0;
	FMemory::Memcpy(&DistanceBits, &Distance, sizeof(DistanceBits));
	const uint32 SignMask = static_cast<uint32>(-static_cast<int32>(DistanceBits >> 31)) | 0x80000000u;
	return static_cast<uint32>(DistanceBits ^ SignMask);
}

ElilToonBlendMode GetlilToonBlendModeForSort(const FlilToonMaterialRenderParameters& RenderParameters)
{
	return static_cast<ElilToonBlendMode>(FMath::RoundToInt(RenderParameters.Shader.RenderStateControls.X));
}

bool Is_lilToonTransparentQueueBlendMode(ElilToonBlendMode BlendMode)
{
	return BlendMode == ElilToonBlendMode::Transparent ||
		BlendMode == ElilToonBlendMode::Refraction ||
		BlendMode == ElilToonBlendMode::RefractionBlur ||
		BlendMode == ElilToonBlendMode::Gem ||
		BlendMode == ElilToonBlendMode::Fur;
}

int32 GetlilToonUnityDefaultRenderQueueForSort(ElilToonBlendMode BlendMode)
{
	switch (BlendMode)
	{
	case ElilToonBlendMode::Cutout:
	case ElilToonBlendMode::FurCutout:
		return 2450;
	case ElilToonBlendMode::Transparent:
		return 2460;
	case ElilToonBlendMode::Refraction:
	case ElilToonBlendMode::RefractionBlur:
	case ElilToonBlendMode::Gem:
		return 2900;
	case ElilToonBlendMode::Fur:
		return 3000;
	default:
		return 2000;
	}
}

int32 GetlilToonEffectiveUnityRenderQueueForSort(
	const FlilToonMaterialRenderParameters& RenderParameters,
	const ElilToonMaterialRole MaterialRole)
{
	if (RenderParameters.UnityRenderQueue >= 0)
	{
		return FMath::Clamp(RenderParameters.UnityRenderQueue, 0, 5000);
	}
	const ElilToonBlendMode BlendMode = GetlilToonBlendModeForSort(RenderParameters);
	if (MaterialRole == ElilToonMaterialRole::FakeShadowOnly &&
		(RenderParameters.TransparentSortMode == ElilToonTransparentSortMode::ManualPriority ||
		 RenderParameters.TransparentSortPriority == 0))
	{
		return 2505;
	}
	if (RenderParameters.TransparentSortMode == ElilToonTransparentSortMode::ManualPriority)
	{
		return GetlilToonUnityDefaultRenderQueueForSort(BlendMode);
	}
	return GetlilToonUnityDefaultRenderQueueForSort(BlendMode) +
		RenderParameters.TransparentSortPriority;
}

bool DoeslilToonTransparentSortKeyIncludeUnityRenderQueue(
	const FlilToonMaterialRenderParameters& RenderParameters)
{
	return RenderParameters.TransparentSortMode !=
		ElilToonTransparentSortMode::ManualPriority;
}

float CalculatelilToonTranslucentDistance(
	const FSceneView* ViewIfDynamicMeshCommand,
	const FPrimitiveSceneProxy* RESTRICT PrimitiveSceneProxy,
	float DistanceOffset)
{
	if (!ViewIfDynamicMeshCommand || !PrimitiveSceneProxy)
	{
		return DistanceOffset;
	}

	const FVector BoundsOrigin = PrimitiveSceneProxy->GetBounds().Origin;
	const FVector ViewOrigin = ViewIfDynamicMeshCommand->ViewMatrices.GetViewOrigin();
	float Distance = 0.0f;
	if (ViewIfDynamicMeshCommand->TranslucentSortPolicy == ETranslucentSortPolicy::SortByDistance)
	{
		Distance = (BoundsOrigin - ViewOrigin).Size();
	}
	else if (ViewIfDynamicMeshCommand->TranslucentSortPolicy == ETranslucentSortPolicy::SortAlongAxis)
	{
		const FVector CameraToObject = BoundsOrigin - ViewOrigin;
		Distance = FVector::DotProduct(CameraToObject, ViewIfDynamicMeshCommand->TranslucentSortAxis);
	}
	else
	{
		Distance = ViewIfDynamicMeshCommand->ViewMatrices.GetWorldToView().TransformPosition(BoundsOrigin).Z;
	}

	return Distance + DistanceOffset;
}

FMeshDrawCommandSortKey CalculatelilToonTransparentSortKey(
	const FSceneView* ViewIfDynamicMeshCommand,
	const FPrimitiveSceneProxy* RESTRICT PrimitiveSceneProxy,
	uint16 MeshIdInPrimitive,
	const FlilToonMaterialRenderParameters& RenderParameters)
{
	int32 SortPriority = 0;
	float DistanceOffset = 0.0f;
	const ElilToonBlendMode BlendMode = GetlilToonBlendModeForSort(RenderParameters);
	const bool bUseUnityQueueSort =
		DoeslilToonTransparentSortKeyIncludeUnityRenderQueue(RenderParameters);
	const int32 EffectiveUnityQueue =
		GetlilToonEffectiveUnityRenderQueueForSort(RenderParameters);
	if (PrimitiveSceneProxy)
	{
		SortPriority = PrimitiveSceneProxy->GetTranslucencySortPriority();
		DistanceOffset = PrimitiveSceneProxy->GetTranslucencySortDistanceOffset();
	}

	if (RenderParameters.TransparentSortMode == ElilToonTransparentSortMode::ManualPriority)
	{
		SortPriority = RenderParameters.TransparentSortPriority;
		DistanceOffset = RenderParameters.TransparentSortDistanceOffset;
	}
	else
	{
		SortPriority += EffectiveUnityQueue;
		DistanceOffset += RenderParameters.TransparentSortDistanceOffset;
		if (RenderParameters.TransparentSortMode == ElilToonTransparentSortMode::ByMeshSection ||
			RenderParameters.TransparentSortMode == ElilToonTransparentSortMode::ByTriangleApprox)
		{
			DistanceOffset += static_cast<float>(MeshIdInPrimitive) * 0.001f;
		}
	}

	const uint16 SortKeyPriority = static_cast<uint16>(
		FMath::Clamp(SortPriority, static_cast<int32>(MIN_int16), static_cast<int32>(MAX_int16)) -
		static_cast<int32>(MIN_int16));

	FMeshDrawCommandSortKey SortKey;
	SortKey.Translucent.MeshIdInPrimitive = MeshIdInPrimitive;
	SortKey.Translucent.Priority = SortKeyPriority;
	const float SortDistance = CalculatelilToonTranslucentDistance(
		ViewIfDynamicMeshCommand,
		PrimitiveSceneProxy,
		DistanceOffset);
	const bool bUnityAlphaTestQueue =
		bUseUnityQueueSort &&
		Is_lilToonTransparentQueueBlendMode(BlendMode) &&
		EffectiveUnityQueue <= 2500;
	SortKey.Translucent.Distance = bUnityAlphaTestQueue
		? PacklilToonFrontToBackSortDistance(SortDistance)
		: PacklilToonTranslucentSortDistance(SortDistance);
	return SortKey;
}

bool Is_lilToonTransparentLikeBlendMode(ElilToonBlendMode BlendMode)
{
	return BlendMode == ElilToonBlendMode::Transparent ||
		BlendMode == ElilToonBlendMode::Refraction ||
		BlendMode == ElilToonBlendMode::RefractionBlur ||
		BlendMode == ElilToonBlendMode::Gem ||
		BlendMode == ElilToonBlendMode::Fur;
}

bool ShouldDrawlilToonDepth(const FlilToonCompiledMaterialDescriptor& Descriptor)
{
	return EnumHasAnyFlags(Descriptor.PassMask, ElilToonMaterialPassMask::Depth);
}

bool ShouldDrawlilToonSceneShadowDepth(const FlilToonCompiledMaterialDescriptor& Descriptor)
{
	return EnumHasAnyFlags(Descriptor.PassMask, ElilToonMaterialPassMask::SceneShadowDepth);
}

bool ShouldDrawlilToonBase(
	const FlilToonCompiledMaterialDescriptor& Descriptor,
	bool bTransparentPass,
	bool bTransparentPrePass,
	bool bOverlayPass)
{
	if (bOverlayPass)
	{
		return EnumHasAnyFlags(Descriptor.PassMask, ElilToonMaterialPassMask::Overlay);
	}

	if (bTransparentPrePass)
	{
		return EnumHasAnyFlags(Descriptor.PassMask, ElilToonMaterialPassMask::TransparentPre);
	}

	return EnumHasAnyFlags(
		Descriptor.PassMask,
		bTransparentPass
			? ElilToonMaterialPassMask::Transparent
			: ElilToonMaterialPassMask::Opaque);
}

bool ShouldDrawlilToonFakeShadow(const FlilToonCompiledMaterialDescriptor& Descriptor)
{
	return EnumHasAnyFlags(Descriptor.PassMask, ElilToonMaterialPassMask::FakeShadow);
}

bool ShouldDrawlilToonFur(const FlilToonCompiledMaterialDescriptor& Descriptor)
{
	return EnumHasAnyFlags(Descriptor.PassMask, ElilToonMaterialPassMask::Fur);
}

bool ShouldDrawlilToonOutline(const FlilToonCompiledMaterialDescriptor& Descriptor)
{
	return EnumHasAnyFlags(Descriptor.PassMask, ElilToonMaterialPassMask::Outline);
}

ERasterizerCullMode GetlilToonCullMode(ElilToonCullMode CullMode)
{
	switch (CullMode)
	{
	case ElilToonCullMode::Off:
		return CM_None;
	case ElilToonCullMode::Front:
		return CM_CCW;
	case ElilToonCullMode::Back:
	default:
		return CM_CW;
	}
}

ERasterizerCullMode GetlilToonOutlineCullMode(ElilToonCullMode CullMode)
{
	switch (CullMode)
	{
	case ElilToonCullMode::Off:
		return CM_None;
	case ElilToonCullMode::Front:
		return CM_CW;
	case ElilToonCullMode::Back:
	default:
		return CM_CCW;
	}
}

ERasterizerCullMode ApplylilToonReverseCullMode(
	ERasterizerCullMode CullMode,
	const FMeshPassProcessor::FMeshDrawingPolicyOverrideSettings& OverrideSettings)
{
	const bool bReverseCullMode =
		!!(OverrideSettings.MeshOverrideFlags & EDrawingPolicyOverrideFlags::ReverseCullMode);
	return bReverseCullMode ? FMeshPassProcessor::InverseCullMode(CullMode) : CullMode;
}

ECompareFunction GetlilToonCompareFunction(ElilToonZTest ZTest)
{
	switch (ZTest)
	{
	case ElilToonZTest::Always:
		return CF_Always;
	case ElilToonZTest::Never:
		return CF_Never;
	case ElilToonZTest::NotEqual:
		return CF_NotEqual;
	case ElilToonZTest::Less:
		return CF_DepthNear;
	case ElilToonZTest::LessEqual:
		return CF_DepthNearOrEqual;
	case ElilToonZTest::Equal:
		return CF_Equal;
	case ElilToonZTest::GreaterEqual:
		return CF_DepthFartherOrEqual;
	case ElilToonZTest::Greater:
		return CF_DepthFarther;
	default:
		return CF_DepthNearOrEqual;
	}
}

ElilToonCullMode GetlilToonCullMode(const FlilToonMaterialRenderParameters& RenderParameters)
{
	return static_cast<ElilToonCullMode>(FMath::RoundToInt(RenderParameters.Shader.RenderStateControls.Y));
}

ElilToonBlendMode GetlilToonBlendMode(const FlilToonMaterialRenderParameters& RenderParameters)
{
	return static_cast<ElilToonBlendMode>(FMath::RoundToInt(RenderParameters.Shader.RenderStateControls.X));
}

bool GetlilToonZWrite(const FlilToonMaterialRenderParameters& RenderParameters)
{
	return RenderParameters.Shader.RenderStateControls.Z > 0.5f;
}

ElilToonZTest GetlilToonZTest(const FlilToonMaterialRenderParameters& RenderParameters)
{
	return static_cast<ElilToonZTest>(FMath::RoundToInt(RenderParameters.Shader.RenderStateControls.W));
}

ElilToonCullMode GetlilToonOutlineCullMode(const FlilToonMaterialRenderParameters& RenderParameters)
{
	return static_cast<ElilToonCullMode>(FMath::RoundToInt(RenderParameters.Shader.OutlineControls3.W));
}

bool GetlilToonOutlineZWrite(const FlilToonMaterialRenderParameters& RenderParameters)
{
	return RenderParameters.Shader.RenderStateControls2.W > 0.5f;
}

ElilToonZTest GetlilToonOutlineZTest(const FlilToonMaterialRenderParameters& RenderParameters)
{
	return static_cast<ElilToonZTest>(FMath::RoundToInt(RenderParameters.Shader.OutlineControls4.X));
}

ElilToonCullMode GetlilToonFurCullMode(const FlilToonMaterialRenderParameters& RenderParameters)
{
	return RenderParameters.FurCullMode;
}

bool GetlilToonFurZWrite(const FlilToonMaterialRenderParameters& RenderParameters)
{
	return RenderParameters.bFurZWrite;
}

ElilToonZTest GetlilToonFurZTest(const FlilToonMaterialRenderParameters& RenderParameters)
{
	return RenderParameters.FurZTest;
}

ECompareFunction GetlilToonStencilCompareFunction(ElilToonStencilCompare Compare)
{
	switch (Compare)
	{
	case ElilToonStencilCompare::Never:
		return CF_Never;
	case ElilToonStencilCompare::Less:
		return CF_Less;
	case ElilToonStencilCompare::Equal:
		return CF_Equal;
	case ElilToonStencilCompare::LessEqual:
		return CF_LessEqual;
	case ElilToonStencilCompare::Greater:
		return CF_Greater;
	case ElilToonStencilCompare::NotEqual:
		return CF_NotEqual;
	case ElilToonStencilCompare::GreaterEqual:
		return CF_GreaterEqual;
	case ElilToonStencilCompare::Always:
	case ElilToonStencilCompare::Disabled:
	default:
		return CF_Always;
	}
}

EStencilOp GetlilToonStencilOperation(ElilToonStencilOperation Operation)
{
	switch (Operation)
	{
	case ElilToonStencilOperation::Zero:
		return SO_Zero;
	case ElilToonStencilOperation::Replace:
		return SO_Replace;
	case ElilToonStencilOperation::IncrementSaturate:
		return SO_SaturatedIncrement;
	case ElilToonStencilOperation::DecrementSaturate:
		return SO_SaturatedDecrement;
	case ElilToonStencilOperation::Invert:
		return SO_Invert;
	case ElilToonStencilOperation::IncrementWrap:
		return SO_Increment;
	case ElilToonStencilOperation::DecrementWrap:
		return SO_Decrement;
	case ElilToonStencilOperation::Keep:
	default:
		return SO_Keep;
	}
}

bool IslilToonStencilEnabled(const FlilToonStencilRenderParameters& Stencil)
{
	if (Stencil.Compare == ElilToonStencilCompare::Disabled)
	{
		return false;
	}

	return Stencil.Compare != ElilToonStencilCompare::Always ||
		Stencil.Pass != ElilToonStencilOperation::Keep ||
		Stencil.Fail != ElilToonStencilOperation::Keep ||
		Stencil.ZFail != ElilToonStencilOperation::Keep;
}

uint64 MakelilToonDepthStencilStateKey(
	bool bWriteDepth,
	ECompareFunction DepthCompareFunction,
	const FlilToonStencilRenderParameters& Stencil)
{
	uint64 Key = bWriteDepth ? 1ull : 0ull;
	Key |= (static_cast<uint64>(DepthCompareFunction) & 0xfull) << 1;
	Key |= (static_cast<uint64>(Stencil.Compare) & 0xfull) << 5;
	Key |= (static_cast<uint64>(Stencil.Pass) & 0x7ull) << 9;
	Key |= (static_cast<uint64>(Stencil.Fail) & 0x7ull) << 12;
	Key |= (static_cast<uint64>(Stencil.ZFail) & 0x7ull) << 15;
	Key |= static_cast<uint64>(Stencil.ReadMask) << 18;
	Key |= static_cast<uint64>(Stencil.WriteMask) << 26;
	return Key;
}

FRHIDepthStencilState* GetlilToonDepthStencilStateNoStencil(bool bWriteDepth, ECompareFunction CompareFunction)
{
	if (bWriteDepth)
	{
		switch (CompareFunction)
		{
		case CF_Always:
			return TStaticDepthStencilState<true, CF_Always>::GetRHI();
		case CF_Never:
			return TStaticDepthStencilState<true, CF_Never>::GetRHI();
		case CF_NotEqual:
			return TStaticDepthStencilState<true, CF_NotEqual>::GetRHI();
		case CF_DepthNear:
			return TStaticDepthStencilState<true, CF_DepthNear>::GetRHI();
		case CF_Equal:
			return TStaticDepthStencilState<true, CF_Equal>::GetRHI();
		case CF_DepthFartherOrEqual:
			return TStaticDepthStencilState<true, CF_DepthFartherOrEqual>::GetRHI();
		case CF_DepthFarther:
			return TStaticDepthStencilState<true, CF_DepthFarther>::GetRHI();
		case CF_DepthNearOrEqual:
		default:
			return TStaticDepthStencilState<true, CF_DepthNearOrEqual>::GetRHI();
		}
	}

	switch (CompareFunction)
	{
	case CF_Always:
		return TStaticDepthStencilState<false, CF_Always>::GetRHI();
	case CF_Never:
		return TStaticDepthStencilState<false, CF_Never>::GetRHI();
	case CF_NotEqual:
		return TStaticDepthStencilState<false, CF_NotEqual>::GetRHI();
	case CF_DepthNear:
		return TStaticDepthStencilState<false, CF_DepthNear>::GetRHI();
	case CF_Equal:
		return TStaticDepthStencilState<false, CF_Equal>::GetRHI();
	case CF_DepthFartherOrEqual:
		return TStaticDepthStencilState<false, CF_DepthFartherOrEqual>::GetRHI();
	case CF_DepthFarther:
		return TStaticDepthStencilState<false, CF_DepthFarther>::GetRHI();
	case CF_DepthNearOrEqual:
	default:
		return TStaticDepthStencilState<false, CF_DepthNearOrEqual>::GetRHI();
	}
}

FRHIDepthStencilState* GetlilToonDepthStencilState(
	bool bWriteDepth,
	ECompareFunction CompareFunction,
	const FlilToonStencilRenderParameters& Stencil)
{
	if (!IslilToonStencilEnabled(Stencil))
	{
		return GetlilToonDepthStencilStateNoStencil(bWriteDepth, CompareFunction);
	}

	const uint64 StateKey = MakelilToonDepthStencilStateKey(bWriteDepth, CompareFunction, Stencil);
	struct FThreadDepthStencilStateCache
	{
		uint64 Key = MAX_uint64;
		FRHIDepthStencilState* State = nullptr;
	};
	static thread_local FThreadDepthStencilStateCache ThreadCache;
	if (ThreadCache.Key == StateKey && ThreadCache.State)
	{
		return ThreadCache.State;
	}

	static FRWLock StencilStateCacheLock;
	static TMap<uint64, FDepthStencilStateRHIRef> StencilStateCache;
	{
		FReadScopeLock ReadLock(StencilStateCacheLock);
		if (const FDepthStencilStateRHIRef* CachedState = StencilStateCache.Find(StateKey))
		{
			ThreadCache.Key = StateKey;
			ThreadCache.State = CachedState->GetReference();
			return ThreadCache.State;
		}
	}

	const ECompareFunction StencilCompareFunction = GetlilToonStencilCompareFunction(Stencil.Compare);
	const EStencilOp StencilFailOp = GetlilToonStencilOperation(Stencil.Fail);
	const EStencilOp DepthFailOp = GetlilToonStencilOperation(Stencil.ZFail);
	const EStencilOp StencilPassOp = GetlilToonStencilOperation(Stencil.Pass);
	FDepthStencilStateInitializerRHI Initializer(
		bWriteDepth,
		CompareFunction,
		true,
		StencilCompareFunction,
		StencilFailOp,
		DepthFailOp,
		StencilPassOp,
		true,
		StencilCompareFunction,
		StencilFailOp,
		DepthFailOp,
		StencilPassOp,
		Stencil.ReadMask,
		Stencil.WriteMask);

	FWriteScopeLock WriteLock(StencilStateCacheLock);
	FDepthStencilStateRHIRef* CachedState = StencilStateCache.Find(StateKey);
	if (!CachedState)
	{
		CachedState = &StencilStateCache.Add(StateKey, RHICreateDepthStencilState(Initializer));
	}
	ThreadCache.Key = StateKey;
	ThreadCache.State = CachedState->GetReference();
	return ThreadCache.State;
}

void SetlilToonDepthStencilState(
	FMeshPassProcessorRenderState& DrawRenderState,
	bool bWriteDepth,
	ECompareFunction CompareFunction,
	const FlilToonStencilRenderParameters& Stencil)
{
	DrawRenderState.SetDepthStencilState(GetlilToonDepthStencilState(bWriteDepth, CompareFunction, Stencil));
	DrawRenderState.SetStencilRef(IslilToonStencilEnabled(Stencil) ? Stencil.Ref : 0u);
}

template<EColorWriteMask ColorWriteMask, bool bUseAlphaToCoverage, bool bExpandedDebugLayout>
FRHIBlendState* GetlilToonOpaqueBlendStateForMask()
{
	constexpr EColorWriteMask MaskWriteMask = ColorWriteMask == CW_NONE ? CW_NONE : bUseAlphaToCoverage ? CW_RG : CW_RED;
	return TStaticBlendStateWriteMask<
		ColorWriteMask,
		bExpandedDebugLayout ? CW_RGBA : MaskWriteMask,
		bExpandedDebugLayout ? MaskWriteMask : CW_NONE,
		bExpandedDebugLayout ? CW_RGBA : CW_NONE,
		bExpandedDebugLayout ? CW_RGBA : CW_NONE,
		bExpandedDebugLayout ? CW_RGBA : CW_NONE,
		bExpandedDebugLayout ? CW_RGBA : CW_NONE,
		bExpandedDebugLayout ? CW_RGBA : CW_NONE,
		bUseAlphaToCoverage>::GetRHI();
}

template<bool bUseAlphaToCoverage, bool bExpandedDebugLayout>
FRHIBlendState* GetlilToonOpaqueBlendState(uint8 ColorMask)
{
	switch (ColorMask & CW_RGBA)
	{
	case 0: return GetlilToonOpaqueBlendStateForMask<CW_NONE, bUseAlphaToCoverage, bExpandedDebugLayout>();
	case 1: return GetlilToonOpaqueBlendStateForMask<CW_RED, bUseAlphaToCoverage, bExpandedDebugLayout>();
	case 2: return GetlilToonOpaqueBlendStateForMask<CW_GREEN, bUseAlphaToCoverage, bExpandedDebugLayout>();
	case 3: return GetlilToonOpaqueBlendStateForMask<static_cast<EColorWriteMask>(CW_RED | CW_GREEN), bUseAlphaToCoverage, bExpandedDebugLayout>();
	case 4: return GetlilToonOpaqueBlendStateForMask<CW_BLUE, bUseAlphaToCoverage, bExpandedDebugLayout>();
	case 5: return GetlilToonOpaqueBlendStateForMask<static_cast<EColorWriteMask>(CW_RED | CW_BLUE), bUseAlphaToCoverage, bExpandedDebugLayout>();
	case 6: return GetlilToonOpaqueBlendStateForMask<static_cast<EColorWriteMask>(CW_GREEN | CW_BLUE), bUseAlphaToCoverage, bExpandedDebugLayout>();
	case 7: return GetlilToonOpaqueBlendStateForMask<CW_RGB, bUseAlphaToCoverage, bExpandedDebugLayout>();
	case 8: return GetlilToonOpaqueBlendStateForMask<CW_ALPHA, bUseAlphaToCoverage, bExpandedDebugLayout>();
	case 9: return GetlilToonOpaqueBlendStateForMask<static_cast<EColorWriteMask>(CW_RED | CW_ALPHA), bUseAlphaToCoverage, bExpandedDebugLayout>();
	case 10: return GetlilToonOpaqueBlendStateForMask<static_cast<EColorWriteMask>(CW_GREEN | CW_ALPHA), bUseAlphaToCoverage, bExpandedDebugLayout>();
	case 11: return GetlilToonOpaqueBlendStateForMask<static_cast<EColorWriteMask>(CW_RED | CW_GREEN | CW_ALPHA), bUseAlphaToCoverage, bExpandedDebugLayout>();
	case 12: return GetlilToonOpaqueBlendStateForMask<static_cast<EColorWriteMask>(CW_BLUE | CW_ALPHA), bUseAlphaToCoverage, bExpandedDebugLayout>();
	case 13: return GetlilToonOpaqueBlendStateForMask<static_cast<EColorWriteMask>(CW_RED | CW_BLUE | CW_ALPHA), bUseAlphaToCoverage, bExpandedDebugLayout>();
	case 14: return GetlilToonOpaqueBlendStateForMask<static_cast<EColorWriteMask>(CW_GREEN | CW_BLUE | CW_ALPHA), bUseAlphaToCoverage, bExpandedDebugLayout>();
	case 15:
	default:
		return GetlilToonOpaqueBlendStateForMask<CW_RGBA, bUseAlphaToCoverage, bExpandedDebugLayout>();
	}
}

FRHIBlendState* GetlilToonOpaqueBlendState(
	uint8 ColorMask,
	bool bUseAlphaToCoverage,
	bool bExpandedDebugLayout)
{
	if (bExpandedDebugLayout)
	{
		return bUseAlphaToCoverage
			? GetlilToonOpaqueBlendState<true, true>(ColorMask)
			: GetlilToonOpaqueBlendState<false, true>(ColorMask);
	}
	return bUseAlphaToCoverage
		? GetlilToonOpaqueBlendState<true, false>(ColorMask)
		: GetlilToonOpaqueBlendState<false, false>(ColorMask);
}

EBlendFactor GetlilToonBlendFactor(ElilToonRenderBlendFactor Factor)
{
	switch (Factor)
	{
	case ElilToonRenderBlendFactor::Zero:
		return BF_Zero;
	case ElilToonRenderBlendFactor::One:
		return BF_One;
	case ElilToonRenderBlendFactor::DstColor:
		return BF_DestColor;
	case ElilToonRenderBlendFactor::SrcColor:
		return BF_SourceColor;
	case ElilToonRenderBlendFactor::OneMinusDstColor:
		return BF_InverseDestColor;
	case ElilToonRenderBlendFactor::SrcAlpha:
		return BF_SourceAlpha;
	case ElilToonRenderBlendFactor::OneMinusSrcColor:
		return BF_InverseSourceColor;
	case ElilToonRenderBlendFactor::DstAlpha:
		return BF_DestAlpha;
	case ElilToonRenderBlendFactor::OneMinusDstAlpha:
		return BF_InverseDestAlpha;
	case ElilToonRenderBlendFactor::SrcAlphaSaturate:
		return BF_SourceAlpha;
	case ElilToonRenderBlendFactor::OneMinusSrcAlpha:
	default:
		return BF_InverseSourceAlpha;
	}
}

EBlendOperation GetlilToonBlendOperation(ElilToonRenderBlendOperation Operation)
{
	switch (Operation)
	{
	case ElilToonRenderBlendOperation::Subtract:
		return BO_Subtract;
	case ElilToonRenderBlendOperation::ReverseSubtract:
		return BO_ReverseSubtract;
	case ElilToonRenderBlendOperation::Min:
		return BO_Min;
	case ElilToonRenderBlendOperation::Max:
		return BO_Max;
	case ElilToonRenderBlendOperation::Add:
	default:
		return BO_Add;
	}
}

uint64 MakelilToonBlendStateKey(
	uint8 ColorMask,
	bool bUseAlphaToCoverage,
	const FlilToonBlendRenderParameters& Blend)
{
	uint64 Key = static_cast<uint64>(ColorMask & CW_RGBA);
	Key |= (bUseAlphaToCoverage ? 1ull : 0ull) << 4;
	Key |= (static_cast<uint64>(Blend.SrcBlend) & 0xfull) << 5;
	Key |= (static_cast<uint64>(Blend.DstBlend) & 0xfull) << 9;
	Key |= (static_cast<uint64>(Blend.SrcBlendAlpha) & 0xfull) << 13;
	Key |= (static_cast<uint64>(Blend.DstBlendAlpha) & 0xfull) << 17;
	Key |= (static_cast<uint64>(Blend.BlendOp) & 0x7ull) << 21;
	Key |= (static_cast<uint64>(Blend.BlendOpAlpha) & 0x7ull) << 24;
	return Key;
}

FRHIBlendState* GetlilToonBlendState(
	uint8 ColorMask,
	bool bUseAlphaToCoverage,
	const FlilToonBlendRenderParameters& Blend,
	bool bWriteAuxiliaryTargets,
	bool bExpandedDebugLayout,
	bool bWritesBackgroundCoverage)
{
	const uint64 StateKey =
		MakelilToonBlendStateKey(ColorMask, bUseAlphaToCoverage, Blend) |
		(bWriteAuxiliaryTargets ? 1ull : 0ull) << 27 |
		(bExpandedDebugLayout ? 1ull : 0ull) << 28 |
		(bWritesBackgroundCoverage ? 1ull : 0ull) << 29;
	struct FThreadBlendStateCache
	{
		uint64 Key = MAX_uint64;
		FRHIBlendState* State = nullptr;
	};
	static thread_local FThreadBlendStateCache ThreadCache;
	if (ThreadCache.Key == StateKey && ThreadCache.State)
	{
		return ThreadCache.State;
	}

	static FRWLock BlendStateCacheLock;
	static TMap<uint64, FBlendStateRHIRef> BlendStateCache;
	{
		FReadScopeLock ReadLock(BlendStateCacheLock);
		if (const FBlendStateRHIRef* CachedState = BlendStateCache.Find(StateKey))
		{
			ThreadCache.Key = StateKey;
			ThreadCache.State = CachedState->GetReference();
			return ThreadCache.State;
		}
	}

	const EColorWriteMask ColorWriteMask = static_cast<EColorWriteMask>(ColorMask & CW_RGBA);
	const EColorWriteMask MaskWriteMask = (ColorWriteMask == CW_NONE || !bWriteAuxiliaryTargets) ? CW_NONE : (bWritesBackgroundCoverage || bUseAlphaToCoverage) ? CW_RG : CW_RED;
	const EColorWriteMask NormalWriteMask = bWriteAuxiliaryTargets && bExpandedDebugLayout ? CW_RGBA : CW_NONE;
	const EColorWriteMask CompactMaskWriteMask = bExpandedDebugLayout ? CW_NONE : MaskWriteMask;
	TStaticArray<FBlendStateInitializerRHI::FRenderTarget, 8> RenderTargetBlendStates;
	RenderTargetBlendStates[0] = FBlendStateInitializerRHI::FRenderTarget(
		GetlilToonBlendOperation(Blend.BlendOp),
		GetlilToonBlendFactor(Blend.SrcBlend),
		GetlilToonBlendFactor(Blend.DstBlend),
		GetlilToonBlendOperation(Blend.BlendOpAlpha),
		GetlilToonBlendFactor(Blend.SrcBlendAlpha),
		GetlilToonBlendFactor(Blend.DstBlendAlpha),
		ColorWriteMask);
	RenderTargetBlendStates[1] = FBlendStateInitializerRHI::FRenderTarget(
		BO_Add, BF_One, BF_Zero, BO_Add, BF_One, BF_Zero,
		bExpandedDebugLayout ? NormalWriteMask : CompactMaskWriteMask);
	RenderTargetBlendStates[2] = FBlendStateInitializerRHI::FRenderTarget(
		BO_Add, BF_One, BF_Zero, BO_Add, BF_One, BF_Zero,
		bExpandedDebugLayout ? MaskWriteMask : CW_NONE);
	for (int32 RenderTargetIndex = 3; RenderTargetIndex < 8; ++RenderTargetIndex)
	{
		RenderTargetBlendStates[RenderTargetIndex] = FBlendStateInitializerRHI::FRenderTarget(
			BO_Add, BF_One, BF_Zero, BO_Add, BF_One, BF_Zero,
			bWriteAuxiliaryTargets && bExpandedDebugLayout ? CW_RGBA : CW_NONE);
	}

	FWriteScopeLock WriteLock(BlendStateCacheLock);
	FBlendStateRHIRef* CachedState = BlendStateCache.Find(StateKey);
	if (!CachedState)
	{
		CachedState = &BlendStateCache.Add(
			StateKey,
			RHICreateBlendState(FBlendStateInitializerRHI(RenderTargetBlendStates, bUseAlphaToCoverage)));
	}
	ThreadCache.Key = StateKey;
	ThreadCache.State = CachedState->GetReference();
	return ThreadCache.State;
}

FRHIBlendState* GetlilToonGemPreBlendState(const bool bAlphaToMask, const bool bExpandedDebugLayout)
{
	FlilToonBlendRenderParameters Blend;
	Blend.SrcBlend = ElilToonRenderBlendFactor::One;
	Blend.DstBlend = ElilToonRenderBlendFactor::Zero;
	Blend.SrcBlendAlpha = ElilToonRenderBlendFactor::Zero;
	Blend.DstBlendAlpha = ElilToonRenderBlendFactor::One;
	Blend.BlendOp = ElilToonRenderBlendOperation::Add;
	Blend.BlendOpAlpha = ElilToonRenderBlendOperation::Add;
	return GetlilToonBlendState(15, bAlphaToMask, Blend, true, bExpandedDebugLayout, true);
}

bool ShouldDrawlilToonRayTracedSoftReceiver(
	const FlilToonCompiledMaterialDescriptor& Descriptor)
{
	return EnumHasAnyFlags(
		Descriptor.PassMask,
		ElilToonMaterialPassMask::RayTracedSoftReceiver);
}

bool CanUselilToonOpaqueCoverageVariant(
	const FlilToonCompiledMaterialDescriptor& Descriptor)
{
	// Dither clips even an authored Opaque material. All other coverage features
	// retained by the Opaque shader remain compile-time present there.
	return Descriptor.BlendMode == ElilToonBlendMode::Opaque &&
		!EnumHasAnyFlags(
			Descriptor.FeatureMask,
			ElilToonMaterialFeatureMask::Dither);
}
