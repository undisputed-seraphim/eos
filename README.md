# eos

[![CI](https://github.com/undisputed-seraphim/eos/actions/workflows/ci.yml/badge.svg?branch=master)](https://github.com/undisputed-seraphim/eos/actions/workflows/ci.yml)

eos is a toon-first rendering engine built on WebGPU. It aims for Filament-class
features with a much smaller codebase: one GPU API everywhere (Dawn natively,
emdawnwebgpu on the web), user-programmable shading models written in Slang and
compiled to WGSL, and cel / physically-based cel shading as the primary shading
model. PBR is just another shading model, not the architectural center.

`DESIGN.md` explains the choices; `IMPLEMENTATION_PLAN.md` has the milestones.
The repository is currently at M0: foundations and risk spikes.

## Dependencies

Build:

- Boost 1.90 or newer
- SDL3 (app shell only; the engine core does not include it)
- Vulkan loader (for the native Dawn static library)
- Dawn native libraries and headers, plus the matching `emdawnwebgpu` package
- Slang (`slangc` and `libslang`)
- Emscripten/emsdk for the WASM build

The engine targets WebGPU Core, which means Vulkan 1.1-class hardware on
native Vulkan. Adapters that only expose compatibility mode / Vulkan 1.0 are
rejected.

Tests and tools:

- lavapipe (Mesa's software Vulkan driver) for native headless tests
- Node and Playwright (`playwright-core`) with a Chrome for Testing build
- Python 3 for the Slang gate

Prebuilt Dawn, emdawnwebgpu and Slang are installed into the gitignored
`third_party/prebuilt/` tree:

```sh
python3 scripts/fetch-deps.py
```

Boost and SDL3 are expected externally, in the dependency prefix
(`~/.local` by default).

The lock file carries Linux x86_64, Windows x86_64, macOS x86_64/arm64, and
Dawn iOS assets. Linux and WASM are built and tested locally; CI also builds
Windows with MSVC. `fetch-deps.py` writes one manifest per platform; CMake
selects the host manifest by default (`-DEOS_PREBUILT_PLATFORM=ios-aarch64` for
a cross build).
