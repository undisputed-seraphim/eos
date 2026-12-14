#include "eos/attributes.slang"

// Test material for eos-matc's declared feature axes. The fragment output
// changes per combination so the test can prove the defines reach the shader.
// Alpha mask (bit 2) and shadow receive (bit 3) avoid the deformation-pass
// requirement while still exercising sparse bitmask keys.
struct VariantParams {
    float unused;
};

[eosVariants("alphaMask,shadowReceive")] [eosPassEntry("main", "forward", "vsMain", "fsMain")]
[eosPassEntry("prepass", "prepass", "vsMain", "fsMain")]
[[vk::binding(0, 2)]] ConstantBuffer<VariantParams> params;

[shader("vertex")] float4 vsMain(
    float3 position : POSITION,
    float3 outlineNormal : OUTLINE_NORMAL,
    float4 color : COLOR0) : SV_Position {
    // Use the custom attributes so Slang keeps them in reflection.
    return float4(position + outlineNormal * 0.0 + color.xyz * 0.0, 1.0);
}

[shader("fragment")] float4 fsMain() : SV_Target {
#if EOS_SHADOW_RECEIVE && EOS_ALPHA_MASK
    return float4(1.0, 1.0, 0.0, 1.0);
#elif EOS_SHADOW_RECEIVE
    return float4(1.0, 0.0, 0.0, 1.0);
#elif EOS_ALPHA_MASK
    return float4(0.0, 1.0, 0.0, 1.0);
#else
    return float4(0.0, 0.0, 1.0, 1.0);
#endif
}
