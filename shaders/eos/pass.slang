#pragma once

// Engine-owned group 1: one dynamically-offset entry per scene pass.
//
// passViewProj is authoritative for forward, prepass, outline and shadow.
// Cascade matrices stay in the view block because shadow receivers sample
// them, but every scene pass projects with this matrix.
struct PassParams {
    float4x4 passViewProj;
    // x: width, y: height, z: 1/width, w: 1/height.
    float4 viewport;
    // x: projection[1][1], y: outline scale, z: outline mode, w: unused.
    float4 outline;
    // The active shadow cascade for shadow passes; 0 for scene passes.
    uint cascadeIndex;
    uint3 pad;
};

[[vk::binding(0, 1)]] ConstantBuffer<PassParams> pass;
