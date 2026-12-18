# Frame graph and render-pass guide

## Frame graph

`eos::render::FrameGraph` (`engine/render/include/eos/render/frame_graph.h`)
declares per-frame render and compute passes and their transient or imported
textures and buffers.

```cpp
frameGraph.beginFrame();
auto target = frameGraph.importTexture({}, finalView, "final");
auto hdr = frameGraph.createTexture(descriptor);
auto counts = frameGraph.createBuffer({64, wgpu::BufferUsage::Storage, "counts"});
frameGraph.addComputePass("build counts")
    .write(counts)
    .execute([&](PassContext& context) { /* record compute commands */ });
frameGraph.addPass("forward")
    .read(counts)
    .write(hdr)
    .execute([&](PassContext& context) { /* record commands */ });
frameGraph.compile();
frameGraph.execute(encoder);
```

Key rules:

- `beginFrame()` clears passes and per-frame resources and advances the frame
  counter. `beginFrame(false)` resets only the per-view lists; the renderer
  advances the pool epoch once per application frame so multiple views share
  their pools and bind-group caches. Transient textures and buffers come from
  descriptor-keyed pools.
- `compile()` computes the live pass set. A pass is live if it is `sideEffect`,
  writes an imported/preserved resource, or produces a texture/buffer read by a
  live pass. If the same resource is written more than once, a read depends on
  the nearest preceding writer.
- A pass that loads existing attachment contents (`loadOp = Load`) must declare
  `.read(handle)` as well as `.write(handle)`. Reads are ordering edges. A
  compute pass writing a buffer that a later render/compute pass reads uses the
  same explicit write/read edge.
- `importTexture`/`importBuffer` wrap persistent external resources (the final
  target, CSM array, future cluster/history/deform resources). Imported
  resources are never pooled and must declare explicit write and read edges.
  The CSM array is written by each shadow cascade pass and read by forward.
- `preserve` keeps a transient visible for this frame and keeps its producer
  alive.
- Transients with the same descriptor share one pooled resource when their pass
  lifetimes do not overlap inside a frame; overlapping lifetimes receive
  distinct resources. Pool entries unused for `kTransientIdleFrames = 3` frames
  are evicted. There is no memory aliasing; pooling reuses whole resources.
- Post-pass bind groups are built inside the pass `execute` callback from
  `PassContext::view()` after `compile()`, so all post targets participate in
  lifetime-based pooling. The renderer no longer calls `prepareTexture`.
- `compile()` records validation diagnostics (accessible through
  `validationMessages()` and `dumpJson()`): live transient reads with no earlier
  writer, writes that are never read and not preserved, and imported resources
  with no read/write edges. `dumpJson()` also records per-pass cull reasons,
  pooled slots, lifetimes, pass kind and texture/buffer reads and writes. Both
  viewers accept `--dump-frame-graph`, which prints the last rendered frame
  graph JSON.
- Fixed caller-scoped keys (`createTexture(key, ...)`/`importTexture(key, ...)`)
  are gone.

## Pass order and attachments

`Renderer::render` declares passes in this order:

0. **Pre-deform** — engine-owned compute passes. `csDeform` writes per-instance
   deformed position, normal/tangent and optional outline-normal streams into
   one shared vertex arena, with compute-pipeline variants selected by the
   `skinning`/`morph` feature bits (the draw-material shaders compile one
   projection path). A companion `csBounds` pass reduces each instance's
   deformed position AABB without float atomics. Deforming draws use
   `instanceCount = 1` with arena vertex-buffer offsets; static meshes keep
   instanced batches and static UV/colour streams. Sparse morph deltas are
   stored as half-precision per-target runs built at upload (AssetResources
   builds them at asset upload), with a per-instance active-target list and a
   dispatch over active runs only. The arena is imported into the frame graph
   as a persistent buffer written by pre-deform and read by shadow, prepass,
   depth prepass and forward; the bounds buffer is read back one frame late to
   drive camera culling and cascade fitting (frame-zero falls back to the
   bind-pose/joint bounds).
1. **Shadow** — up to 4 cascades, `Depth32Float` array layer per cascade,
   clear/store depth. Each cascade has its own caster batch list (culled by the
   light-space slice box and camera-receiver extrusion test); empty cascades are
   skipped once their layer has been cleared, while the imported CSM array is an
   explicit write edge on every active cascade.
2. **Prepass** — single-sample `Depth32Float` + `RGBA16Float` view normal +
   `R32Uint` edge group ID. It is only preserved when at least one edge group is
   enabled; with edges off the pass has no live consumer and is culled.
3. **Edge mask** — when edges are active, `EdgeMaskPass` samples prepass
   depth/normal/ID and writes an `R32Uint` mask before forward; its lifetime
   ends there. `EdgePass` later dilates/blends edge colour into `hdrResolved`
   after forward. Skipped when no edge group is enabled.
4. **Optional depth prepass** — enabled by `View::depthPrepass` (off by
   default). A 4x MSAA depth-only pass clears `depthMsaa` with opaque forward
   draws; forward then loads that depth and tests at `Equal` without writing
   depth. Alpha-masked (checked from the instance specialization), stencil and
   blended forward draws stay on the normal forward path. Forward vertex WGSL
   marks `@builtin(position)` `@invariant` so the two pipelines cannot disagree
   by an ULP; packs whose forward vertex shader lacks the marker (for example
   older `eos_matc` output or third-party packs) are marked
   depth-prepass-ineligible and log once at definition load. Depth pipelines
   are opt-in: they are requested during resolve only after the first view with
   `depthPrepass` enters, which invalidates the cached scene snapshot so a
   normal view never compiles them. While either pipeline is pending or failed
   (including under fail-fast explicit `prepare()`), both passes fall back to
   the normal forward pipeline and log once, so enabling the flag never fails a
   frame or drops a draw. `batch()` snapshots the pair-readiness decision into
   each forward batch so the prepass and forward recorders cannot disagree if a
   pipeline becomes ready between them.
5. **Forward** — 4x MSAA `RGBA16Float` colour resolved to `hdrResolved` and
   4x MSAA forward depth-stencil. MSAA colour and depth are `StoreOp::Discard`
   (the resolved colour is what later passes read); stencil is cleared and
   discarded. Opaque draws are ordered by queue/priority/pipeline/material/mesh
   and then 8 logarithmic depth buckets within a mesh; the bucket range starts
   at `max(near, min(0.5, far/2))` so typical scenes use the range. Instanced
   static batches keep their persistent slot order inside each state group (the
   depth prepass is the tool for instanced overdraw); short culling gaps within
   one static group are merged into the draw span and dense index ranges are
   scanned from a bitset instead of sorting. The edge-prepass batch list is only
   built when an edge group is active.
6. **Bloom** — optional dual-filter chain when `View::bloom.enabled` and the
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
7. **Output** — output transform (`View::outputTransform`), exposure and
   sRGB encode to the imported final target.

`View::bloom` defaults to `enabled = false`, `threshold = 1.0`,
`knee = 0.5`, `intensity = 0.5`, so views that do not opt in are
pixel-identical to the pre-bloom output.

### Depth prepass decision

The 1x prepass does not feed the 4x MSAA forward depth, so the optional
`View::depthPrepass` path adds a separate 4x MSAA depth-only prepass and routes
eligible opaque forward draws through `Equal`/no-write pipelines. Measured on
the scale scene with lavapipe (median of 5 measured frames): at 1920x1080 the
GPU frame span is 281.5 ms without the prepass and 219.3 ms with it (forward
247.7 -> 154.8 ms, depth prepass 30.1 ms); at 512x512 it is 121.1 -> 112.6 ms.
A same-clock quick check on Windows D3D12 also showed the prepass reducing the
scale GPU frame (0.87 ms vs 3.62 ms). The flag stays opt-in/off by default, and
the optional prepass/equal pipelines compile lazily the first time a view opts
in rather than for every opaque material loaded.

### Render-pass types vs pipeline pass kinds

- Render-pass types (`RenderPassType`): shadow, prepass, forward, output,
  screen-space edges, bloom and depth prepass. They own attachments, load/store
  ops, sample counts and blend/pipeline state; `PipelineDesc::depthCompareEqual`
  identifies the forward-at-`Equal` pipelines used after a depth prepass.
- Pipeline pass kinds (`material::PassKind`): forward, prepass, shadow,
  outline, overlay, eyebrow, custom. Outline, overlay and eyebrow draw inside
  the forward render pass against its MSAA colour/depth-stencil attachments.

Engine post passes (output, edges, bloom) are `FullscreenPass` instances
(`engine/render/include/eos/render/fullscreen_pass.h`). `PostStack`
(`post_stack.h`) owns the fullscreen pass set, post buffers, output/edge/bloom
wiring, readiness and pipeline requests/reloading. Each pass owns its material
pack, shader modules, bind-group/pipeline layouts, a source-view-keyed bind
group cache and a `PipelineDesc` template. Their `PipelineDesc` entries use
`PipelineOwner::Output` / `Edges` / `Bloom` and do not belong to a material
definition. Frame-graph pass implementations take a small per-pass input struct
captured by value and call back into material drawing through the narrow
`DrawRecorder` interface rather than a shared resource grab bag.

### Renderer systems

`Renderer::render()` orchestrates view data, systems and the frame graph;
`renderer.cpp` stays a thin owner of registries and public API (under 2,000
lines). Systems are standalone classes, never friends of `Renderer`:

- `ViewDataBuilder` (`view_data.h`) packs camera/lighting/ambient `ViewParams`
  and the view-pass `PassParams` slots. `ShadowSystem` (`shadow_system.h`) owns
  CSM resources, caster bounds/reach input, cascade fitting, cascade
  `PassParams` slots and shadow pass inputs; it no longer owns view lighting
  data. `SceneExtractor` lives above the per-view draw list as a per-scene
  frame snapshot.
- Deformation runs before shadow through the pre-deform compute bind group
  (skin palettes, sparse morph runs, active targets, source vertices and the
  deformed arena/bounds buffers). Group 3 is bind groups v3: `ObjectData`, the
  per-frame instance-index map and `CharacterData`; joints, morph deltas and
  weights no longer live in group 3. Engine storage usage is static-asserted
  against the WebGPU Core eight-buffer-per-stage limit (vertex ≤ 3, fragment
  ≤ 4), and pack parsing rejects a material whose declared storage bindings
  exceed the limit while naming them.
- `DrawListBuilder` (`draw_list.h`) runs extract, resolve once, per-view camera
  frustum cull, sort and batch. Resolved entries cache world bounds, sort depth,
  feature masks, per-pass pipelines/queues/priorities and stencil reference.
  Camera culling uses `math::Frustum` against world AABBs; a view draw distance
  replaces the disabled far plane of the infinite reverse-Z projection and also
  bounds cascade fitting. Morph-only mesh bounds are inflated by extreme morph
  deltas, and once the GPU bounds reduction readback lands it replaces the
  conservative frame-zero fallback (per-object deformed world bounds). Outline-eligible entries scale their world-space bounds pad by the
  character's outline scale; screen-space (NDC) outlines instead expand the
  view frustum's lateral planes by the maximum outline NDC width, accounting for
  distance and aspect. Batch building never recomputes resolved values. Static
  non-deforming renderables own a persistent segment of the instance-index map,
  assigned from the pre-cull static set; dynamic items receive the per-frame
  segment after it, so culling leaves static gaps and a sort change leaves
  static ranges in place. Bridging never spans a static slot whose entry was
  rejected by the resolver cull hook (its instance index remains unmapped).
  Opaque/transparent sorting uses a deterministic index tie-break. Per-cascade
  shadow batches are built separately from the same resolved entries using a
  per-entry extrusion result, affine cascade slice tests, camera-frustum quick
  accept, empty-cascade skipping, a cached static shadow-key order invalidated
  by static membership and pipeline-registry revision, and per-frame sorting
  only for dynamic casters. Shadow gap bridging is cost-aware: a gap is merged
  only while `gap * indexCount` stays within a small index budget and contains
  no unmapped static slot.
- `PostStack` (`post_stack.h`) owns the fullscreen post passes, buffers, edge
  group packing, bloom parameter upload, output transform upload, bind groups
  and post frame-graph pass wiring.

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

`RendererTimings` reports separate `prepare`, `cull`, `sort`, `batch`,
`upload`, `encode` and `submit` phases. `gpu::FrameStats` reports draws, real
bind counts, `wgpuCalls`, redundant state skips from `DrawStateFilter`,
unresolved items, per-view culled scene items, per-cascade culled shadow casters
and depth-prepass draws/instances separately from the 1x edge prepass. `eos_bench` and the
web bench page consume the same counters and timings. Optional native Tracy
zones are compiled in only with `-DEOS_TRACY=ON`.

## Pipeline identity and accounting

`PipelineDesc` is the canonical pipeline identity: definition or engine owner,
pass kind, feature mask, shader content hash, render-pass type, colour/depth
formats, sample count, vertex input layout, cull/depth/blend/stencil state
(including the `Equal` compare flag) and override revision. The shader content
hash (entry points plus vertex/fragment WGSL) keeps post passes with matching
render state from aliasing each other.
The stencil reference is dynamic state and is normalized out of the key.

`PipelineRegistry` assigns dense `uint32_t` ids with generations. Callbacks from
replaced requests are dropped on generation mismatch. Reload/override changes
erase only the affected definition's or post-pass owner's entries and bump
generations before reuse. Post packs are reloaded through
`Renderer::reloadMaterialPack` on the same invalidation path as material packs.

Each material definition has two formal budgets: declared draw pass/variant
entries (skinning and morph select engine compute-pipeline variants instead of
multiplying draw variants, and the compute variant count is reported separately
in `DefinitionPipelineSummary::computeVariants`) and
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
4. If the pass needs textures, either create transient resources by
   descriptor or import persistent ones, and build bind groups inside the pass
   `execute` callback from `PassContext::view()` after `compile()` through the
   `FullscreenPass` cache.
5. Cover it with a golden or differential test and validation-error checks
   (native `Context::errorCount()` and the Chrome harness).
