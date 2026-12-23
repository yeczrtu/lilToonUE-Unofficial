<div align="center">

# lilToonUE-Unofficial

An unofficial Unreal Engine 5 plugin that reproduces [lilToon](https://github.com/lilxyzw/lilToon), the toon shader for Unity

[![Unreal Engine 5.8 | 5.9](https://img.shields.io/badge/Unreal%20Engine-5.8%20%7C%205.9-313131?logo=unrealengine&logoColor=white)](#requirements)
[![lilToon 2.3.4](https://img.shields.io/badge/lilToon-2.3.4-EC6A9B)](https://github.com/lilxyzw/lilToon)
[![Version 2.0.0-preview](https://img.shields.io/badge/version-2.0.0--preview-blue)](https://github.com/yeczrtu/lilToonUE-Unofficial/releases)
[![License: MIT](https://img.shields.io/badge/license-MIT-green)](LICENSE)

[**Documentation (Japanese)**](https://liltoonue-docs.pages.dev/) · [**Download**](https://github.com/yeczrtu/lilToonUE-Unofficial/releases) · [**Report an issue**](https://github.com/yeczrtu/lilToonUE-Unofficial/issues) · [**日本語**](README.md)

</div>

Draws the core character features of lilToon 2.3.4 (Unity 2022.3) in Unreal Engine 5, as cheaply as possible.

> [!IMPORTANT]
> - This is an unofficial project, unrelated to lilToon's author (lilxyzw). Do not send questions about it upstream.
> - Assets of 1.x are not compatible. Re-import from the original data when you update.
> - Follow the terms of the models and assets you import.

## How it works

Characters stay on the standard Skeletal Mesh and Static Mesh components. UE draws them as black Unlit meshes, with its own depth, velocity and shadow passes, and the plugin then paints only their colors in one pass. There are no full-screen buffers of its own. Lumen, SSR, depth of field, motion blur and TSR see ordinary meshes from the start.

## What it draws

- Main color (color correction, gradation), shadows 1 to 3, shadow color textures and masks
- Outline (width mask, vector map, vertex colors), rim light, MatCap, emission and normal map (the first of each)
- Opaque, cutout and transparent materials, alpha mask
- FakeShadow (the shadow of the fringe) and stencil, for eyes that show through hair
- UE's directional light (receiving CSM or VSM shadows), point, spot and rect lights (up to 8 per view, shadows with VSM only), sky light, Lumen GI and fog
- It follows the exposure of the scene, and compensates UE's tonemapper so that colors do not turn dull

## What it does not draw

2nd and 3rd layers, the second normal map, MatCap and emission, reflection and specular, backlight, rim shade, fur, gem, refraction, AudioLink, glitter, dissolve, parallax, ID mask, UDIM discard, tessellation and distance fade. A material that uses them is imported without the effect, and the Import Report lists what was left out.

## Requirements

- **Unreal Engine**: 5.8 / 5.9
- **OS / graphics API**: Windows 64-bit, DirectX 12 (SM6)
- **To build from source**: the Visual Studio 2022 C++ toolchain

## Installation

```powershell
cd <Project>\Plugins
git clone -b Overhaul https://github.com/yeczrtu/lilToonUE-Unofficial.git lilToonUE
```

Build `<ProjectName>Editor` in a C++ project, or choose **Yes** in the prompt at startup in a Blueprint project.

## Usage

### Import a `.unitypackage`

Drop the file on the Content Browser. It creates meshes, textures, materials and a Blueprint for each prefab. Place `BP_<prefab name>` in a level to check the result. The Animation Blueprint assigned in it reproduces the prefab's pose and blend shapes.

Only characters are imported. Animations, Animators, physics bones, particles, scenes and the features of shaders other than lilToon are not converted; a material of another shader keeps its base color and texture.

When a package does not contain the shader a material uses, set the folder of the Unity project in **Project Settings > Plugins > lilToon Import**.

### Adjust materials

Imported materials are ordinary Material Instances of `M_lilToon`. Edit the values directly, or drive them from child instances, Dynamic Material Instances and Sequencer. The `Use...` switches turn features on and off; a feature that is off is not part of the shader.

### Adjust the look

**Project Settings > Plugins > lilToon** has the level of white, contrast, saturation, how much characters follow the exposure, and the reference illuminance (3.14 lux by default; raise it in scenes lit in physical units).

## Known limitations

- MSAA, mobile and DirectX 11 are not supported: characters stay black.
- Transparent surfaces blend in the scene's brightness, so their strength differs slightly from Unity.
- Outlines, and hair tested against stencil, are not in the depth that Lumen and SSR read.
- MatCap and rim light respond to the main light only.
- Hardware ray traced reflections show characters in their main color only.
- Of the extra materials that Unity draws over the last submesh, only the first is drawn, as an overlay material.

## Reporting issues

Report bugs and requests on [GitHub Issues](https://github.com/yeczrtu/lilToonUE-Unofficial/issues) (not to the lilToon project). Include UE and plugin versions, the shadow map method (CSM / VSM) and reproduction steps.

> [!CAUTION]
> Do not attach data that may not be redistributed, such as paid models or assets.

Pull requests are welcome. Read [CONTRIBUTING](.github/CONTRIBUTING.md) before submitting one.

## Repository history

This repository publishes a snapshot of a private development repository, taken at the time of release, as a new repository. The development history contained material that cannot be made public, so that material was completely removed before the snapshot was taken; none of it is included in this repository's files or commit history. This is why the commit history starts at the time of release.

## License

Licensed under the [MIT License](LICENSE). See [ThirdPartyNotices.md](ThirdPartyNotices.md) for third-party licenses.

lilToon is the work of lilxyzw. Unity is a trademark or registered trademark of Unity Technologies, and Unreal Engine is a trademark or registered trademark of Epic Games, Inc.
