# Benchmark baselines and ratified budget

Baselines are data files named `windows-desktop-*.json`, produced by `eos_bench`
(native) and `tests/web/run_bench.mjs` (Chrome). Each file records the scene,
resolution, frame counts, adapter/driver/browser metadata, CPU phase timings,
GPU per-pass timings where the adapter exposes `timestamp-query`, and
`gpu::FrameStats` counters.

## Metric definitions

- `renderMs`: CPU time spent inside `Renderer::render()`, from prepare through
  command-buffer submit. Reported as median/p95/max over measured frames.
- `frameTimeMs`: **throughput**, the median/p95/max gap between consecutive
  steady-state work-done completions. It is not submit-to-completion latency.
  The Chrome budget is defined on this throughput metric.
- `latencyMs`: submit-to-work-done completion latency for the same frame.
- `cpuMs`: per-phase CPU timings (`prepare`, `cull`, `sort`, `batch`,
  `upload`, `encode`, `submit`), median/p95/max. `cull` covers camera and shadow
  caster culling plus cascade fitting; `upload` covers GPU buffer uploads.
- `gpuMsPerPass`: GPU timestamp-query milliseconds per frame-graph pass
  (duplicate pass names are summed per frame), plus a `frame` span. Pass
  `--depth-prepass` to native `eos_bench` to compare the optional 4x MSAA
  depth-only prepass against the default forward path.
- `timestampResolutionNs`: observed timestamp resolution (GCD of raw timestamp
  deltas in nanoseconds). Native benchmarks request a Dawn device with
  `timestamp_quantization` disabled (and `allow_unsafe_apis`) so per-pass
  timings are not quantized to 65,536 ns; the actual resolution remains
  backend-dependent (for example D3D12 reports 1024 ns on the Windows host).
  Chrome developer features are enabled by `benchChromeArgs`.
- `gpuClockPolicy`: caller-recorded clock policy (`--gpu-clock-policy`), for
  example `locked` or `max-performance`; use it for A/B and regression runs.
- `gpuClockCanary`: `output` pass median divided by the 1920x1080 reference
  output median. Values above about 1.3 warn that clock ramp-down likely
  contaminated per-pass GPU timings; `gpuBusyFraction` reports GPU frame span
  over throughput gap.
- `backend`: adapter backend name (`vulkan`, `d3d12`, `webgpu`, ...). On
  Windows native baselines use `d3d12` (`EOS_GPU_BACKEND=d3d12`) to match
  Chrome's Windows WebGPU backend; the browser reports `webgpu`.
- `pacing`, `framesInFlight`, `paceMs`: how frames were paced. Native uses
  `waitany` with two frames in flight (`--pace-ms` adds an optional delay and
  switches to `waitany-paced`); the web bench uses `setimmediate` and submits
  from work-done callbacks. `run_bench.mjs` rejects runs whose throughput lands
  on a display refresh period while the GPU frame is below half of it.
- `compiler`, `buildType`, `cxxFlags`, `linkerFlags`: compiler identity, active
  CMake build type, compile flags and link flags for the benchmark target.
- `stats.unresolvedItems`, `stats.culledItems` / `stats.culledCasters`: items
  that failed scene resolution, per-view scene items rejected by frustum
  culling, and per-cascade shadow casters rejected by slice/receiver culling
  (also broken out in `stats.culledCastersPerCascade`).
- `stats.depthPrepassDraws` / `stats.depthPrepassInstances`: draws/instances in
  the optional 4x MSAA depth prepass, separate from the 1x edge prepass.
- `machine`, `driver`, `browser`: host/GPU driver/browser identifiers. Pass
  `--machine` and `--driver` to both native `eos_bench` and `run_bench.mjs` so
  the fields are populated; `run_bench.mjs` refuses `--out` without them.
  Chrome masks `vendorID`/`deviceID` to 0; rely on `description` instead.

## Ratified M3 budget

Ratified on the Windows desktop baseline class (NVIDIA GeForce RTX 3070 Ti,
driver 617.42, desktop Chrome/Edge 159 Chromium):

For the `mixed` scene at 1920x1080 on the owner's Windows GPU:
- native GPU frame ≤ 8.0 ms (median);
- native CPU `renderMs` ≤ 2.0 ms (median);
- Chrome `frameTimeMs` (throughput gap) ≤ 12.0 ms (median).

The `windows-desktop-*` baseline files cover the `characters` and `scale`
scenes; the `mixed` scene joins the benchmark suite later and is measured
against the same ratified budget. The Chrome baseline host is headless Edge 159
(Chromium); it uses the same Chromium WebGPU engine as Chrome.

The `linux-amd-igpu-*` files are a Linux AMD reference class (AMD Radeon 680M,
RADV Vulkan, Mesa 25.0.7, default GPU clock policy). They cover the same
characters/scale/scale-inside/depth-prepass native runs and headless Chromium
characters/scale runs. They are not part of the Windows budget comparison;
`gpuClockCanary` is normalized to the Windows desktop 1080p output reference, so
Linux/AMD values read above 1 by construction — compare them only within the
same Linux hardware class. If a later baseline exceeds a budget, scale the budget once
and record the reason in the tracking notes. For A/B, regression and prepass
decision runs, pin GPU clocks (for example `nvidia-smi --lock-gpu-clocks` or a
"Prefer maximum performance" profile), pass `--gpu-clock-policy locked`, and
check `gpuClockCanary <= 1.3`; otherwise a CPU-bound change can idle the GPU into
clock ramp-down and inflate every per-pass GPU timing. Default-power runs are
kept for the budget numbers if they are meant to reflect user conditions, but
compare them only with canary-aware caution.

## Reproducing baselines

Run the native and web benchmarks on the target machine with the default
120-frame warm-up and 600 measured frames at 1080p:

```powershell
$env:EOS_GPU_BACKEND = "d3d12"  # match Chrome's Windows WebGPU backend
$bench = "build/windows-release/tools/eos_bench/RelWithDebInfo/eos_bench.exe"
& $bench --scene characters --machine windows-desktop --driver <version> `
  --output tests/bench/baselines/windows-desktop-native.json
& $bench --scene scale --machine windows-desktop --driver <version> `
  --gpu-clock-policy locked `
  --output tests/bench/baselines/windows-desktop-native-scale.json
& $bench --scene scale-inside --frames 600 --warmup 120 --gpu-clock-policy locked `
  --machine windows-desktop --driver <version> `
  --output tests/bench/baselines/windows-desktop-native-scale-inside.json
& $bench --scene scale --depth-prepass --gpu-clock-policy locked `
  --machine windows-desktop --driver <version> `
  --output tests/bench/baselines/windows-desktop-native-scale-depth-prepass.json
& $bench --scene characters --depth-prepass --gpu-clock-policy locked `
  --machine windows-desktop --driver <version> `
  --output tests/bench/baselines/windows-desktop-native-characters-depth-prepass.json

$env:EOS_CHROME_EXECUTABLE = "C:\Program Files\Google\Chrome\Application\chrome.exe"
node tests/web/run_bench.mjs --app build/wasm-release/samples/03_bench/eos_bench_web.html `
  --root build/wasm-release/samples/03_bench `
  --scene characters --frames 600 --warmup 120 --width 1920 --height 1080 `
  --machine windows-desktop --driver <version> --require-frame-time `
  --out tests/bench/baselines/windows-desktop-chrome.json
node tests/web/run_bench.mjs --app build/wasm-release/samples/03_bench/eos_bench_web.html `
  --root build/wasm-release/samples/03_bench `
  --scene scale --frames 600 --warmup 120 --width 1920 --height 1080 `
  --machine windows-desktop --driver <version> --require-frame-time `
  --out tests/bench/baselines/windows-desktop-chrome-scale.json
```

Use a hardware-WebGPU Chrome/Chromium/Edge binary for the browser baselines; do
not pass `--allow-swiftshader`. On Linux hosts with a Mesa Vulkan GPU, pass
`--hardware-gpu` to add `--use-angle=vulkan --enable-features=Vulkan`; otherwise
headless Chromium falls back to SwiftShader. `--headful` runs the same harness
with a visible window to cross-check the headless result. `--pace-ms 16.7` on
`eos_bench` reproduces a frame-clock-bound GPU condition.

For the Linux/AMD reference class, build `linux-release` and `wasm-release`, do
not set `VK_ICD_FILENAMES` to `lvp_icd.json`, and use `--hardware-gpu` for the
browser runs. The files were produced with `--machine linux-amd-igpu --driver
"Mesa 25.0.7 RADV" --gpu-clock-policy default` using the same 120+600 frame
1080p settings and 7-file layout as the Windows set.

After a run on a machine with a committed baseline, check the cull CPU phase
against that baseline's median (same machine/scene, default limit +25%):

```sh
python3 tests/bench/check_bench_regression.py candidate.json \
  tests/bench/baselines/<machine>-native-<scene>.json
```

The check is manual because it compares wall-clock CPU timings; CI gates only on
counters.
