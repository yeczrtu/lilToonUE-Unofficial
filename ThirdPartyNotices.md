# Third Party Notices

## SDR tone mapping

The analytic tone mapping shader adapts Khronos PBR Neutral and Filament AgX
under Apache-2.0, Polyphony Digital's GT7 operator under MIT, and Allen
Pestaluky's AllenWP curve under MIT. Filament also supplies the reference
color conversion matrices.

Pinned revisions, source hashes, adaptation notes, copyright notices, and
the complete licenses are recorded in
[ThirdParty/Tonemapping/SOURCES.md](ThirdParty/Tonemapping/SOURCES.md) and its
accompanying license files. These notices and licenses are included in
packaged plugins.

## Unity material conversion

The editor-only UTS material conversion adapts formulas from
[lilxyzw/lilMaterialConverter](https://github.com/lilxyzw/lilMaterialConverter),
Copyright (c) 2021 lilxyzw, under the MIT License. This is a C++ adaptation;
the upstream Unity editor converter is not bundled or executed.

Other shader profiles were implemented from the published shader property and
sampling contracts. Pinned sources, licenses, provenance limitations, and the
decision not to reuse converters of unverified provenance are recorded in
[ThirdParty/MaterialConversion/SOURCES.md](ThirdParty/MaterialConversion/SOURCES.md).
The complete upstream notices in that directory are included in packaged plugins.
No third-party shader implementation is bundled by this feature. The known shader GUID
catalog holds only identifiers (GUIDs, shader names, tag values and property names) read from
the public repositories listed in the same file. The VRM4U material conversion likewise holds
only identifiers of VRM4U (MIT), recorded in the same file; no VRM4U code or content is bundled.

## uFBX

The source repository pins uFBX 0.21.2 source, headers, license, and a
deterministic Win64 static library under:

```text
ThirdParty/uFBX/0.21.2/
```

Packaged plugins contain only the bridge header, static library, and license
needed to build and use the Win64 module. uFBX is available under either the
MIT License or the Unlicense. The repository's `README.lilToonUE.md` records
the pinned source/library hashes and regeneration command.

## lilToon

The source repository contains upstream lilToon reference inputs under:

```text
ThirdParty/lilToon/
```

lilToon is licensed under the MIT License. Packaged plugins include its
[complete copyright and permission notice](ThirdParty/lilToon/LICENSE) and
[upstream third-party notices](ThirdParty/lilToon/UpstreamThirdPartyNotices.md).

Packaged plugins include the upstream lilToon Fur noise texture as an Unreal
Engine texture asset:

```text
Content/Textures/lil_noise_fur_2.uasset
upstream path: Assets/lilToon/Texture/lil_noise_fur_2.png
Unity GUID: 8a7dbcb2f4a32ec4297486403aee5f74
upstream PNG SHA-256: 89682c08cee076054dd022ac37aa2a303ee33cfa09984050a132db6033a39c43
```

The texture comes from the pinned lilToon 2.3.4 source and is distributed
under lilToon's MIT License in `ThirdParty/lilToon/LICENSE`.

Imported upstream metadata:

```text
version: 2.3.4
source snapshot: Assets/lilToon/Shader from the upstream 2.3.4 tag
upstream: https://github.com/lilxyzw/lilToon/tree/2.3.4
```

The files under `ThirdParty/lilToon/Source` are development-only reference inputs and are not included in packaged plugins. Their normalized SHA-256 hashes are recorded in `ThirdParty/lilToon/UPSTREAM.json`. UE-specific changes belong under `Shaders/Private`, not in the upstream snapshot.

UE dedicated renderer shader work in this repository references the upstream
lilToon shader files (`ThirdParty/lilToon/Source/*.shader`) and includes
(`ThirdParty/lilToon/Source/Includes/*.hlsl`) for behavior and parameter
mapping. Ported code names its upstream file in a comment, usually
`lilToon origin: <file>`. The most referenced files are:

```text
ThirdParty/lilToon/Source/Includes/lil_common_frag.hlsl
ThirdParty/lilToon/Source/Includes/lil_common_frag_alpha.hlsl
ThirdParty/lilToon/Source/Includes/lil_common_functions.hlsl
ThirdParty/lilToon/Source/Includes/lil_common_functions_thirdparty.hlsl
ThirdParty/lilToon/Source/Includes/lil_common_input.hlsl
ThirdParty/lilToon/Source/Includes/lil_common_macro.hlsl
ThirdParty/lilToon/Source/Includes/lil_common_vert.hlsl
ThirdParty/lilToon/Source/Includes/lil_common_vert_fur.hlsl
ThirdParty/lilToon/Source/Includes/lil_pass_depthonly.hlsl
ThirdParty/lilToon/Source/Includes/lil_pass_forward_fakeshadow.hlsl
ThirdParty/lilToon/Source/Includes/lil_pass_forward_gem.hlsl
ThirdParty/lilToon/Source/Includes/lil_pass_forward_lite.hlsl
ThirdParty/lilToon/Source/Includes/lil_pass_forward_normal.hlsl
ThirdParty/lilToon/Source/Includes/lil_pass_forward_refblur.hlsl
ThirdParty/lilToon/Source/Includes/lil_pass_shadowcaster.hlsl
ThirdParty/lilToon/Source/Includes/lil_vert_audiolink.hlsl
ThirdParty/lilToon/Source/Includes/openlit_core.hlsl
ThirdParty/lilToon/Source/lts.shader
ThirdParty/lilToon/Source/lts_gem.shader
ThirdParty/lilToon/Source/lts_ref.shader
ThirdParty/lilToon/Source/lts_ref_blur.shader
ThirdParty/lilToon/Source/ltsl.shader
```

The material property names, default values, feature structure and material
editor section names follow lilToon 2.3.4.

Referenced behavior currently includes toon light ramp shaping, layer blend operations, layer alpha handling, rim shaping, backlight shaping, MatCap layering, shadow color texture inputs, AudioLink texture/fallback/mask/local-map value shaping, AudioLink vertex deformation, fur vector shaping, fur touch shaping, IDMask dissolve transition behavior, Gem refraction/chromatic-aberration shaping, parallax occlusion mapping and the sRGB approximations. The UE files are integration ports for Unreal Engine rendering. Some functions, such as the parallax occlusion mapping loop and the sRGB conversions, follow the upstream code closely; like the rest of the port, they are used under lilToon's MIT License.

lilToon 2.3.4 bundles OpenLit 1.0.2 (`openlit_core.hlsl`, by lilxyzw), which is
dedicated to the public domain under CC0 1.0 Universal. The Built-in pipeline
light direction and spherical harmonics evaluation in `Shaders/Private` port
OpenLit's functions. CC0 places no conditions on reuse; it is acknowledged here.

## Unity built-in shaders

The Unity reference paths reproduce formulas from Unity's built-in shaders
2022.3 (`UnityCG.cginc`, `UnityStandardUtils.cginc`,
`UnityImageBasedLighting.cginc`, `UnityStandardBRDF.cginc`,
`UnityShadowLibrary.cginc`, `UnityStandardShadow.cginc` and
`Tessellation.cginc`), including formulas that lilToon took from them. Examples
are the exact gamma/linear conversions, HDR cubemap decoding, box-projected
reflection directions, the roughness-to-mip mapping, the Standard BRDF terms,
the shadow-caster normal bias, the tent shadow filter, the fog factors and the
tessellation edge factor. Both the shaders under `Shaders/Private` and the
material functions under `Content/Materials` use them. The particle importer
also reads two facts from the legacy particle shaders
(`DefaultResourcesExtra/Particle*.shader`): they read `_TintColor` and double
the result, and they expose `_InvFade`.

Unity's built-in shaders are Copyright (c) 2016 Unity Technologies and are
distributed by Unity under the MIT License. Packaged plugins include the
[complete license](ThirdParty/UnityBuiltinShaders/LICENSE).

## xxHash

The Unity package importer computes Unity's model-importer file identifiers
with XXH64. `Source/lilToonEditor/Private/UnityModelMetaParser.cpp` contains a
C++ implementation of that algorithm. xxHash is Copyright (c) 2012-2020 Yann
Collet and is licensed under the BSD 2-Clause License. Packaged plugins include
the [complete license](ThirdParty/xxHash/LICENSE).

## Published formulas

- The tone mapping compensation uses the Oklab color space (Björn Ottosson,
  2020), which its author published in the public domain and alternatively
  under the MIT License.
- The hue adjustments use the branchless RGB/HSV conversion published by Sam
  Hocevar (2013) under the WTFPL, as lilToon does.
- The sRGB approximations follow the polynomial approximations published in
  "sRGB Approximations for HLSL" (chilliant.blogspot.com, 2012), as lilToon and
  Unity's built-in shaders do.
- The Visibility Bitmask method of the lilToon Post Process Volume's ambient
  occlusion was written from the description in "Screen Space Indirect
  Lighting with Visibility Bitmask" (Olivier Therrien, Yannick Levesque,
  Guillaume Gilet, 2023). No code from the authors or from other
  implementations is included.
- The multi-bounce fill-in of that ambient occlusion uses the cubic fit
  published as equation 10 of "Practical Real-Time Strategies for Accurate
  Indirect Occlusion" (Jorge Jimenez, Xian-Chun Wu, Angelo Pesce, Adrian
  Jarabo, 2016).
- The ambient occlusion sample offsets and ray directions use the R2
  low-discrepancy sequence
  (Martin Roberts, "The Unreasonable Effectiveness of Quasirandom Sequences",
  2018).
- Normals passed between passes use the octahedral encoding described in "A
  Survey of Efficient Representations for Independent Unit Vectors" (Zina
  Cigolle, Sam Donow, Daniel Evangelakos, Michael Mara, Morgan McGuire,
  Quirin Meyer, 2014).
- The local light attenuation window follows "Real Shading in Unreal Engine 4"
  (Brian Karis, 2013), so lilToon lights fall off like UE lights.
- The exposure conversions follow the photometric definitions of ISO 2720 and
  ISO 12232 as presented in "Moving Frostbite to Physically Based Rendering"
  (Sébastien Lagarde, Charles de Rousiers, 2014), section 3.3.

## CMAA2

This plugin includes the official CMAA2 shader source under:

```text
ThirdParty/CMAA2/
```

CMAA2 is licensed under the Apache License, Version 2.0.

Imported upstream metadata:

```text
repository: https://github.com/GameTechDev/CMAA2
commit: 071c6b0857559f4e36f614362e6d2aab1b61938a
license: Apache License, Version 2.0
```

The file `ThirdParty/CMAA2/Source/CMAA2.hlsl` is preserved from upstream. `ThirdParty/CMAA2/Source/CMAA2.ush` is an Unreal shader include mirror of the same shader source with the upstream VA framework-only `MagicMacrosMagicFile.h` include disabled, because Unreal only accepts `.usf` / `.ush` virtual shader includes and the VA sample harness file is not part of this integration. The `.ush` mirror also adds a `CMAA2_EDGE_THRESHOLD_SCALE_UNIFORM` integration hook for upstream-supported runtime edge-threshold tuning. The Unreal Engine RDG wrapper shader and C++ integration code are adapted for lilToonUE.

The upstream CMAA2 shader embeds the R11G11B10 packing functions of Microsoft's
MiniEngine (DirectX-Graphics-Samples, `PixelPacking_R11G11B10.hlsli`),
Copyright (c) 2015 Microsoft, under the MIT License. Packaged plugins include
that [license](ThirdParty/CMAA2/MiniEngine.LICENSE).
