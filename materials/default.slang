#include "eos/common.slang"
#include "eos/view.slang"
#include "eos/object.slang"
#include "eos/material.slang"
#include "eos/shading.slang"

[__AttributeUsage(_AttributeTargets.Function)]
struct eosQueue {
    int value;
};
[__AttributeUsage(_AttributeTargets.Function)]
struct eosCull {
    string value;
};
[__AttributeUsage(_AttributeTargets.Function)]
struct eosDepthTest {
    int value;
};
[__AttributeUsage(_AttributeTargets.Function)]
struct eosDepthWrite {
    int value;
};
[__AttributeUsage(_AttributeTargets.Function)]
struct eosBlend {
    string value;
};

// Override constant used by the override golden. The default of 1.0 keeps the
// normal material unchanged; the runtime keys it by @id(0).
[[vk::constant_id(0)]] const float kGain = 1.0;

struct VSOut {
    float4 position : SV_Position;
    float3 normal : NORMAL;
    float2 uv : UV;
};

[shader("vertex")]
VSOut vsMain(
    float3 position : POSITION,
    float3 normal : NORMAL,
    float2 uv : UV,
    uint instance : SV_InstanceID) {
    ObjectData object = objects[instance];
    VSOut out;
    out.position = mul(view.viewProj, mul(object.model, float4(position, 1.0)));
    out.normal = normalize(mul(object.normalMatrix, float4(normal, 0.0)).xyz);
    out.uv = uv;
    return out;
}

[shader("fragment")]
[eosQueue(2000)]
[eosCull("back")]
[eosDepthTest(1)]
[eosDepthWrite(1)]
[eosBlend("opaque")]
float4 fsMain(VSOut input, bool isFrontFace : SV_IsFrontFace) : SV_Target {
    float4 texel = albedoTex.Sample(albedoSampler, input.uv);
    float alpha = texel.a * params.baseColor.a;
    if (alpha < params.alphaCutoff)
        discard;

    SurfaceData surface;
    surface.normal = normalize(input.normal) * (isFrontFace ? 1.0 : -1.0);
    surface.baseColor = texel.rgb * params.baseColor.rgb;
    surface.uv = input.uv;

#if EOS_MODEL == 0
    Unlit model;
#else
    PBCel model;
#endif

    // Alpha blends use the material alpha; opaque and masked materials ignore it
    // because their pipeline blend state is disabled.
    return float4(shade(model, surface, surface.normal) * kGain, alpha);
}
