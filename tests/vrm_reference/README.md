# three-vrm reference renderer

Pinned reference environment for M2 MToon conformance. The harness renders the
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

## Status

M2.0 pins the dependency set and browser baseline. The renderer page, fixed
camera/light rig, reference capture script and comparison thresholds land in
M2.8. Until then this directory is a dependency gate, not a test target.

## Fallback

If the avatar or reference harness cannot be cleared, M2 uses the synthetic
MToon parameter cards as the conformance gate and real-VRM conformance moves to
M3. The fallback is recorded in `M2_TODO.md` rather than silently dropped.
