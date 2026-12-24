<div align="center">

# lilToonUE-Unofficial

An unofficial Unreal Engine 5 plugin that reproduces [lilToon](https://github.com/lilxyzw/lilToon), the toon shader for Unity

[![Unreal Engine 5.8 | 5.9](https://img.shields.io/badge/Unreal%20Engine-5.8%20%7C%205.9-313131?logo=unrealengine&logoColor=white)](#requirements)
[![lilToon 2.3.4](https://img.shields.io/badge/lilToon-2.3.4-EC6A9B)](https://github.com/lilxyzw/lilToon)
[![Version 2.0.0-preview](https://img.shields.io/badge/version-2.0.0--preview-blue)](https://github.com/yeczrtu/lilToonUE-Unofficial/tree/Overhaul)
[![License: MIT](https://img.shields.io/badge/license-MIT-green)](LICENSE)

[**Stable 1.x**](https://github.com/yeczrtu/lilToonUE-Unofficial/tree/main) · [**1.x documentation (Japanese)**](https://liltoonue-docs.pages.dev/) · [**Report an issue**](https://github.com/yeczrtu/lilToonUE-Unofficial/issues) · [**日本語**](README.md)

</div>

Draws the core character features of lilToon 2.3.4 (Unity 2022.3) in Unreal Engine 5, as cheaply as possible.

> [!NOTE]
> This is **2.0.0-preview** (the `Overhaul` branch), which is in development. The stable version is [1.x (the `main` branch)](https://github.com/yeczrtu/lilToonUE-Unofficial/tree/main); the ZIP files under [Releases](https://github.com/yeczrtu/lilToonUE-Unofficial/releases) and the [documentation site](https://liltoonue-docs.pages.dev/) are for 1.x as well.

> [!IMPORTANT]
> - This is an unofficial project, unrelated to lilToon's author (lilxyzw). Do not send questions about it upstream.
> - Assets of 1.x are not compatible. Re-import from the original `.unitypackage`.
> - Follow the terms of the models and assets you import.

## Differences from 1.x

| | 1.x | 2.0.0-preview |
|---|---|---|
| Goal | Reproduce a wide range of lilToon | Draw the core features of characters cheaply |
| Rendering | Own components and buffers, composited into UE's image | Standard components; only the colors are drawn, straight into UE's image |
| Materials | Its own lilToon Material Instance and editor | Ordinary Material Instances |
| Import | `.unitypackage` and `.pmx`, with animations, physics bones and scenes | Characters of a `.unitypackage` only |
| Own post processing and tonemapper | Yes | No (UE's are used) |

Use 1.x if you need fur, gem, refraction, physics bones or the dedicated post processing.

### Rendering time

GPU time spent on drawing lilToon:

| Condition | 1.x | 2.0.0-preview |
|---|---:|---:|
| 1 character, no shadows | 1.00 ms | **0.16 ms** |
| 1 character, CSM shadows | 1.49 ms | **0.16 ms** |
| 1 character, VSM shadows | 1.60 ms | **0.16 ms** |
| 1 character, 8 additional lights | 2.37 ms | **0.18 ms** |
| 3 characters, no shadows | 2.24 ms | **0.26 ms** |
| 3 characters, CSM shadows | 3.73 ms | **0.27 ms** |

With the depth, shadow and lighting work that UE does for it, one character adds 0.40 to 0.57 ms of GPU time (about 1.1 to 1.8 ms in 1.x).

<sub>GeForce RTX 3070, 1920×1080, UE 5.8, no anti-aliasing, median of 9 frames. 1.x is `main` at 8b0359c, which is 1.0.1 plus one fix. The numbers depend on the avatar and its number of materials.</sub>

## How it works

Characters stay on the standard Skeletal Mesh and Static Mesh components. UE draws them as black Unlit meshes, with its own depth, velocity and shadow passes, and the plugin then paints only their colors. There are no full-screen buffers of its own; only a FakeShadow copies the part of the screen it covers. Lumen, SSR, depth of field, motion blur and TSR see ordinary meshes from the start.

## What it draws

- Main color (color correction, gradation), shadows 1 to 3, shadow color textures and masks
- Outline (width mask, vector map, vertex colors), rim light, MatCap, emission and normal map (the first of each)
- Opaque, cutout and transparent materials, alpha mask
- FakeShadow (the shadow of the fringe) and stencil, for eyes that show through hair
- UE's directional light (receiving CSM or VSM shadows), point, spot and rect lights (up to 8 per view, shadows with VSM only), sky light, Lumen GI and fog
- It follows the exposure of the scene, and compensates UE's tonemapper so that colors do not turn dull

## What it does not draw

- **Layers**: the second and later main color, normal map, MatCap and emission
- **Surface effects**: reflection, specular and anisotropy, backlight, rim shade, glitter, the normal map of a MatCap, emission gradation, shadow color LUT
- **Special rendering**: fur, gem, refraction, two-pass transparency, dither, dissolve, parallax, tessellation, distance fade
- **Others**: AudioLink, ID mask, UDIM discard

A material that uses them is imported without the effect. **Materials > Dropped Features** in the Import Report (`DA_<package name>_ImportReport`) lists what was left out.

## Requirements

- **Unreal Engine**: 5.8 / 5.9 (checked with 5.8.4 and 5.9.0; packaged games with 5.8 only)
- **OS / graphics API**: Windows 64-bit, DirectX 12 (SM6)
- **Build**: the Visual Studio 2022 C++ toolchain (there is no prebuilt package yet)

## Installation

### Building from source (UE 5.8 / 5.9)

```powershell
cd <Project>\Plugins
git clone -b Overhaul https://github.com/yeczrtu/lilToonUE-Unofficial.git lilToonUE
```

Build `<ProjectName>Editor` in a C++ project, or choose **Yes** in the prompt at startup in a Blueprint project.

### Moving from 1.x

The plugin has the same name as 1.x, so one project cannot hold both. Make a copy of the project, replace the `Plugins\lilToonUE` folder, and import the characters again.

## Usage

### Import a `.unitypackage`

Drop the file on the Content Browser. It creates meshes, textures, materials and a Blueprint for each prefab. Place `BP_<prefab name>` in a level with a Directional Light to check the result. The Animation Blueprint assigned in it reproduces the prefab's pose and blend shapes.

Only characters are imported. Animations, Animators, physics bones, particles, scenes and the features of shaders other than lilToon are not converted; a material of another shader keeps its base color and texture.

When a package does not contain the shader a material uses, set the folder of the Unity project in **Project Settings > Plugins > lilToon Import**.

### Adjust materials

Imported materials are ordinary Material Instances of `M_lilToon`. Edit the values directly, or drive them from child instances, Dynamic Material Instances and Sequencer.

- The `Use...` switches turn features on and off. A feature that is off is not part of the shader.
- The draw order (Queue), blending, stencil and the outline's on/off are in the group **10 - Render State**. Set **Enabled** of `OutlineState` to 1 to draw the outline.

### Adjust the look

**Project Settings > Plugins > lilToon** changes the look of the whole project. Console variables change the same values.

| Setting | Default | Effect | Console variable |
|---|---:|---|---|
| White Intensity | 3.5 | Brightness of white. Higher shows a whiter white and adds bloom | `r.lilToon.Look.WhiteIntensity` |
| Punch | 0.5 | Deepens dark colors. 0 keeps them as authored | `r.lilToon.Look.Punch` |
| Vibrance | 0.2 | Raises the saturation | `r.lilToon.Look.Vibrance` |
| Exposure Follow | 1 | How much characters follow the camera exposure. 0 shows the same colors at every exposure | `r.lilToon.Look.ExposureFollow` |
| Reference Illuminance | 3.14 lux | Illuminance at which colors look as authored. Raise it in scenes lit in physical units | `r.lilToon.ReferenceIlluminance` |
| Max Local Lights | 8 | Limit of additional lights per view | `r.lilToon.MaxLocalLights` |
| Cascade Shadow Bias | 1 | Bias where characters receive CSM shadows | `r.lilToon.ShadowBias` |
| Virtual Shadow Map Pages | On | Receives VSM shadows in full detail. Off is cheaper, but shadows turn coarse or disappear | `r.lilToon.ShadowPages` |

## Known limitations

- DirectX 11, mobile and MSAA are not supported: characters stay black.
- Skeletal meshes and static meshes (instances included) are supported. Meshes with Nanite enabled are not.
- Only the look of Unity's Built-in Render Pipeline is reproduced. Projects in Gamma color space are imported as Linear.
- Transparent surfaces blend in the scene's brightness, so their strength differs slightly from Unity.
- Outlines, and hair tested against stencil, are not in the depth that Lumen and SSR read.
- MatCap and rim light respond to the main light only.
- Hardware ray traced reflections show characters in their main color only.
- Of the extra materials that Unity draws over the last submesh, only the first is drawn, as an overlay material.

## Reporting issues

Report bugs and requests on [GitHub Issues](https://github.com/yeczrtu/lilToonUE-Unofficial/issues) (not to the lilToon project). As the plugin version, state the `Overhaul` branch and the commit, and include the UE version, the shadow map method (CSM / VSM) and reproduction steps.

> [!CAUTION]
> Do not attach data that may not be redistributed, such as paid models or assets.

Pull requests are welcome. Read [CONTRIBUTING](.github/CONTRIBUTING.md) before submitting one.

## Repository history

This repository publishes a snapshot of a private development repository, taken at the time of release, as a new repository. The development history contained material that cannot be made public, so that material was completely removed before the snapshot was taken; none of it is included in this repository's files or commit history. This is why the commit history starts at the time of release.

## License

Licensed under the [MIT License](LICENSE). See [ThirdPartyNotices.md](ThirdPartyNotices.md) for third-party licenses.

lilToon is the work of lilxyzw. Unity is a trademark or registered trademark of Unity Technologies, and Unreal Engine is a trademark or registered trademark of Epic Games, Inc.
