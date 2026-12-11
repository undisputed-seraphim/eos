#include "eos/object.slang"
#include "eos/material.slang"

// Per-cascade light matrix. The shadow pass has no colour output; the fragment
// stage only exists to apply the same alpha test as the visible material.
struct ShadowView {
    float4x4 viewProj;
};

[[vk::binding(3, 0)]] ConstantBuffer<ShadowView> shadowView;

struct VSOut {
    float4 position : SV_Position;
    float2 uv : UV;
};

[shader("vertex")]
VSOut vsMain(
    float3 position : POSITION,
    float3 normal : NORMAL,
    float2 uv : UV,
    float4 tangent : TANGENT,
    uint instance : SV_InstanceID) {
    ObjectData object = objects[instance];
    VSOut out;
    out.position = mul(shadowView.viewProj, mul(object.model, float4(position, 1.0)));
    out.uv = uv;
    return out;
}

[shader("fragment")]
void fsMain(VSOut input) {
    const float4 texel = albedoTex.Sample(albedoSampler, input.uv);
    if (texel.a * params.baseColor.a < params.alphaCutoff)
        discard;
}
