# SDR tone mapping sources

`Shaders/Private/lilToonTonemappers.ush` adapts the following published
implementations into analytic HLSL. File hashes and exact source URLs are
recorded in [UPSTREAM.json](UPSTREAM.json). The downloaded sources are reference
inputs; the plugin compiles only the adapted shader.

| Operator | Pinned upstream | License |
| --- | --- | --- |
| Khronos PBR Neutral | [KhronosGroup/ToneMapping](https://github.com/KhronosGroup/ToneMapping/tree/180b1a7bddec33f73fe41712a2963cc3ad8e5547), commit `180b1a7bddec33f73fe41712a2963cc3ad8e5547` | [Apache-2.0](PBRNeutral/LICENSE), Copyright 2024 The Khronos Group, Inc. |
| AgX | [google/filament](https://github.com/google/filament/tree/cfb8e32833013d8531e64f2bfccfe8ce815797ff), commit `cfb8e32833013d8531e64f2bfccfe8ce815797ff` | [Apache-2.0](Filament/LICENSE), Copyright 2020-2021 The Android Open Source Project |
| GT7 | [Polyphony Digital sample](https://blog.selfshadow.com/publications/s2025-shading-course/pdi/supplemental/gt7_tone_mapping.cpp), version 1.0, 2025-08-10 | [MIT](GT7/LICENSE), Copyright 2025 Polyphony Digital Inc. |
| AllenWP | [Allen Pestaluky article](https://allenwp.com/blog/2025/05/29/allenwp-tonemapping-curve/), published 2025-05-29, code-block snapshot | [MIT](AllenWP/LICENSE), Copyright 2025 Allen Pestaluky |

Khronos's `.reuse/dep5` explicitly assigns Apache-2.0 to `pbrNeutral.glsl`;
its repository-wide Markdown license does not apply to this shader.
Filament's source attributes the AgX approximation to the iolite minimal AgX
implementation and its matrices to the Blender/AgX Rec.2020 implementation;
those comments are preserved in the source snapshot.

## Adaptation details

- Operator inputs and raw outputs are linear Rec.709. Raw outputs retain
  signed and out-of-range components until conversion to the display gamut.
  Exposure and the final output transfer function are applied by the renderer.
- Khronos PBR Neutral preserves the upstream compression and desaturation constants.
- AgX uses Filament's polynomial approximation and `AgxLook::NONE`. Matrices
  are transposed from Filament's column-major construction to explicit HLSL
  rows. Its inverse outset matrix is evaluated once when preparing constants.
- Both AgX and GT7 convert Rec.709 to Rec.2020 on input and back on output.
  Conversion matrices are products of Filament's published XYZ matrices.
- GT7 uses the official SDR ICtCp algorithm: reference luminance 100 cd/m²,
  SDR paper white 250 cd/m², curve parameters `(2.5, 0.25, 0.538, 0.444, 1.280)`,
  blend ratio 0.6, chroma fade 0.98–1.16, SDR normalization 1/2.5.
  Curve initialization and target ICtCp intensity are constant-folded.
- The display adapter in `lilToonTonemapper.usf` multiplies GT7 input by
  `250 / 100 = 2.5` to convert UE's SDR-white-relative values into the
  reference implementation's 100 cd/m² framebuffer units. The existing
  reciprocal output normalization converts the result back to SDR-white
  units. This corrects an earlier integration that normalized only the
  output. It changes neither exposure nor the reference curve parameters;
  `lilToonTonemappers.ush` retains the reference algorithm's input units.
- AllenWP applies the RGB curve with contrast 1.25, high clip 16 and output
  maximum 1. CPU-side initialization is precomputed into shader constants.
- For AgX and GT7, the integration retains signed Rec.709 input through the
  conversion to their native Rec.2020 input space. Negative components are
  clamped to zero after that conversion. This preserves colors outside
  Rec.709 that have nonnegative Rec.2020 coordinates; components outside
  that nonnegative domain remain limited. Khronos PBR Neutral and AllenWP clamp
  negative components in their Rec.709 input space.
  NaN maps to zero. Input components are bounded to the finite FP16 range:
  `[-65504, 65504]` for AgX/GT7 and `[0, 65504]` for Khronos PBR Neutral/AllenWP.
  Infinities map to the corresponding bound.
- The renderer converts raw operator output to the selected display gamut
  before limiting its range. A lilToonUE adaptation reduces out-of-gamut
  chroma toward neutral while preserving linear luminance when that luminance
  is within `[0, 1]`. In-gamut colors remain unchanged; out-of-range luminance
  resolves to black or white. Luminance weights come from the destination
  RGB-to-XYZ matrix. Display gamma and the transfer function follow this step.
  This mapping is an integration adaptation, not part of the upstream curves.
- The display pass uses `LilApplyTonemapperRaw` and the destination-gamut
  mapping; there is no per-channel Rec.709 clamp. The 2026-10-14 validation and GPU timings predate this mapping change.
  The 2026-10-15 output-gamut validation also predates the GT7 display-input
  unit correction and the signed-input changes for AgX/GT7. Its matching
  reference results used the previous input assumptions and do not validate
  those integration assumptions.

The GT7 snapshot is the original downloaded C++ file, with its test harness.
The AllenWP snapshots contain the first two HTML-decoded code blocks, with
their original embedded MIT notices. `UPSTREAM.json` describes license
extraction and byte hashing for each file. The snapshots are not rewritten
when the HLSL port changes.
