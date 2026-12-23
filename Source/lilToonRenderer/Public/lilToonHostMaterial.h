#pragma once

#include "CoreMinimal.h"

/**
 * Contract between the lilToon host materials (Content/Materials/M_lilToon, M_lilToonFakeShadow), the assets that
 * instance them and lilToon's mesh pass. Every value is an ordinary material parameter; the mesh pass reads the
 * render state below from the material by these names.
 */
namespace lilToon::Host
{
	inline const TCHAR* const SurfaceTag = TEXT("lilToonSurface");
	inline const TCHAR* const FakeShadowTag = TEXT("lilToonFakeShadow");

	inline const TCHAR* const SurfaceMaterialPath = TEXT("/lilToonUE/Materials/M_lilToon.M_lilToon");
	/** Draws nothing: the material of slots that Unity hides. */
	inline const TCHAR* const HiddenMaterialPath = TEXT("/lilToonUE/Materials/M_lilToonHidden.M_lilToonHidden");
	inline const TCHAR* const FakeShadowMaterialPath = TEXT("/lilToonUE/Materials/M_lilToonFakeShadow.M_lilToonFakeShadow");

	/** Static switch, on in imported instances: gives each a render state the pipeline precache can read. */
	inline const TCHAR* const OwnStateSwitch = TEXT("OwnRenderState");

	/** Only the fake shadow material has it: direction in Unity object space, distance in meters. */
	inline const FName FakeShadowVector(TEXT("FakeShadowVector"));

	/** Vector parameters that hold render state, with the meaning of their channels. */
	namespace State
	{
		/** Present in lilToon materials only, which is how the mesh pass tells them apart. lilToon blend mode (0 opaque, 1 cutout, 2 transparent), Unity render queue, ZWrite, ZTest (ElilToonZTest). */
		inline const FName Render(TEXT("lilToonRenderState"));
		/** Unity source factor, destination factor, blend operation, color mask. */
		inline const FName Blend(TEXT("BlendState"));
		/** Stencil reference, read mask, write mask, compare function. */
		inline const FName Stencil(TEXT("StencilState"));
		/** Cull mode (0 off, 1 front, 2 back), 1 where the surface receives the scene's shadows. */
		inline const FName Surface(TEXT("SurfaceState"));
		/** Stencil pass, fail and depth fail operations. */
		inline const FName StencilOps(TEXT("StencilOps"));
		/** 1 draws the outline, its ZWrite, ZTest, cull mode. */
		inline const FName Outline(TEXT("OutlineState"));
		inline const FName OutlineBlend(TEXT("OutlineBlendState"));
		inline const FName OutlineStencil(TEXT("OutlineStencilState"));
		inline const FName OutlineStencilOps(TEXT("OutlineStencilOps"));
	}
}
