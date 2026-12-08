#pragma once

// Material bind group (group 2). Shared by the colour and prepass fragment
// stages so both apply the same alpha test.
struct MaterialParams {
    float4 baseColor;
    float alphaCutoff;
};

[[vk::binding(0, 2)]] ConstantBuffer<MaterialParams> params;
[[vk::binding(1, 2)]] Texture2D<float4> albedoTex;
[[vk::binding(2, 2)]] SamplerState albedoSampler;
