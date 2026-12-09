#include "lilToonPSOPrecacheState.h"

#include "HAL/CriticalSection.h"
#include "Misc/ScopeRWLock.h"
#include "lilToonCompiledMaterial.h"
#include "lilToonMaterialDefinition.h"

namespace
{
uint8 ClampByte(const int32 Value)
{
	return static_cast<uint8>(FMath::Clamp(Value, 0, 255));
}

uint8 ClampColorMask(const int32 Value)
{
	return static_cast<uint8>(FMath::Clamp(Value, 0, 15));
}

FlilToonPSOPrecachePassState BuildPassState(
	const ElilToonCullMode CullMode,
	const bool bZWrite,
	const ElilToonZTest ZTest,
	const bool bAlphaToMask,
	const int32 ColorMask,
	const ElilToonRenderBlendFactor SrcBlend,
	const ElilToonRenderBlendFactor DstBlend,
	const ElilToonRenderBlendFactor SrcBlendAlpha,
	const ElilToonRenderBlendFactor DstBlendAlpha,
	const ElilToonRenderBlendOperation BlendOp,
	const ElilToonRenderBlendOperation BlendOpAlpha,
	const int32 StencilRef,
	const int32 StencilReadMask,
	const int32 StencilWriteMask,
	const ElilToonStencilCompare StencilCompare,
	const ElilToonStencilOperation StencilPass,
	const ElilToonStencilOperation StencilFail,
	const ElilToonStencilOperation StencilZFail)
{
	FlilToonPSOPrecachePassState State;
	State.CullMode = CullMode;
	State.ZTest = ZTest;
	State.SrcBlend = SrcBlend;
	State.DstBlend = DstBlend;
	State.SrcBlendAlpha = SrcBlendAlpha;
	State.DstBlendAlpha = DstBlendAlpha;
	State.BlendOp = BlendOp;
	State.BlendOpAlpha = BlendOpAlpha;
	State.StencilCompare = StencilCompare;
	State.StencilPass = StencilPass;
	State.StencilFail = StencilFail;
	State.StencilZFail = StencilZFail;
	State.ColorMask = ClampColorMask(ColorMask);
	State.StencilRef = ClampByte(StencilRef);
	State.StencilReadMask = ClampByte(StencilReadMask);
	State.StencilWriteMask = ClampByte(StencilWriteMask);
	State.bZWrite = bZWrite ? 1u : 0u;
	State.bAlphaToMask = bAlphaToMask ? 1u : 0u;
	return State;
}

uint32 HashPassState(const FlilToonPSOPrecachePassState& State)
{
	uint32 Hash = GetTypeHash(static_cast<uint8>(State.CullMode));
	Hash = HashCombineFast(Hash, GetTypeHash(static_cast<uint8>(State.ZTest)));
	Hash = HashCombineFast(Hash, GetTypeHash(static_cast<uint8>(State.SrcBlend)));
	Hash = HashCombineFast(Hash, GetTypeHash(static_cast<uint8>(State.DstBlend)));
	Hash = HashCombineFast(Hash, GetTypeHash(static_cast<uint8>(State.SrcBlendAlpha)));
	Hash = HashCombineFast(Hash, GetTypeHash(static_cast<uint8>(State.DstBlendAlpha)));
	Hash = HashCombineFast(Hash, GetTypeHash(static_cast<uint8>(State.BlendOp)));
	Hash = HashCombineFast(Hash, GetTypeHash(static_cast<uint8>(State.BlendOpAlpha)));
	Hash = HashCombineFast(Hash, GetTypeHash(static_cast<uint8>(State.StencilCompare)));
	Hash = HashCombineFast(Hash, GetTypeHash(static_cast<uint8>(State.StencilPass)));
	Hash = HashCombineFast(Hash, GetTypeHash(static_cast<uint8>(State.StencilFail)));
	Hash = HashCombineFast(Hash, GetTypeHash(static_cast<uint8>(State.StencilZFail)));
	Hash = HashCombineFast(Hash, GetTypeHash(State.ColorMask));
	Hash = HashCombineFast(Hash, GetTypeHash(State.StencilRef));
	Hash = HashCombineFast(Hash, GetTypeHash(State.StencilReadMask));
	Hash = HashCombineFast(Hash, GetTypeHash(State.StencilWriteMask));
	Hash = HashCombineFast(Hash, GetTypeHash(State.bZWrite));
	return HashCombineFast(Hash, GetTypeHash(State.bAlphaToMask));
}

uint32 HashState(const FlilToonPSOPrecacheState& State)
{
	uint32 Hash = HashPassState(State.Main);
	Hash = HashCombineFast(Hash, GetTypeHash(State.MainOffsetFactor));
	Hash = HashCombineFast(Hash, GetTypeHash(State.MainOffsetUnits));
	Hash = HashCombineFast(Hash, GetTypeHash(State.PreOffsetFactor));
	Hash = HashCombineFast(Hash, GetTypeHash(State.PreOffsetUnits));
	Hash = HashCombineFast(Hash, GetTypeHash(State.OutlineOffsetFactor));
	Hash = HashCombineFast(Hash, GetTypeHash(State.OutlineOffsetUnits));

	Hash = HashCombineFast(Hash, HashPassState(State.Pre));
	Hash = HashCombineFast(Hash, HashPassState(State.Outline));
	Hash = HashCombineFast(Hash, HashPassState(State.Fur));
	Hash = HashCombineFast(Hash, GetTypeHash(State.PassMask));
	Hash = HashCombineFast(Hash, GetTypeHash(static_cast<uint8>(State.BlendMode)));
	Hash = HashCombineFast(Hash, GetTypeHash(static_cast<uint8>(State.ShaderProfile)));
	Hash = HashCombineFast(Hash, GetTypeHash(static_cast<uint8>(State.MaterialRole)));
	Hash = HashCombineFast(Hash, GetTypeHash(State.bOutlineDeleteMesh));
	Hash = HashCombineFast(Hash, GetTypeHash(State.bTessellation));
	Hash = HashCombineFast(Hash, GetTypeHash(State.bAmbientOcclusionReceiveMask));
	if (EnumHasAnyFlags(
			static_cast<ElilToonMaterialPassMask>(State.PassMask),
			ElilToonMaterialPassMask::Fur | ElilToonMaterialPassMask::FurPre))
	{
		Hash = HashCombineFast(Hash, GetTypeHash(State.FurOffsetFactor));
		Hash = HashCombineFast(Hash, GetTypeHash(State.FurOffsetUnits));
		Hash = HashCombineFast(Hash, GetTypeHash(State.bFurZClip));
	}
	return Hash;
}

struct FlilToonPSOPrecacheStateRegistry
{
	FRWLock Lock;
	TArray<FlilToonPSOPrecacheState> States;
	TMap<uint32, TArray<uint16>> HashBuckets;
};

FlilToonPSOPrecacheStateRegistry& GetRegistry()
{
	static FlilToonPSOPrecacheStateRegistry Registry;
	return Registry;
}
}

static_assert(
	sizeof(FlilToonPSOPrecachePassState) == 18u,
	"The PSO pass state must remain byte-packed.");
static_assert(
	sizeof(FlilToonPSOPrecacheState) <= 128u,
	"The complete PSO state must remain compact.");

bool FlilToonPSOPrecachePassState::operator==(
	const FlilToonPSOPrecachePassState& Other) const
{
	return CullMode == Other.CullMode &&
		ZTest == Other.ZTest &&
		SrcBlend == Other.SrcBlend &&
		DstBlend == Other.DstBlend &&
		SrcBlendAlpha == Other.SrcBlendAlpha &&
		DstBlendAlpha == Other.DstBlendAlpha &&
		BlendOp == Other.BlendOp &&
		BlendOpAlpha == Other.BlendOpAlpha &&
		StencilCompare == Other.StencilCompare &&
		StencilPass == Other.StencilPass &&
		StencilFail == Other.StencilFail &&
		StencilZFail == Other.StencilZFail &&
		ColorMask == Other.ColorMask &&
		StencilRef == Other.StencilRef &&
		StencilReadMask == Other.StencilReadMask &&
		StencilWriteMask == Other.StencilWriteMask &&
		bZWrite == Other.bZWrite &&
		bAlphaToMask == Other.bAlphaToMask;
}

bool FlilToonPSOPrecacheState::operator==(const FlilToonPSOPrecacheState& Other) const
{
	const bool bUsesFur = EnumHasAnyFlags(
		static_cast<ElilToonMaterialPassMask>(PassMask),
		ElilToonMaterialPassMask::Fur | ElilToonMaterialPassMask::FurPre);
	return MainOffsetFactor == Other.MainOffsetFactor &&
		MainOffsetUnits == Other.MainOffsetUnits &&
		PreOffsetFactor == Other.PreOffsetFactor &&
		PreOffsetUnits == Other.PreOffsetUnits &&
		OutlineOffsetFactor == Other.OutlineOffsetFactor &&
		OutlineOffsetUnits == Other.OutlineOffsetUnits &&
		Main == Other.Main &&
		Pre == Other.Pre &&
		Outline == Other.Outline &&
		Fur == Other.Fur &&
		PassMask == Other.PassMask &&
		BlendMode == Other.BlendMode &&
		ShaderProfile == Other.ShaderProfile &&
		MaterialRole == Other.MaterialRole &&
		bOutlineDeleteMesh == Other.bOutlineDeleteMesh &&
		bTessellation == Other.bTessellation &&
		bAmbientOcclusionReceiveMask == Other.bAmbientOcclusionReceiveMask &&
		(!bUsesFur ||
			(FurOffsetFactor == Other.FurOffsetFactor &&
			 FurOffsetUnits == Other.FurOffsetUnits &&
			 bFurZClip == Other.bFurZClip));
}

FlilToonPSOPrecacheState lilToon::PSOPrecacheState::Build(
	const FlilToonMaterialDefinition& Definition)
{
	const FlilToonRenderStateMaterialParameters& Main = Definition.RenderState;
	const FlilToonOutlineMaterialParameters& Outline = Definition.Outline;
	const FlilToonFurMaterialParameters& Fur = Definition.Fur;
	const FlilToonCompiledMaterialDescriptor Descriptor =
		lilToon::CompiledMaterial::BuildDescriptor(Definition, 0u);

	FlilToonPSOPrecacheState State;
	State.MainOffsetFactor = Main.OffsetFactor;
	State.MainOffsetUnits = Main.OffsetUnits;
	State.PreOffsetFactor = Main.PreOffsetFactor;
	State.PreOffsetUnits = Main.PreOffsetUnits;
	State.OutlineOffsetFactor = Outline.OutlineOffsetFactor;
	State.OutlineOffsetUnits = Outline.OutlineOffsetUnits;
	State.Main = BuildPassState(
		Main.CullMode,
		Main.bZWrite,
		Main.ZTest,
		Main.bAlphaToMask,
		Main.ColorMask,
		Main.SrcBlend,
		Main.DstBlend,
		Main.SrcBlendAlpha,
		Main.DstBlendAlpha,
		Main.BlendOp,
		Main.BlendOpAlpha,
		Main.StencilRef,
		Main.StencilReadMask,
		Main.StencilWriteMask,
		Main.StencilComp,
		Main.StencilPass,
		Main.StencilFail,
		Main.StencilZFail);
	State.Pre = BuildPassState(
		Main.PreCullMode,
		Main.bPreZWrite,
		Main.PreZTest,
		Main.bPreAlphaToMask,
		Main.PreColorMask,
		Main.PreSrcBlend,
		Main.PreDstBlend,
		Main.PreSrcBlendAlpha,
		Main.PreDstBlendAlpha,
		Main.PreBlendOp,
		Main.PreBlendOpAlpha,
		Main.PreStencilRef,
		Main.PreStencilReadMask,
		Main.PreStencilWriteMask,
		Main.PreStencilComp,
		Main.PreStencilPass,
		Main.PreStencilFail,
		Main.PreStencilZFail);
	State.Outline = BuildPassState(
		Outline.OutlineCullMode,
		Outline.bOutlineZWrite,
		Outline.OutlineZTest,
		Outline.bOutlineAlphaToMask,
		Outline.OutlineColorMask,
		Outline.OutlineSrcBlend,
		Outline.OutlineDstBlend,
		Outline.OutlineSrcBlendAlpha,
		Outline.OutlineDstBlendAlpha,
		Outline.OutlineBlendOp,
		Outline.OutlineBlendOpAlpha,
		Outline.OutlineStencilRef,
		Outline.OutlineStencilReadMask,
		Outline.OutlineStencilWriteMask,
		Outline.OutlineStencilComp,
		Outline.OutlineStencilPass,
		Outline.OutlineStencilFail,
		Outline.OutlineStencilZFail);
	State.Fur = BuildPassState(
		Fur.FurCullMode,
		Fur.bFurZWrite,
		Fur.FurZTest,
		Fur.bFurAlphaToMask,
		Fur.FurColorMask,
		Fur.FurSrcBlend,
		Fur.FurDstBlend,
		Fur.FurSrcBlendAlpha,
		Fur.FurDstBlendAlpha,
		Fur.FurBlendOp,
		Fur.FurBlendOpAlpha,
		Fur.FurStencilRef,
		Fur.FurStencilReadMask,
		Fur.FurStencilWriteMask,
		Fur.FurStencilComp,
		Fur.FurStencilPass,
		Fur.FurStencilFail,
		Fur.FurStencilZFail);
	State.PassMask = static_cast<uint16>(Descriptor.PassMask);
	State.BlendMode = Main.BlendMode;
	State.ShaderProfile = Definition.Import.ShaderProfile;
	State.MaterialRole = Main.MaterialRole;
	State.bOutlineDeleteMesh = Outline.bOutlineDeleteMesh ? 1u : 0u;
	State.bTessellation = Descriptor.bUsesTessellation ? 1u : 0u;
	State.bAmbientOcclusionReceiveMask = Main.AmbientOcclusionReceive < 1.0f ? 1u : 0u;
	if (Descriptor.bUsesFur)
	{
		State.FurOffsetFactor = Fur.FurOffsetFactor;
		State.FurOffsetUnits = Fur.FurOffsetUnits;
		State.bFurZClip = Fur.bFurZClip ? 1u : 0u;
	}
	return State;
}

uint16 lilToon::PSOPrecacheState::Register(const FlilToonPSOPrecacheState& State)
{
	FlilToonPSOPrecacheStateRegistry& Registry = GetRegistry();
	const uint32 Hash = HashState(State);
	{
		FReadScopeLock ReadLock(Registry.Lock);
		if (const TArray<uint16>* Bucket = Registry.HashBuckets.Find(Hash))
		{
			for (const uint16 StateId : *Bucket)
			{
				if (Registry.States[static_cast<int32>(StateId) - 1] == State)
				{
					return StateId;
				}
			}
		}
	}

	FWriteScopeLock WriteLock(Registry.Lock);
	TArray<uint16>& Bucket = Registry.HashBuckets.FindOrAdd(Hash);
	for (const uint16 StateId : Bucket)
	{
		if (Registry.States[static_cast<int32>(StateId) - 1] == State)
		{
			return StateId;
		}
	}
	if (Registry.States.Num() >= MaxStateId)
	{
		return DefaultStateId;
	}

	const uint16 StateId = static_cast<uint16>(Registry.States.Add(State) + 1);
	Bucket.Add(StateId);
	return StateId;
}

uint16 lilToon::PSOPrecacheState::Register(const FlilToonMaterialDefinition& Definition)
{
	return Register(Build(Definition));
}

bool lilToon::PSOPrecacheState::Find(
	const uint16 StateId,
	FlilToonPSOPrecacheState& OutState)
{
	if (StateId == DefaultStateId)
	{
		static const FlilToonPSOPrecacheState DefaultState = Build(FlilToonMaterialDefinition());
		OutState = DefaultState;
		return true;
	}
	if (StateId > MaxStateId)
	{
		return false;
	}

	FlilToonPSOPrecacheStateRegistry& Registry = GetRegistry();
	FReadScopeLock ReadLock(Registry.Lock);
	const int32 StateIndex = static_cast<int32>(StateId) - 1;
	if (!Registry.States.IsValidIndex(StateIndex))
	{
		return false;
	}
	OutState = Registry.States[StateIndex];
	return true;
}
