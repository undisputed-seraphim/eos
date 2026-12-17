# Benchmark baselines

Baselines are data files named `<machine>.json`, produced by `eos_bench`
(native) and `tests/web/run_bench.mjs` (Chrome). Each file records the scene,
resolution, frame counts, adapter/driver/browser metadata, CPU phase timings,
GPU per-pass timings where the adapter exposes `timestamp-query`, and
`gpu::FrameStats` counters.

Run the native and web benchmarks on the target machine with the default
120-frame warm-up and 600 measured frames at 1080p:

```sh
build/windows-release/tools/eos_bench/eos_bench.exe --scene characters \
  --machine <name> --driver <version> --output tests/bench/baselines/windows-desktop-native.json
node tests/web/run_bench.mjs \
  --app build/wasm-release/samples/03_bench/eos_bench_web.html \
  --root build/wasm-release/samples/03_bench \
  --scene characters --frames 600 --warmup 120 --width 1920 --height 1080 \
  --out tests/bench/baselines/windows-desktop-chrome.json
```
