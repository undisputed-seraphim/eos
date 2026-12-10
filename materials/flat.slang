#include "eos/common.slang"
#include "eos/view.slang"
#include "eos/object.slang"

[__AttributeUsage(_AttributeTargets.Function)]
struct eosQueue {
    int value;
};
[__AttributeUsage(_AttributeTargets.Function)]
struct eosPriority {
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
[__AttributeUsage(_AttributeTargets.Function)]
struct eosCastShadow {
    int value;
};
[__AttributeUsage(_AttributeTargets.Function)]
struct eosReceiveShadow {
    int value;
};
[__AttributeUsage(_AttributeTargets.Function)]
struct eosSelfShadow {
    int value;
};

// A distinct material block: it keeps the prepass-compatible baseColor and
// alphaCutoff at the same offsets, then adds a tint parameter and a second
// texture/sampler pair. The forward pipeline uses the full layout; the shared
// prepass uses the compatible subset.
struct FlatParams {
    float4 baseColor;
    float alphaCutoff;
    float4 tint;
};

[[vk::binding(0, 2)]] ConstantBuffer<FlatParams> params;
[[vk::binding(1, 2)]] Texture2D<float4> albedoTex;
[[vk::binding(2, 2)]] SamplerState albedoSampler;
[[vk::binding(3, 2)]] Texture2D<float4> tintTex;
[[vk::binding(4, 2)]] SamplerState tintSampler;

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

// A deliberately simple second material definition. It shares no group-2
// layout with the default material beyond the prepass-compatible subset, so a
// frame that contains both definitions exercises per-definition pipeline
// layouts, textures and parameter blocks.
[shader("fragment")]
[eosQueue(2000)]
[eosCull("back")]
[eosDepthTest(1)]
[eosDepthWrite(1)]
[eosBlend("opaque")]
float4 fsMain(VSOut input) : SV_Target {
    float4 texel = albedoTex.Sample(albedoSampler, input.uv);
    float3 tint = tintTex.Sample(tintSampler, input.uv).rgb * params.tint.rgb;
    float alpha = texel.a * params.baseColor.a;
    if (alpha < params.alphaCutoff)
        discard;
    return float4(texel.rgb * params.baseColor.rgb * tint, alpha);
}
