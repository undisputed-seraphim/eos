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

// Override constant used by the override golden. The default of 1.0 keeps the
// normal material unchanged; the runtime keys it by @id(0).
[[vk::constant_id(0)]] const float kGain = 1.0;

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

#if EOS_MODEL == 0
    Unlit model;
#else
    PBCel model;
#endif

    // Alpha blends use the material alpha; opaque and masked materials ignore it
    // because their pipeline blend state is disabled.
    return float4(shade(model, surface, surface.normal) * kGain, alpha);
}
