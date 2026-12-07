# Slang gate

`run_gate.py` compiles `shaders/shading.slang` with `slangc` for two shading
models, validates the WGSL with `tint`, and checks the reflection JSON:

- `eosMaterial` and `eosPass` user attributes survive, with positional values
  including a string argument.
- `params` is a 144-byte constant buffer at group 2, binding 0.
- `albedoTex` and `albedoSampler` are at group 2, bindings 1 and 2.
- Per-stage usage is read from the reflection `bindings[].used` flags: `params`
  is used in both stages, while texture/sampler/override are fragment-only.
- `kGain` is a specialization constant with id 0.
- The two models produce different fragment code.
- A second generic entry point is compiled with `-specialize` for both models
  and must produce different WGSL.

It then emits `slang_gate_generated.h` with the WGSL and offsets. The native and
web renderers in this directory use that header; their outputs are compared
against the goldens in `tests/image/golden`.

Reflection does not expose texture sample type or sampler filterability. The
renderer declares them explicitly (`Float` texture, `Filtering` sampler), so
material metadata will have to carry those conventions rather than deriving them
from Slang.

## Override constants

Slang emits `@id(0) override kGain_0` for `[[vk::constant_id(0)]]`. WebGPU keys
an override with `@id(N)` by the decimal string `"N"`, so the renderer sets the
pipeline constant with `key = "0"` and keeps Slang's WGSL unchanged.

The image tests render once with the default value (`1.0`) and once with a
non-default value (`0.5`), then assert that the two images differ. The goldens
use the default value; the difference check is what proves the override is
actually applied.
