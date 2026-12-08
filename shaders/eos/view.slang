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
};

[[vk::binding(0, 0)]] ConstantBuffer<ViewParams> view;
