# Device and browser checklist

M2 is verified on two reference backends:

- Native Linux on Mesa lavapipe (Vulkan) with the native headless tests.
- Headless Chrome for Testing (Playwright 1.61.0, Chromium WebGPU/Dawn with
  SwiftShader fallback) running the WASM build.

Real Android, iOS, Safari and Firefox hardware verification is **parked as an
M3 gate** in `M2_TODO.md` because this host has no physical devices. Keep this
checklist in the tree and run it when hardware is available; do not silently
replace it with a desktop-browser pass.

## M3 browser/device gate

### Firefox (desktop)

- [ ] Build/run the WASM samples in Firefox with WebGPU enabled.
- [ ] Record the adapter/device log and chosen forward depth-stencil path
      (`forward depth-stencil: format=... path=...`).
- [ ] Firefox wgpu may not expose `Depth32FloatStencil8` (or may select a
      24-bit fallback). Verify the renderer logs
      `path=depth24plus-stencil8-fallback` and renders correctly; if it reports
      the 32-bit path, verify `uses32BitDepth()` matches.
- [ ] Run triangle, lit cube, bloom, edges, eyebrow, shadow and glTF/VRM
      samples; check for WebGPU validation errors and depth/stencil artifacts.
- [ ] Verify the canvas resize/high-DPI path and hot-reload error handling.
- [ ] Replace or re-bless the Firefox golden set only after reviewing diffs.

### Safari / iOS

- [ ] Verify WebGPU is enabled on the target macOS/iOS version.
- [ ] Record adapter capabilities, core-limit check and depth-stencil path.
- [ ] Check `Depth32FloatStencil8` availability; exercise the
      `depth24plus-stencil8-fallback` path if absent.
- [ ] Run the same sample matrix, including VRM MToon conformance, edges,
      eyebrow stencil and bloom.
- [ ] Verify touch/orbit controls, safe-area/scaling, memory growth, suspend and
      foreground resume (surface reconfigure) on iOS.
- [ ] Confirm no WebGPU validation errors in the console and record frame time.

### Android Chrome / ChromeOS

- [ ] Smoke-test the WASM build in Chrome on Android (Dawn/Vulkan on Adreno,
      Mali or another device).
- [ ] Confirm the depth-stencil log takes the expected path:
      Android Vulkan reports Qualcomm vendor id `0x5143` and must keep the
      32-bit path rather than the native Qualcomm D3D12 workaround; web
      Qualcomm vendor strings should select `path=qualcomm-web` and the 24-bit
      fallback.
- [ ] Record frame time and WebGPU validation-error count for the VRM viewer
      (Seed-san) and bloom/edge scenes.
- [ ] Verify suspend/resume surface recreation, high-DPI resize and canvas
      presentation.
- [ ] Confirm texture compression capabilities are reported from the device;
      M2 uses RGBA8 textures regardless, KTX2/Basis is M3.

## M2 runtime checklist used on verified backends

Run for each new browser/device:

- [ ] `Renderer::initialize` logs adapter, capabilities, core-floor check and
      `forward depth-stencil: format=<enum> path=<qualcomm-d3d12|qualcomm-web|
      depth32float-stencil8|depth24plus-stencil8-fallback> ...`.
- [ ] Empty scene clears to background `(25, 25, 29)` and presents without
      validation errors.
- [ ] Native tests assert `selectForwardDepthStencil` matches
      `Renderer::depthStencilFormat()`; Chrome harnesses require the `path=`
      token in the log.
- [ ] All samples finish with `Context::errorCount() == 0` / no `[E]` console
      errors in the Chrome harness.
- [ ] `eos-matc` packs load, hot reload rejects incompatible layouts without
      corrupting the previous scene, and pending pipelines skip cleanly.
- [ ] Capture/screenshot shows no NaN/black-frame artifacts and matches the
      backend-specific goldens within the recorded thresholds.

## Parking rule

Firefox and Android/iOS/Safari device verification remain parked at the bottom
of M2.9/M3 until hardware is available. Native lavapipe and headless Chrome
remain the mandatory M2 gates; the checklist above is the M3 entry condition.
