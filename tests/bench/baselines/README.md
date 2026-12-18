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
- `cpuMs`: per-phase CPU timings (`prepare`, `sort`, `batch`, `upload`,
  `encode`, `submit`), median/p95/max.
- `gpuMsPerPass`: GPU timestamp-query milliseconds per frame-graph pass
  (duplicate pass names are summed per frame), plus a `frame` span. Pass
  `--depth-prepass` to native `eos_bench` to compare the optional 4x MSAA
  depth-only prepass against the default forward path.
- `timestampResolutionNs`: observed timestamp resolution (GCD of raw timestamp
  deltas in nanoseconds). Native benchmarks request a Dawn device with
  `timestamp_quantization` disabled (and `allow_unsafe_apis`) so per-pass
  timings are not quantized to 65,536 ns. Chrome developer features are enabled
  by `benchChromeArgs`.
- `backend`: adapter backend name (`vulkan`, `d3d12`, `webgpu`, ...). On
  Windows native baselines use `d3d12` (`EOS_GPU_BACKEND=d3d12`) to match
  Chrome's Windows WebGPU backend; the browser reports `webgpu`.
- `pacing`, `framesInFlight`, `paceMs`: how frames were paced. Native uses
  `waitany` with two frames in flight (`--pace-ms` adds an optional delay and
  switches to `waitany-paced`); the web bench uses `setimmediate` and submits
  from work-done callbacks. `run_bench.mjs` rejects runs whose throughput lands
  on a display refresh period while the GPU frame is below half of it.
- `compiler`, `buildType`, `cxxFlags`: compiler identity, CMake build type and
  the flags active for the benchmark target.
- `stats.culledItems` / `stats.culledCasters`: per-view scene items rejected by
  frustum culling and per-cascade shadow casters rejected by slice/receiver
  culling (also broken out in `stats.culledCastersPerCascade`).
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

The M3.0 baseline files cover the `characters` and `scale` scenes; the `mixed`
scene joins the benchmark suite in M3.11 and is measured against the same
ratified budget. If a later baseline exceeds a budget, scale the budget once
and record the reason in the tracking notes. Windows baselines are recorded
with the default NVIDIA driver power management (dynamic clocks, no manual
clock locking or overclock).

## Reproducing baselines

Run the native and web benchmarks on the target machine with the default
120-frame warm-up and 600 measured frames at 1080p:

```powershell
$env:EOS_GPU_BACKEND = "d3d12"  # match Chrome's Windows WebGPU backend
$bench = "build/windows-release/tools/eos_bench/RelWithDebInfo/eos_bench.exe"
& $bench --scene characters --machine windows-desktop --driver <version> `
  --output tests/bench/baselines/windows-desktop-native.json
& $bench --scene scale --machine windows-desktop --driver <version> `
  --output tests/bench/baselines/windows-desktop-native-scale.json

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
not pass `--allow-swiftshader`. `--headful` runs the same harness with a visible
window to cross-check the headless result. `--pace-ms 16.7` on `eos_bench`
reproduces a frame-clock-bound GPU condition.
