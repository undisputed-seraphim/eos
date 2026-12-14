#pragma once

#include "eos/common.slang"
#include "eos/view.slang"
#include "eos/pass.slang"
#include "eos/object.slang"
#include "eos/shading.slang"

// Standard vertex-to-fragment block owned by the engine. Materials that need
// more data fall back to hand-written entry points.
struct StandardVaryings {
    float4 position : SV_Position;
    [[vk::location(0)]] float3 worldPosition : POSITION_WS;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float4 tangent : TANGENT;
    [[vk::location(3)]] float2 uv0 : UV;
    [[vk::location(4)]] float2 uv1 : UV1;
    [[vk::location(5)]] float4 spare0 : SPARE0;
    [[vk::location(6)]] float4 spare1 : SPARE1;
    [[vk::location(7)]] uint characterIndex : CHARACTER;
};

// Static material interface. A material supplies its shading model, a surface
// from the standard varyings, and the few values the shared pass entries need.
// The engine-owned entries are specialized by matc (fsForward<Material>), so the
// emitted WGSL entry name stays unmangled.
interface IMaterial {
    associatedtype Model : IShadingModel;

    static Model.Surface surface(StandardVaryings input, bool isFrontFace, out float alpha);
    static float alpha(float2 uv0, float2 uv1);
    static float alphaCutoff();

    // The engine needs these outside the shading model. Materials must supply
    // them explicitly so a missing override cannot silently light everything
    // as if it faced up.
    static float3 shadingNormal(Model.Surface surface);
    static float receiveShadow(Model.Surface surface);

    // Outline accessors are split by stage. Width lives in the vertex stage;
    // colour and lighting mix live in the fragment stage.
    static float outlineWidth(StandardVaryings input) { return 0.0; }
    // 0 = world-space metres, 1 = screen-space NDC units.
    static float outlineMode() { return 0.0; }
    // 0 = welded smoothed outline normal, 1 = regular vertex normal.
    static float outlineNormalSource() { return 0.0; }
    static float3 outlineColor(Model.Surface surface) { return float3(0.0, 0.0, 0.0); }
    static float outlineLightingMix(Model.Surface surface) { return 0.0; }

    // Optional eyebrow-only view push toward the camera. The eyebrow pass keeps
    // its depth test; this lets it clear the fringe without drawing through the
    // rest of the head.
    static float eyebrowDepthPush() { return 0.0; }

    // Material-specific post-processing of the shaded colour (for example an
    // override-constant gain).
    static float3 finish(Model.Surface surface, float3 color) { return color; }
};
