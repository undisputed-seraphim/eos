# Slang M0.9 gate

`run_gate.py` compiles `shaders/shading.slang` with `slangc` for two shading
models, validates the WGSL with `tint`, and checks the reflection JSON:

- `eosMaterial` and `eosPass` user attributes survive, with positional values.
- `params` is a 144-byte constant buffer at group 2, binding 0.
- `albedoTex` and `albedoSampler` are at group 2, bindings 1 and 2.
- `kGain` is a specialization constant with id 0.
- The two models produce different fragment code.

It then emits `slang_gate_generated.h` with the WGSL and offsets. The native and
web renderers in this directory use that header; their outputs are compared
against the goldens in `tests/image/golden`.

## Known gate finding

Slang emits `@id(0) override kGain_0` for `[[vk::constant_id(0)]]`. Tint accepts
that WGSL, but Dawn's pipeline-constant lookup does not find an override by name
when `@id` is present (reproduced with a minimal pipeline). The gate therefore
strips `@id(N) ` from the WGSL it feeds to Dawn/Chrome and keeps the raw output
as `*.raw.wgsl` for inspection. The reflection still reports the
specialization constant, and the pipeline sets `kGain_0` explicitly.
