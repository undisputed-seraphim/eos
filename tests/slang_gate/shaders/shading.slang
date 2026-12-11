// M0.9 go/no-go gate shader.
//
// Exercises: an IShadingModel interface with two implementations, a
// struct-heavy uniform block, a texture + sampler, and a WGSL override
// constant. Metadata lives on the reflected entry point as positional user
// attributes (Slang does not support named attribute arguments).

[__AttributeUsage(_AttributeTargets.Function)]
struct eosMaterial { int version; int featureLevel; };

[__AttributeUsage(_AttributeTargets.Struct)]
struct eosPass { int queue; int stencil; string pass; };

interface IShadingModel {
    associatedtype Surface;
    float3 directLight(Surface s);
    float3 finish(float3 accum);
};

struct CelModel : IShadingModel {
    typealias Surface = float3;

    float3 directLight(float3 n) {
        float ndl = saturate(dot(n, normalize(float3(0.3, 0.7, 0.6))));
        return floor(ndl * 3.0) * 0.3333 * float3(1.0, 0.9, 0.8);
    }

    float3 finish(float3 accum) { return accum; }
};

struct PbrModel : IShadingModel {
    typealias Surface = float3;

    float3 directLight(float3 n) {
        float ndl = saturate(dot(n, normalize(float3(0.3, 0.7, 0.6))));
        return ndl * float3(1.0, 0.9, 0.8);
    }

    float3 finish(float3 accum) { return accum * 0.85; }
};

struct LightSample {
    float3 direction;
    float3 color;
    float intensity;
    float pad0;
};

[eosPass(2000, 4, "opaque")]
struct Params {
    float4x4 viewProj;
    LightSample key;
    float4 baseColor;
    float2 resolution;
    float time;
    uint mode;
};

[[vk::binding(0, 2)]] ConstantBuffer<Params> params;
[[vk::binding(1, 2)]] Texture2D<float4> albedoTex;
[[vk::binding(2, 2)]] SamplerState albedoSampler;

[[vk::constant_id(0)]] const float kGain = 1.0;

struct VertexOut {
    float4 position : SV_Position;
    float2 uv : UV;
};

[shader("vertex")]
VertexOut vsMain(uint id : SV_VertexID) {
    float2 positions[3] = {
        float2(-1.0, -1.0),
        float2( 3.0, -1.0),
        float2(-1.0,  3.0)
    };
    float2 p = positions[id];
    VertexOut out;
    out.position = mul(params.viewProj, float4(p, 0.0, 1.0));
    out.uv = p * float2(0.5, -0.5) + float2(0.5, 0.5);
    return out;
}

float3 shade<T : IShadingModel>(T model, T.Surface n) {
    return model.finish(model.directLight(n));
}

float3 linearToSrgb(float3 c) {
    float3 low = c * 12.92;
    float3 high = 1.055 * pow(max(c, float3(0.0)), float3(1.0 / 2.4)) - 0.055;
    return lerp(low, high, step(float3(0.0031308), c));
}

[shader("fragment")]
[eosMaterial(1, 4)]
float4 fsMain(VertexOut input) : SV_Target {
    float4 tex = albedoTex.Sample(albedoSampler, input.uv);
    float3 n = normalize(float3(input.uv * 2.0 - 1.0, 1.0));

#if EOS_GATE_MODEL == 0
    CelModel model;
#else
    PbrModel model;
#endif

    float3 lit = shade(model, n) * params.key.color * params.key.intensity;
    float3 c = (lit + tex.rgb * params.baseColor.rgb) * kGain;
    return float4(linearToSrgb(c), 1.0);
}


// Second generic entry point, specialized through slangc's -specialize path.
// This exercises the mechanism the material compiler will use for variants,
// separate from the EOS_GATE_MODEL preprocessor selection above.
interface IScalarModel {
    float3 apply(float3 n);
};

struct SpecCel : IScalarModel {
    float3 apply(float3 n) {
        return floor(saturate(n.x) * 3.0) * 0.3333;
    }
};

struct SpecPbr : IScalarModel {
    float3 apply(float3 n) {
        return saturate(n.x);
    }
};

float3 shadeScalar<T : IScalarModel>(T model, float3 n) {
    return model.apply(n);
}

[shader("fragment")]
float4 fsSpecialized<T : IScalarModel>(VertexOut input) : SV_Target {
    T model;
    float3 c = shadeScalar(model, float3(input.uv, 1.0));
    return float4(c, 1.0);
}
