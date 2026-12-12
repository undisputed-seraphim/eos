#include "eos/attributes.slang"

// Test material for eos-matc's declared feature axes. The fragment output
// changes per combination so the test can prove the defines reach the shader.
// Morph (bit 1) and alpha mask (bit 2) avoid the skinned-pass requirement while
// still exercising non-contiguous bitmask keys.
struct VariantParams {
    float unused;
};

[eosVariants("morph,alphaMask")] [[vk::binding(0, 2)]] ConstantBuffer<VariantParams> params;

[shader("vertex")] float4 vsMain(
    float3 position : POSITION,
    float3 outlineNormal : OUTLINE_NORMAL,
    float4 color : COLOR0) : SV_Position {
    // Use the custom attributes so Slang keeps them in reflection.
    return float4(position + outlineNormal * 0.0 + color.xyz * 0.0, 1.0);
}

[shader("fragment")] float4 fsMain() : SV_Target {
#if EOS_MORPH && EOS_ALPHA_MASK
    return float4(1.0, 1.0, 0.0, 1.0);
#elif EOS_MORPH
    return float4(1.0, 0.0, 0.0, 1.0);
#elif EOS_ALPHA_MASK
    return float4(0.0, 1.0, 0.0, 1.0);
#else
    return float4(0.0, 0.0, 1.0, 1.0);
#endif
}
