#include "eos/toon_material.slang"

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

[shader("vertex")]
ToonVSOut vsMain(
    float3 position : POSITION,
    float3 normal : NORMAL,
    float2 uv : UV,
    uint instance : SV_InstanceID) {
    return toonVertex(position, normal, uv, instance);
}

[shader("fragment")]
[eosQueue(2000)]
[eosCull("back")]
[eosDepthTest(1)]
[eosDepthWrite(1)]
[eosBlend("opaque")]
float4 fsMain(ToonVSOut input, bool isFrontFace : SV_IsFrontFace) : SV_Target {
    float alpha;
    SurfaceData surface = toonSurface(input, isFrontFace, alpha);
    if (alpha < params.alphaCutoff)
        discard;

    PBCel model;
    return float4(shade(model, surface, surface.normal), alpha);
}

struct PrepassVSOut {
    float4 position : SV_Position;
    float3 normal : NORMAL;
    float2 uv : UV;
    nointerpolation uint id : ID;
};

struct PrepassPSOut {
    float4 normal : SV_Target0;
    uint id : SV_Target1;
};

[shader("vertex")]
PrepassVSOut vsPrepass(
    float3 position : POSITION,
    float3 normal : NORMAL,
    float2 uv : UV,
    uint instance : SV_InstanceID) {
    ObjectData object = objects[instance];
    PrepassVSOut out;
    out.position = mul(view.viewProj, mul(object.model, float4(position, 1.0)));
    out.normal = normalize(mul(view.view, mul(object.normalMatrix, float4(normal, 0.0))).xyz);
    out.uv = uv;
    out.id = object.id;
    return out;
}

[shader("fragment")]
[eosQueue(2000)]
[eosCull("back")]
[eosDepthTest(1)]
[eosDepthWrite(1)]
[eosBlend("opaque")]
PrepassPSOut fsPrepass(PrepassVSOut input, bool isFrontFace : SV_IsFrontFace) {
    const float4 texel = albedoTex.Sample(albedoSampler, input.uv);
    if (texel.a * params.baseColor.a < params.alphaCutoff)
        discard;

    PrepassPSOut out;
    const float3 normal = input.normal * (isFrontFace ? 1.0 : -1.0);
    out.normal = float4(normal * 0.5 + 0.5, 1.0);
    out.id = input.id;
    return out;
}
