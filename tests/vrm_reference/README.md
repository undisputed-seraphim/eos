# three-vrm reference renderer

Pinned reference environment for toon conformance. The harness renders the
same VRM avatar with [`@pixiv/three-vrm`](https://github.com/pixiv/three-vrm) in
headless Chrome, then compares the eos native and Chrome captures against the
reference images.

## Pinned versions

| Component | Version |
|---|---|
| `three` | 0.187.0 |
| `@pixiv/three-vrm` | 3.6.1 |
| `playwright-core` / Chromium | 1.61.0 |
| Node | 24 (CI baseline) |

`package-lock.json` is committed so the reference renderer and the eos web
tests use the same browser family and dependency tree.

## Asset

`tests/assets/Seed-san/vrm/Seed-san.vrm`, fetched by `scripts/fetch-assets.py`:

- Source: VRM Consortium `vrm-c/vrm-specification` at commit
  `94e82dd346fa6cf0337c4421728640e5252dd38e`
- SHA-256: `624d0d554bc205bbdc33e22a68a2c3c20edebb3e573011ead8878a65e5329b23`
- License: VRM Public License 1.0. The VRM metadata declares
  `allowRedistribution: true`, `commercialUsage: corporation`,
  `avatarPermission: everyone`, `modification: allowModificationRedistribution`
  and `creditNotation: required`. Credit VirtualCast, Inc. when publishing
  reference images.

## Outline reference notes

Checked against the pinned `@pixiv/three-vrm-materials-mtoon` 3.6.1 source:

- Screen-coordinate outlines offset along the regular vertex normal in object
  space by `width * worldNormalLength / projection[1][1] * -viewZ`. The resulting
  NDC offset magnitude is `width`; eos uses the same NDC width unit.
- eos normalizes the clipped direction in pixel space and converts it back to
  NDC so horizontal, vertical and diagonal widths match on non-square
  viewports. The 16:9 `outline_screen_wide_native` test measures all three.
- three-vrm extrudes along the regular vertex normal. eos defaults to the
  CPU-welded smoothed outline normal and exposes `outlineNormalSource = 1` for
  VRM conformance.
- three-vrm adds a tiny `z += w * 1e-6` clip-space nudge. eos does the same.

## Harness and thresholds

`render.html` renders Seed-san through the pinned three-vrm/three stack in the
same canonical rig as `samples/02_vrm_viewer`: 512x512, 35 degree vertical FOV,
camera `(0, 0.95, 3.2)` looking at `(0, 0.85, 0)`, key light direction
`normalize(0.35, 0.8, 0.55)` with linear colour `(1.0, 0.96, 0.9)`, illuminance
1.0, ambient fraction 0.05 and no tone mapping or shadows. The engine uses
EV100 `-log2(1.2)` so physical exposure is exactly 1.0 at that light unit.

`capture.mjs` drives the page in headless Chrome and writes the reference PNG.
The committed reference is `tests/image/golden/seed_san_three_vrm_512.png`
(credit VirtualCast, Inc. per the VRM Public License metadata). Regenerate it
with:

```sh
node tests/vrm_reference/capture.mjs --out tests/image/golden/seed_san_three_vrm_512.png
```

Conformance scoring masks to pixels that differ from the clear colour
`(25, 25, 29)` in either image, so differences are measured on the character
rather than diluted by the background. Thresholds live beside the native and
Chrome tests in `tests/CMakeLists.txt`:

| Capture | Native RMSE / max delta | Chrome RMSE / max delta |
|---|---|---|
| Canonical front, key from front-right | `0.030 / 115` | `0.030 / 135` |
| Three-quarter, side key light (`camera_yaw=0.55`, `light_yaw=-1.1`, `light_pitch=0.55`) | `0.032 / 110` | `0.032 / 110` |
| Fixed-step spring capture (`spring_steps=30`, head pose yaw `0.55`, pitch `-0.35`) | `0.032 / 140` | `0.032 / 140` |

Each backend also compares against its own exact golden with the default
`rmse <= 0.002`, `max_delta <= 2`. Remaining differences are concentrated on
outlines, PBR-fallback metal/glass parts and software rasterizer edge filtering.

Plain glTF skinning/morph references (`RiggedFigure` at animation time 1.0 and
`AnimatedMorphCube` at 2.2) are rendered by the same page with the eos glTF
viewer rig and PBCel toon shading, then scored on the masked character region:
`rmse <= 0.085`, `max_delta <= 135` for `RiggedFigure` and `rmse <= 0.082`,
`max_delta <= 112` for `AnimatedMorphCube` (clear colour `(25, 25, 28)`).

Regenerate the extra references with:

```sh
node tests/vrm_reference/capture.mjs --out tests/image/golden/seed_san_three_vrm_3q_512.png \
  --camera-yaw 0.55 --light-yaw -1.1 --light-pitch 0.55
node tests/vrm_reference/capture.mjs --out tests/image/golden/seed_san_three_vrm_spring_512.png \
  --spring-steps 30
node tests/vrm_reference/capture.mjs --model /tests/assets/RiggedFigure/RiggedFigure.gltf \
  --animation-time 1.0 --out tests/image/golden/rigged_figure_three_js_512.png
node tests/vrm_reference/capture.mjs --model /tests/assets/AnimatedMorphCube/AnimatedMorphCube.gltf \
  --animation-time 2.2 --out tests/image/golden/animated_morph_cube_three_js_512.png
```

## Fallback

If the avatar or reference harness cannot be cleared, the conformance gate
uses synthetic MToon parameter cards and real-VRM conformance moves to the next
milestone.
