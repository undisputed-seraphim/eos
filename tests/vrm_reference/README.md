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

## Status

The dependency set and browser baseline are pinned here. The renderer page,
fixed camera/light rig, reference capture script and comparison thresholds are
not implemented yet; until then this directory is a dependency gate, not a
test target.

## Fallback

If the avatar or reference harness cannot be cleared, the conformance gate
uses synthetic MToon parameter cards and real-VRM conformance moves to the next
milestone.
