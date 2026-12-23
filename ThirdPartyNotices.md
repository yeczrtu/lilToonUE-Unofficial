# Third Party Notices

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

The shading model, the material property names and their defaults follow
[lilToon 2.3.4](https://github.com/lilxyzw/lilToon/tree/2.3.4). The shaders under
`Shaders/Private` port parts of `Assets/lilToon/Shader/Includes`: UV and color
adjustment, alpha mask, toon shading, light direction and limits, MatCap, rim light,
emission, outline and FakeShadow. The importer's shader table
(`UnitylilToonShaders.generated.inl`) lists the properties and passes of its shaders.

lilToon is licensed under the MIT License. Packaged plugins include its
[complete copyright and permission notice](ThirdParty/lilToon/LICENSE) and
[upstream third-party notices](ThirdParty/lilToon/UpstreamThirdPartyNotices.md).

## Unity built-in shaders

The importer converts colors with the gamma to linear formula of Unity's built-in shaders 2022.3 (`UnityCG.cginc`),
and the shaders use the fast sRGB approximation that lilToon took from the same file.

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

- The toon look uses the Oklab color space (Björn Ottosson,
  2020), which its author published in the public domain and alternatively
  under the MIT License.
- The hue adjustments use the branchless RGB/HSV conversion published by Sam
  Hocevar (2013) under the WTFPL, as lilToon does.
- The sRGB approximations follow the polynomial approximations published in
  "sRGB Approximations for HLSL" (chilliant.blogspot.com, 2012), as lilToon and
  Unity's built-in shaders do.
- The local light attenuation window follows "Real Shading in Unreal Engine 4"
  (Brian Karis, 2013), so lilToon lights fall off like UE lights.
- The exposure conversions follow the photometric definitions of ISO 2720 and
  ISO 12232 as presented in "Moving Frostbite to Physically Based Rendering"
  (Sébastien Lagarde, Charles de Rousiers, 2014), section 3.3.
