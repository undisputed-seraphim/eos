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
- `prepareTexture(handle)` materializes a declared texture before `compile()` so
  post-pass bind groups can be built from its view and captured in per-pass
  input structs.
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

Engine post passes (output, edges, bloom) are `FullscreenPass` instances
(`engine/render/include/eos/render/fullscreen_pass.h`). Each owns its material
pack, shader modules, bind-group/pipeline layouts, a source-view-keyed bind
group cache and a `PipelineDesc` template; the renderer holds a small array of
these and checks readiness per active pass. Their `PipelineDesc` entries use
`PipelineOwner::Output` / `Edges` / `Bloom` and do not belong to a material
definition. Frame-graph pass implementations take a small per-pass input struct
captured by value and call back into material drawing through the narrow
`DrawRecorder` interface rather than a shared resource grab bag.

## Timestamps, CPU timings and counters

`gpu::TimestampQueries` owns a timestamp query set, a resolve buffer and a
three-slot mapped readback ring. GPU timing is opt-in through
`Renderer::setGpuTimingsEnabled(true)` and is a no-op when the device lacks
`timestamp-query`. Frame-graph pass descriptors receive `timestampWrites`
through `PassContext`; completed per-frame results are drained with
`takeGpuTimings()` and normally arrive one frame late. Each shadow cascade is
its own frame-graph pass, and a `frame` entry spans the first begin to the last
end. Duplicate pass names (such as a bloom level) are summed per frame.

`Renderer::setTimingsEnabled(true)` populates `RendererTimings` with prepare,
sort, batch, upload, encode and submit phase times using `core::ScopedTimer`;
disabled timers perform no clock reads. `Renderer::beginFrame()` advances the
post-pass bind-group cache epochs once per application frame, so multiple views
rendered in one frame share the cache.

`gpu::FrameStats` reports draws, real bind counts, `wgpuCalls` and the redundant
state calls skipped by the stack-scoped `DrawStateFilter`. `eos_bench` and the
web bench page consume the same counters and timings. Optional native Tracy
zones are compiled in only with `-DEOS_TRACY=ON`.

## Pipeline identity and accounting

`PipelineDesc` is the canonical pipeline identity: definition or engine owner,
pass kind, feature mask, shader content hash, render-pass type, colour/depth
formats, sample count, vertex input layout, cull/depth/blend/stencil state and
override revision. The shader content hash (entry points plus vertex/fragment
WGSL) keeps post passes with matching render state from aliasing each other.
The stencil reference is dynamic state and is normalized out of the key.

`PipelineRegistry` assigns dense `uint32_t` ids with generations. Callbacks from
replaced requests are dropped on generation mismatch. Reload/override changes
erase only the affected definition's or post-pass owner's entries and bump
generations before reuse. Post packs are reloaded through
`Renderer::reloadMaterialPack` on the same invalidation path as material packs.

Each material definition has two formal budgets: declared pass/variant entries
are a hard limit from the pack (cached variants may not exceed them), while
render-state permutations are reported against a soft warning budget
(`kPipelineStatePermutationSoftBudget`) and logged once per definition.
`pipelineSummaries()` exposes declared variants, cached variants and state
permutations for tests.

## Adding a pass

1. For a fullscreen post pass, instantiate a `FullscreenPass` with its pack,
   binding recipe and `PipelineDesc` template instead of hand-writing module,
   layout, bind-group and pipeline plumbing. For a scene pass, add a class next
   to `ShadowPass`/`ForwardPass` in
   `engine/render/include/eos/render/render_passes.h` with its own small input
   struct and implement `addToFrameGraph` + `record` in `render_passes.cpp`.
2. Declare every attachment read/write explicitly, including load targets, and
   update `FrameStats` counters (`passes`, `draws`, `bindGroups`,
   `pipelineBinds`).
3. Create/reuse engine-owned pipelines through `PipelineDesc` (with a shader
   content hash) and add readiness checks to `Renderer::prepare`, `ready` and
   `render` for active passes only.
4. If the pass needs textures, add caller-scoped frame-graph keys and build
   bind groups from views materialized with `prepareTexture()` (or after
   `compile()`) before capturing them in the per-pass input struct.
5. Cover it with a golden or differential test and validation-error checks
   (native `Context::errorCount()` and the Chrome harness).
