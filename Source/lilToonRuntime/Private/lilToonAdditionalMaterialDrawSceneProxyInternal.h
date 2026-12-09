#pragma once

#include "CoreMinimal.h"

namespace lilToon::AdditionalMaterialDraw::Internal
{
inline bool TryMakeMeshBatchUserIndex(const int32 PassIndex, int32& OutUserIndex)
{
	constexpr uint32 Magic = 0x4c550000u;
	constexpr int32 Capacity = 0xffff;
	OutUserIndex = INDEX_NONE;
	if (PassIndex < 0 || PassIndex >= Capacity)
	{
		return false;
	}
	OutUserIndex = static_cast<int32>(Magic | static_cast<uint32>(PassIndex));
	return true;
}

inline bool TryGetPassIndexFromMeshBatchUserIndex(
	const int32 UserIndex,
	int32& OutPassIndex)
{
	constexpr uint32 Mask = 0xffff0000u;
	constexpr uint32 Magic = 0x4c550000u;
	constexpr int32 Capacity = 0xffff;
	OutPassIndex = INDEX_NONE;
	const uint32 Encoded = static_cast<uint32>(UserIndex);
	if ((Encoded & Mask) != Magic)
	{
		return false;
	}
	OutPassIndex = static_cast<int32>(Encoded & ~Mask);
	return OutPassIndex < Capacity;
}

inline bool TryMakeStaticMeshId(
	const int32 NumSections,
	const int32 SectionIndex,
	const int32 AdditionalPassOrdinal,
	uint16& OutMeshId)
{
	OutMeshId = 0;
	if (NumSections <= 0 || SectionIndex < 0 ||
		SectionIndex >= NumSections || AdditionalPassOrdinal < 0)
	{
		return false;
	}
	const uint64 MeshId = static_cast<uint64>(SectionIndex) +
		static_cast<uint64>(NumSections) *
			(static_cast<uint64>(AdditionalPassOrdinal) + 2ull);
	if (MeshId > MAX_uint16)
	{
		return false;
	}
	OutMeshId = static_cast<uint16>(MeshId);
	return true;
}

inline bool CanAppendDynamicMeshBatches(
	const uint64 BaseAndOverlayBatchUpperBound,
	const uint64 ExistingAdditionalBatchCount,
	const uint64 CandidateAdditionalBatchCount)
{
	constexpr uint64 Capacity = static_cast<uint64>(MAX_uint16) + 1ull;
	return BaseAndOverlayBatchUpperBound <= Capacity &&
		ExistingAdditionalBatchCount <= Capacity - BaseAndOverlayBatchUpperBound &&
		CandidateAdditionalBatchCount <= Capacity - BaseAndOverlayBatchUpperBound - ExistingAdditionalBatchCount;
}
}
