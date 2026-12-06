#include "eos/common.slang"

struct OutputParams {
    float exposure;
    uint tonemap;
    float2 pad;
};

[[vk::binding(0, 1)]] ConstantBuffer<OutputParams> outputParams;
[[vk::binding(0, 0)]] Texture2D<float4> hdrTexture;
[[vk::binding(1, 0)]] SamplerState hdrSampler;

struct VSOut {
    float4 position : SV_Position;
    float2 uv : UV;
};

[shader("vertex")]
VSOut vsMain(uint id : SV_VertexID) {
    float2 positions[3] = {
        float2(-1.0, -1.0),
        float2(3.0, -1.0),
        float2(-1.0, 3.0)
    };
    float2 p = positions[id];
    VSOut out;
    out.position = float4(p, 0.0, 1.0);
    out.uv = p * float2(0.5, -0.5) + float2(0.5, 0.5);
    return out;
}

[shader("fragment")]
float4 fsMain(VSOut input) : SV_Target {
    float3 color = hdrTexture.Sample(hdrSampler, input.uv).rgb * outputParams.exposure;

    // Soft-shoulder output transform. Identity/toon is selected when tonemap=0.
    if (outputParams.tonemap != 0) {
        color = color / (1.0 + color);
    }

    return float4(linearToSrgb(color), 1.0);
}
