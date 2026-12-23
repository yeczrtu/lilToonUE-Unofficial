#pragma once

#include "CoreMinimal.h"

// Render state values as the host materials store them. Compare functions keep Unity's near and far meaning.

enum class ElilToonCullMode : uint8
{
	Off = 0,
	Front = 1,
	Back = 2
};

enum class ElilToonZTest : uint8
{
	Always = 0,
	Less = 1,
	LessEqual = 2,
	Equal = 3,
	GreaterEqual = 4,
	Greater = 5,
	Never = 6,
	NotEqual = 7
};

enum class ElilToonRenderBlendFactor : uint8
{
	Zero = 0,
	One = 1,
	DstColor = 2,
	SrcColor = 3,
	OneMinusDstColor = 4,
	SrcAlpha = 5,
	OneMinusSrcColor = 6,
	DstAlpha = 7,
	OneMinusDstAlpha = 8,
	SrcAlphaSaturate = 9,
	OneMinusSrcAlpha = 10
};

enum class ElilToonRenderBlendOperation : uint8
{
	Add = 0,
	Subtract = 1,
	ReverseSubtract = 2,
	Min = 3,
	Max = 4
};

enum class ElilToonStencilCompare : uint8
{
	Disabled = 0,
	Never = 1,
	Less = 2,
	Equal = 3,
	LessEqual = 4,
	Greater = 5,
	NotEqual = 6,
	GreaterEqual = 7,
	Always = 8
};

enum class ElilToonStencilOperation : uint8
{
	Keep = 0,
	Zero = 1,
	Replace = 2,
	IncrementSaturate = 3,
	DecrementSaturate = 4,
	Invert = 5,
	IncrementWrap = 6,
	DecrementWrap = 7
};
