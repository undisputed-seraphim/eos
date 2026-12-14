#include "eos/view.slang"
#include "eos/pass.slang"
#include "eos/object.slang"
#include "eos/material.slang"

struct VSOut {
    float4 position : SV_Position;
    float3 normal : NORMAL;
    float2 uv : UV;
    nointerpolation uint id : ID;
};

struct PSOut {
    float4 normal : SV_Target0;
    uint id : SV_Target1;
};

[shader("vertex")]
VSOut vsMain(
    float3 position : POSITION,
    float3 normal : NORMAL,
    float2 uv : UV,
    float4 tangent : TANGENT,
    uint instance : SV_InstanceID) {
    ObjectData object = objectForInstance(instance);
    VSOut out;
    out.position = mul(pass.passViewProj, mul(object.model, float4(position, 1.0)));
    // The normal target stores view-space normals: rotate the world normal by
    // the (rigid) view matrix so later view-space passes need no extra matrix.
    out.normal = normalize(mul(view.view, mul(object.normalMatrix, float4(normal, 0.0))).xyz);
    out.uv = uv;
    out.id = object.edgeGroup;
    return out;
}

[shader("fragment")]
PSOut fsMain(VSOut input, bool isFrontFace : SV_IsFrontFace) {
    float4 texel = albedoTex.Sample(albedoSampler, input.uv);
    if (texel.a * params.baseColor.a < params.alphaCutoff)
        discard;

    PSOut out;
    float3 normal = input.normal * (isFrontFace ? 1.0 : -1.0);
    out.normal = float4(normal * 0.5 + 0.5, 1.0);
    out.id = input.id;
    return out;
}
