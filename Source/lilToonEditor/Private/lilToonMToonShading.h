#pragma once

#include "CoreMinimal.h"

/**
 * MToon's lit-to-shade transition as a window of lilToon's shadow input, the half-Lambert
 * saturate(dot(N, L) * 0.5 + 0.5): shade at or below Min, lit at or above Max, linear between.
 * lilToon draws the window [ShadowBorder - ShadowBlur / 2, ShadowBorder + ShadowBlur / 2] with
 * both ends saturated. Shared by every MToon source so they convert the same values the same way.
 */
namespace lilToon::MToonShading
{
struct FWindow
{
	float Min = 0.0f;
	float Max = 1.0f;
};

/**
 * MToon 0.x (Santarh/MToon MToonCore.cginc): the intensity dot(N, L) in [-1, 1] maps to lit at
 * lerp(1, Shift, Toony) and to shade at Shift.
 */
inline FWindow MToon0Window(const float Shift, const float Toony)
{
	return {(Shift + 1) * 0.5f, (Shift + (1 - Toony) * (1 - Shift) + 1) * 0.5f};
}

/** MToon 1.0 (vrmc_materials_mtoon): linearstep(-1 + Toony, 1 - Toony, dot(N, L) + Shift). */
inline FWindow MToon1Window(const float Shift, const float Toony)
{
	return {(Toony - Shift) * 0.5f, (2 - Toony - Shift) * 0.5f};
}

inline float ToShadowBorder(const FWindow& Window)
{
	return FMath::Clamp((Window.Max + Window.Min) * 0.5f, 0.0f, 1.0f);
}

inline float ToShadowBlur(const FWindow& Window)
{
	return FMath::Clamp(Window.Max - Window.Min, 0.0f, 1.0f);
}

/** The window lilToon draws for ShadowBorder and ShadowBlur, ends saturated like the shader. */
inline FWindow FromShadowBorderBlur(const float Border, const float Blur)
{
	return {FMath::Clamp(Border - Blur * 0.5f, 0.0f, 1.0f), FMath::Clamp(Border + Blur * 0.5f, 0.0f, 1.0f)};
}

/** MToon 1.0 Shift and Toony (Toony in [0, 1]) whose window is Window. */
inline void MToon1FromWindow(const FWindow& Window, float& OutShift, float& OutToony)
{
	OutShift = 1.0f - (Window.Min + Window.Max);
	OutToony = FMath::Clamp(1.0f - (Window.Max - Window.Min), 0.0f, 1.0f);
}

/** MToon 0.x Shift and Toony whose window is Window. A window that ends at 1 keeps Toony 0. */
inline void MToon0FromWindow(const FWindow& Window, float& OutShift, float& OutToony)
{
	OutShift = Window.Min * 2.0f - 1.0f;
	const float Range = 1.0f - OutShift;
	OutToony = Range > UE_KINDA_SMALL_NUMBER ? FMath::Clamp((2.0f - Window.Max * 2.0f) / Range, 0.0f, 1.0f) : 0.0f;
}
}
