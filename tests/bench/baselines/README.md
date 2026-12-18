# Benchmark baselines and ratified budget

Baselines are data files named `windows-desktop-*.json`, produced by `eos_bench`
(native) and `tests/web/run_bench.mjs` (Chrome). Each file records the scene,
resolution, frame counts, adapter/driver/browser metadata, CPU phase timings,
GPU per-pass timings where the adapter exposes `timestamp-query`, and
`gpu::FrameStats` counters.

> Note: the committed M3.0 Windows baseline JSON files predate the throughput
> `frameTimeMs` split, `latencyMs` and `timestampResolutionNs` fields. Regenerate
> them with the commands below on the next Windows baseline run.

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
  (duplicate pass names are summed per frame), plus a `frame` span.
- `timestampResolutionNs`: observed timestamp resolution (GCD of raw timestamp
  deltas in nanoseconds). Native benchmarks request a Dawn device with
  `timestamp_quantization` disabled (and `allow_unsafe_apis`) so per-pass
  timings are not quantized to 65,536 ns. Chrome developer features are enabled
  by `benchChromeArgs`.
- `machine`, `driver`, `browser`: host/GPU driver/browser identifiers. Pass
  `--machine` and `--driver` to both native `eos_bench` and `run_bench.mjs` so
  the fields are populated.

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
and record the reason in the tracking notes.

## Reproducing baselines

Run the native and web benchmarks on the target machine with the default
120-frame warm-up and 600 measured frames at 1080p:

```sh
build/windows-release/tools/eos_bench/eos_bench.exe --scene characters \
  --machine windows-desktop --driver <version> \
  --output tests/bench/baselines/windows-desktop-native.json
build/windows-release/tools/eos_bench/eos_bench.exe --scene scale \
  --machine windows-desktop --driver <version> \
  --output tests/bench/baselines/windows-desktop-native-scale.json
node tests/web/run_bench.mjs \
  --app build/wasm-release/samples/03_bench/eos_bench_web.html \
  --root build/wasm-release/samples/03_bench \
  --scene characters --frames 600 --warmup 120 --width 1920 --height 1080 \
  --machine windows-desktop --driver <version> --require-frame-time \
  --out tests/bench/baselines/windows-desktop-chrome.json
node tests/web/run_bench.mjs \
  --app build/wasm-release/samples/03_bench/eos_bench_web.html \
  --root build/wasm-release/samples/03_bench \
  --scene scale --frames 600 --warmup 120 --width 1920 --height 1080 \
  --machine windows-desktop --driver <version> --require-frame-time \
  --out tests/bench/baselines/windows-desktop-chrome-scale.json
```

On Windows set `EOS_CHROME_EXECUTABLE` to a hardware-WebGPU Chrome/Chromium
binary; do not pass `--allow-swiftshader` for a baseline.
