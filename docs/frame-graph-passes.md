# Frame graph and render-pass guide

## Frame graph

`eos::render::FrameGraph` (`engine/render/include/eos/render/frame_graph.h`)
declares per-frame render passes and their transient/imported textures.

```cpp
frameGraph.beginFrame();
auto target = frameGraph.importTexture(7, {}, finalView, "final");
auto hdr = frameGraph.createTexture(5, descriptor);
frameGraph.addPass("forward")
    .write(hdr)
    .execute([&](PassContext& context) { /* record commands */ });
frameGraph.compile();
frameGraph.execute(encoder);
```

Key rules:

- `beginFrame()` clears passes and per-frame `preserve`/`imported` flags but
  keeps persistent GPU textures by caller-scoped key. Same-shaped transients
  with different keys are not aliased.
- `compile()` computes the live pass set. A pass is live if it is `sideEffect`,
  writes an imported/preserved texture, or produces a texture read by a live
  pass. If the same texture is written more than once, a read depends on the
  nearest preceding writer.
- A pass that loads existing attachment contents (`loadOp = Load`) must declare
  `.read(handle)` as well as `.write(handle)`. Reads are ordering edges.
- `importTexture` is used for the final swapchain/headless target. `preserve`
  keeps a resource visible for this frame and keeps its producer alive.
- `dumpJson()` emits resources, pass liveness, reads and writes for debugging.
- The renderer uses fixed per-frame caller-scoped keys; descriptor pooling,
  aliasing and async compute are deferred to M3.

## Pass order and attachments

`Renderer::render` declares passes in this order:

1. **Shadow** — 4 cascades, `Depth32Float` array layer per cascade, clear/store
   depth, side-effect pass.
2. **Prepass** — single-sample `Depth32Float` + `RGBA16Float` view normal +
   `R32Uint` edge group ID. It is only preserved when at least one edge group is
   enabled; with edges off the pass has no live consumer and is culled.
3. **Forward** — 4x MSAA `RGBA16Float` colour resolved to `hdrResolved` and
   4x MSAA forward depth-stencil. MSAA colour and depth are `StoreOp::Discard`
   (the resolved colour is what later passes read); stencil is cleared and
   discarded.
4. **Screen-space edges** — `EdgeMaskPass` samples prepass depth/normal/ID and
   writes an `R32Uint` mask; `EdgePass` dilates/blends edge colour into
   `hdrResolved` with alpha blending. Skipped when no edge group is enabled.
5. **Bloom** — optional dual-filter chain when `View::bloom.enabled` and the
   render target is at least 2x2. The number of half-resolution levels is
   derived from `log2(min(width, height)) - 3`, capped at
   `kBloomMaxLevels = 8`, so the screen-space glow radius stays a consistent
   fraction of the image. Level 0 uses a soft-knee threshold prefilter plus a
   Karis-average-weighted 13-tap downsample to suppress single-texel fireflies;
   later levels use the plain 13-tap filter. Each level is paired with a 9-tap
   tent upsample pass. Upsample passes additive-blend onto the previous
   downsample level; the final pass additive-blends the bloom result into
   `hdrResolved` with the configured intensity, normalised against the
   five-level 256px reference so brightness does not drift with target size.
   Bloom therefore composites after edges and before output.
6. **Output** — output transform (`View::outputTransform`), exposure and
   sRGB encode to the imported final target.

`View::bloom` defaults to `enabled = false`, `threshold = 1.0`,
`knee = 0.5`, `intensity = 0.5`, so views that do not opt in are
pixel-identical to the pre-bloom output.

### Render-pass types vs pipeline pass kinds

- Render-pass types (`RenderPassType`): shadow, prepass, forward, output,
  screen-space edges, bloom. They own attachments, load/store ops, sample
  counts and blend pipelines.
- Pipeline pass kinds (`material::PassKind`): forward, prepass, shadow,
  outline, overlay, eyebrow, custom. Outline, overlay and eyebrow draw inside
  the forward render pass against its MSAA colour/depth-stencil attachments.

Engine post passes (output, edges, bloom) own `PipelineDesc` entries with
`PipelineOwner::Output` / `Edges` / `Bloom` and do not belong to a material
definition.

## Pipeline identity and accounting

`PipelineDesc` is the canonical pipeline identity: definition or engine owner,
pass kind, feature mask, render-pass type, colour/depth formats, sample count,
vertex input layout, cull/depth/blend/stencil state and override revision. The
stencil reference is dynamic state and is normalized out of the key.

`PipelineRegistry` assigns dense `uint32_t` ids with generations. Callbacks from
replaced requests are dropped on generation mismatch. Reload/override changes
erase only the affected definition's entries and bump generations before reuse.
The renderer logs the declared pipeline count per definition at startup and on
reload (`pipelineSummaries()` exposes the declared and cached counts for tests).

## Adding a pass

1. Add a pass class next to `ShadowPass`/`ForwardPass` in
   `engine/render/include/eos/render/render_passes.h` and implement
   `addToFrameGraph` + `record` in `render_passes.cpp`.
2. Declare every attachment read/write explicitly, including load targets, and
   update `FrameStats` counters (`passes`, `draws`, `bindGroups`,
   `pipelineBinds`).
3. Create/reuse engine-owned pipelines through `PipelineDesc` and add readiness
   checks to `Renderer::prepare`, `ready` and `render`.
4. If the pass needs textures, add caller-scoped frame-graph keys and bind
   groups created after `compile()` (views are only materialized there).
5. Cover it with a golden or differential test and validation-error checks
   (native `Context::errorCount()` and the Chrome harness).
