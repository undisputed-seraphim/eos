#include "eos/attributes.slang"
#include "eos/toon_material.slang"

// Unlit material definition. The shading model is a definition, not a variant
// of the PBCel material. The surface block is shared so the prepass contract
// and parameter bindings stay identical.
//
// Override constant used by the override golden. The default of 1.0 keeps the
// normal material unchanged; the runtime keys it by @id(0).
[[vk::constant_id(0)]] const float kGain = 1.0;

[shader("vertex")]
ToonVSOut vsMain(
    float3 position : POSITION,
    float3 normal : NORMAL,
    float2 uv : UV,
    float4 tangent : TANGENT,
    uint instance : SV_InstanceID) {
    return toonVertex(position, normal, uv, tangent, instance);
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

    Unlit model;
    const float shadow = sampleShadow(input.positionWS, surface.geometricNormal, params.receiveShadow);
    // Alpha blends use the material alpha; opaque and masked materials ignore it
    // because their pipeline blend state is disabled.
    return float4(shade(model, surface, surface.normal, shadow) * kGain, alpha);
}
