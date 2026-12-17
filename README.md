# eos

[![CI](https://github.com/undisputed-seraphim/eos/actions/workflows/ci.yml/badge.svg?branch=master)](https://github.com/undisputed-seraphim/eos/actions/workflows/ci.yml)

eos is a toon-first rendering engine built on WebGPU. It aims for Filament-class
features with a much smaller codebase: one GPU API everywhere (Dawn natively,
emdawnwebgpu on the web), user-programmable shading models written in Slang and
compiled to WGSL, and cel / physically-based cel shading as the primary shading
model. PBR is just another shading model, not the architectural center.

`DESIGN.md` explains the choices; `IMPLEMENTATION_PLAN.md` has the milestones.
The repository currently covers the foundation and core-renderer milestones:
GPU context/surface, frame graph, material compiler and runtime, glTF loading,
and a native/Chrome image-test harness.

Committed guides:

- [`docs/material-authoring.md`](docs/material-authoring.md): material packs,
  attributes, bindings, pass state, variants and hot reload.
- [`docs/shading-models.md`](docs/shading-models.md): `IShadingModel` and
  `IMaterial` reference, built-in PBCel/MToon/Unlit models.
- [`docs/frame-graph-passes.md`](docs/frame-graph-passes.md): frame-graph rules,
  pass order, MSAA/prepass/bloom resources and pipeline identity.
- [`docs/device-checklist.md`](docs/device-checklist.md): Android/iOS/Safari and
  Firefox M3 verification checklist.

## Dependencies

Build:

- Boost 1.90 or newer
- SDL3 (app shell only; the engine core does not include it)
- quill 13 or newer (native log writer thread; the web build uses the minimal
  stderr backend instead)
- Vulkan loader (for the native Dawn static library)
- Dawn native libraries and headers, plus the matching `emdawnwebgpu` package
- Slang (`slangc` and `libslang`)
- Emscripten/emsdk for the WASM build
- Python 3 for the dependency scripts and the material compiler

The engine targets WebGPU Core, which means Vulkan 1.1-class hardware on
native Vulkan. Adapters that only expose compatibility mode / Vulkan 1.0 are
rejected.

Tests and tools:

- lavapipe (Mesa's software Vulkan driver) for native headless tests
- Node and Playwright (`playwright-core`) with a Chrome for Testing build
- `zstd`/image tooling is not required for the current test suite

Prebuilt Dawn, emdawnwebgpu and Slang are installed into the gitignored
`third_party/prebuilt/` tree:

```sh
python3 scripts/fetch-deps.py
```

The pinned glTF test assets are installed into the gitignored `tests/assets/`
tree:

```sh
python3 scripts/fetch-assets.py
```

Boost, SDL3 and quill are expected externally, in the dependency prefix
(`~/.local` by default). Configure with `-DEOS_ENABLE_QUILL=OFF` to build
without quill; the default stderr backend remains usable.

The lock file carries Linux x86_64, Windows x86_64, macOS x86_64/arm64, and
Dawn iOS assets. Linux and WASM are built and tested locally; CI also builds
Windows with MSVC. `fetch-deps.py` writes one manifest per platform; CMake
selects the host manifest by default (`-DEOS_PREBUILT_PLATFORM=ios-aarch64` for
a cross build).

## Build and test

```sh
./scripts/run-m0.sh
```

This fetches the binary dependencies and test assets, builds the Linux and WASM
configurations, and runs the native, Chrome and Slang tests. The main presets are:

```sh
cmake --preset linux-debug
cmake --build --preset linux-debug
ctest --preset linux-debug
```

Release WASM artifacts are size-checked in CI:

```sh
cmake --preset wasm-release
cmake --build --preset wasm-release
python3 scripts/check-wasm-size.py --build-dir build/wasm-release
```

## Samples and shaders

- `samples/00_triangle`: foundation sample (linear HDR scene + sRGB output).
- `samples/01_lit_cube`: material pipeline, depth/normal/ID prepass, 4x MSAA and
  output transforms using a procedural cube.
- `samples/01_gltf_viewer`: DamagedHelmet glTF viewer with native and headless
  Chrome goldens.
- `samples/02_vrm_viewer`: VRM avatar viewer with native and headless Chrome
  goldens.
- `tools/eos_bench` and `samples/03_bench`: JSON benchmark harness (`scale` and
  `characters` scenes) shared by native and Chrome runs.
- `materials/*.slang` and `shaders/eos/*.slang`: Slang material sources. CMake
  runs `tools/eos-matc/eos_matc.py` to produce WGSL, reflection JSON and an
  embedded generated header. `eos_matc.py --watch` recompiles on source changes;
  the windowed samples poll the generated JSON to hot-reload the material.
