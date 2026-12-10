#pragma once

struct ViewParams {
    float4x4 viewProj;
    // World-to-view matrix (rigid). The upper-left 3x3 rotates normals into
    // view space for the prepass and for view-space outline work.
    float4x4 view;
    // xyz: unit direction towards the light, w: illuminance in lux.
    float4 lightDirIntensity;
    // rgb: light color.
    float4 lightColor;
    // xyz: camera position, w: exposure multiplier.
    float4 cameraPosExposure;
    // rgb: ambient irradiance in physical units, w: unused.
    float4 ambient;
    // One light-space view-projection per cascade.
    float4x4 shadowMatrices[4];
    // x..w: far distance of cascades 0..3.
    float4 cascadeSplits;
    // x..w: world units per shadow texel for cascades 0..3.
    float4 cascadeTexelSize;
    // x..w: NDC depth change per world unit along the light for cascades 0..3.
    float4 cascadeDepthScale;
    // x: depth-bias texels, y: normal-offset texels, z: cascade count,
    // w: one over the shadow-map size.
    float4 shadowParams;
};

[[vk::binding(0, 0)]] ConstantBuffer<ViewParams> view;
