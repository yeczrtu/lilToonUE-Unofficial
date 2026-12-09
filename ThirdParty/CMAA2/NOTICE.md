# CMAA2 Notice

Source: https://github.com/GameTechDev/CMAA2

Imported commit: 071c6b0857559f4e36f614362e6d2aab1b61938a

License: Apache License, Version 2.0

Imported files:

```text
ThirdParty/CMAA2/Source/CMAA2.hlsl
ThirdParty/CMAA2/Source/CMAA2.ush
ThirdParty/CMAA2/LICENSE
ThirdParty/CMAA2/MiniEngine.LICENSE
```

Upstream CMAA2 embeds the R11G11B10 packing functions of Microsoft's MiniEngine
(DirectX-Graphics-Samples, `PixelPacking_R11G11B10.hlsli`), Copyright (c) 2015
Microsoft, under the MIT License. `MiniEngine.LICENSE` holds that license.

`Source/CMAA2.hlsl` is preserved from upstream for reference. `Source/CMAA2.ush` is an Unreal shader include mirror of the same shader source with the upstream VA framework-only `MagicMacrosMagicFile.h` include disabled, because Unreal only accepts `.usf` / `.ush` virtual shader includes and the VA sample harness file is not part of this integration. The `.ush` mirror also adds a `CMAA2_EDGE_THRESHOLD_SCALE_UNIFORM` integration hook so lilToonUE can use the upstream-supported runtime edge-threshold tuning path for toon outlines. The Unreal Engine RDG shader wrapper and integration code in this plugin are adapted for lilToonUE and are not part of the upstream CMAA2 project.
