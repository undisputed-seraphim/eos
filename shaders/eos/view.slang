#pragma once

struct ViewParams {
    float4x4 viewProj;
    // xyz: unit direction towards the light, w: illuminance in lux.
    float4 lightDirIntensity;
    // rgb: light color.
    float4 lightColor;
    // xyz: camera position, w: exposure multiplier.
    float4 cameraPosExposure;
};

[[vk::binding(0, 0)]] ConstantBuffer<ViewParams> view;
