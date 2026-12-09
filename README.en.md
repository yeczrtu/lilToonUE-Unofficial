<div align="center">

# lilToonUE-Unofficial

An unofficial Unreal Engine 5 plugin that reproduces [lilToon](https://github.com/lilxyzw/lilToon), the toon shader for Unity

[![Unreal Engine 5.8 | 5.9](https://img.shields.io/badge/Unreal%20Engine-5.8%20%7C%205.9-313131?logo=unrealengine&logoColor=white)](#requirements)
[![lilToon 2.3.4](https://img.shields.io/badge/lilToon-2.3.4-EC6A9B)](https://github.com/lilxyzw/lilToon)
[![Version 1.0.0](https://img.shields.io/badge/version-1.0.0-blue)](https://github.com/yeczrtu/lilToonUE-Unofficial/releases)
[![License: MIT](https://img.shields.io/badge/license-MIT-green)](LICENSE)

[**Documentation (Japanese)**](https://liltoonue-docs.pages.dev/) · [**Download**](https://github.com/yeczrtu/lilToonUE-Unofficial/releases) · [**Report an issue**](https://github.com/yeczrtu/lilToonUE-Unofficial/issues) · [**日本語**](README.md)

</div>

Reproduces lilToon 2.3.4 (Unity 2022.3) shading in Unreal Engine 5 using a dedicated renderer.

> [!IMPORTANT]
> - This is an unofficial project with no affiliation to lilToon's author (lilxyzw). Do not contact the lilToon project about it.
> - There is no compatibility or migration between versions. Reimport from your source data after updating.
> - Whether imported models or assets may be used in UE depends on each asset's terms of use.

## Features

- **Dedicated renderer** — Reproduces shadows, rim light, MatCap, outlines, fur, gem, refraction and more (Built-in / URP / HDRP profiles).
- **UE5 integration** — Supports TAA / TSR, motion blur, Lumen, shadow maps (CSM / VSM), ray-traced shadows and MegaLights. Falls back to UE standard materials for Static Mesh, Nanite and mobile.
- **Post process & tonemapper** — Includes `lilToon Post Process Volume` (reference illuminance offset, color grading, para, glow, light wrap, diffusion, bokeh, AO / cavity) and a scene-wide SDR tonemapper (Win64).
- **Direct `.unitypackage` / `.pmx` import** — Converts meshes, textures, materials, prefabs, scenes, animations and secondary motion without Unity, plus conversion from other toon shaders and a dedicated material editor (JA / EN).

## Requirements

- **Unreal Engine**: 5.8 / 5.9 (tested on 5.8.2–5.8.4 and 5.9.0)
- **OS**: Windows 64-bit (Android arm64 / Vulkan is experimental)
- **Graphics API**: DirectX 12 (SM6) or DirectX 11 (SM5). Ray-traced shadows and AO require DX12 + hardware ray tracing
- **Building from source**: Visual Studio 2022 C++ toolchain

## Installation

### Prebuilt package (UE 5.8 / 5.9, Win64)

1. Download the ZIP for your UE version (`-UE5.8-Win64.zip` or `-UE5.9-Win64.zip`) from [Releases](https://github.com/yeczrtu/lilToonUE-Unofficial/releases).
2. Extract it to `<Project>\Plugins\lilToonUE\lilToonUE.uplugin`.
3. Launch the editor and verify it is enabled under **Edit > Plugins**.

### Building from source (UE 5.8 / 5.9)

```powershell
cd <Project>\Plugins
git clone https://github.com/yeczrtu/lilToonUE-Unofficial.git lilToonUE
```

Build `<ProjectName>Editor` for C++ projects, or select **Yes** when prompted at startup for Blueprint projects.

## Quick start

### Setting up materials

1. Create a **lilToon > lilToon Material Instance** in the Content Browser.
2. Assign it to a **lilToon Skeletal Mesh Actor** (or `lilToonSkeletalMeshComponent` / `lilToonStaticMeshComponent`).
3. Add a Directional Light to the level to preview.

> [!WARNING]
> Assign the `lilToon Material Instance` itself to each slot. Assigning a child Material Instance or Dynamic Material Instance falls back to UE standard materials. Use **Create Dynamic Material Override** for per-Actor changes.

### Importing `.unitypackage` / `.pmx`

Drag and drop a file into the Content Browser to generate assets, then place the generated `BP_<PrefabName>` in a level.

## Known limitations

- UE 5.8 and 5.9 only; other versions are not supported.
- An exact match with upstream lilToon is not guaranteed (comparison is ongoing for transparency, refraction, gem, fur, AudioLink and complex outlines).
- TAA / TSR and motion blur support only Opaque / Cutout surfaces in Scene Integrated.
- Lumen Scene registration (occluders / bounce light) and decals are not supported.
- SingleLayerWater is not supported.
- Android is experimental (Vulkan Mobile uses UE standard materials; ray-traced shadows, fur, tessellation and tonemapper selection are unavailable; UE 5.9 is untested).

## Documentation

- **Guides & settings**: [Documentation site](https://liltoonue-docs.pages.dev/) (Japanese)

## Reporting issues

Report bugs and requests on [GitHub Issues](https://github.com/yeczrtu/lilToonUE-Unofficial/issues) (not to the lilToon project). Include UE and plugin versions, graphics API, Render Path / Composite Mode and reproduction steps.

> [!CAUTION]
> Do not attach data that may not be redistributed, such as paid models or assets.

Pull requests are welcome. Read [CONTRIBUTING](.github/CONTRIBUTING.md) before submitting one.

## Repository history

This repository publishes a snapshot of a private development repository, taken at the time of release, as a new repository. The development history contained material that cannot be made public, so that material was completely removed before the snapshot was taken; none of it is included in this repository's files or commit history. This is why the commit history starts at the time of release.

## License

Licensed under the [MIT License](LICENSE). See [ThirdPartyNotices.md](ThirdPartyNotices.md) for third-party licenses.

lilToon is the work of lilxyzw. Unity is a trademark or registered trademark of Unity Technologies, and Unreal Engine is a trademark or registered trademark of Epic Games, Inc.
