#include "eos/common.slang"
#include "eos/view.slang"
#include "eos/object.slang"
#include "eos/material.slang"

[__AttributeUsage(_AttributeTargets.Function)]
struct eosModels {
    int count;
};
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

// A deliberately simple second material definition. It shares the material
// bindings and parameter block with the default material but no shading model,
// so a frame that contains both definitions exercises per-definition pipeline
// layouts and shader modules without a second content pipeline.
[shader("fragment")]
[eosModels(1)]
[eosQueue(2000)]
[eosCull("back")]
[eosDepthTest(1)]
[eosDepthWrite(1)]
float4 fsMain(VSOut input) : SV_Target {
    float4 texel = albedoTex.Sample(albedoSampler, input.uv);
    float alpha = texel.a * params.baseColor.a;
    if (alpha < params.alphaCutoff)
        discard;
    return float4(texel.rgb * params.baseColor.rgb, alpha);
}
