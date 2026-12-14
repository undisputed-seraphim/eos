#pragma once

#include "eos/passes/vertex.slang"

// Shared forward shading body used by forward, overlay and eyebrow entries.
float4 forwardShade<T : IMaterial>(StandardVaryings input, bool isFrontFace) {
    float alpha;
    T.Model.Surface surface = T.surface(input, isFrontFace, alpha);
    if (alpha < T.alphaCutoff())
        discard;

    T.Model model = {};
    const float3 geometricNormal = normalize(input.normal) * (isFrontFace ? 1.0 : -1.0);
    const CharacterData character = characterForIndex(input.characterIndex);
    return float4(
        T.finish(
            surface,
            shade(
                model,
                surface,
                T.shadingNormal(surface),
                input.worldPosition,
                geometricNormal,
                T.receiveShadow(surface),
                character.lightDirIntensity,
                character.lightColor)),
        alpha);
}

#ifndef EOS_MATC_PROBE
[shader("vertex")] StandardVaryings vsForward<T : IMaterial>(
    [[vk::location(0)]] float3 position : POSITION,
    [[vk::location(1)]] float3 normal : NORMAL,
    [[vk::location(2)]] float4 tangent : TANGENT,
    [[vk::location(3)]] float2 uv0 : TEXCOORD0,
    [[vk::location(4)]] float2 uv1 : TEXCOORD1,
    EOS_SKIN_INPUTS
    uint vertexIndex : SV_VertexID,
    uint instance : SV_InstanceID) {
    return EOS_TRANSFORM(position, normal, tangent, uv0, uv1, vertexIndex, instance);
}

[shader("fragment")] float4 fsForward<T : IMaterial>(
    StandardVaryings input,
    bool isFrontFace : SV_IsFrontFace) : SV_Target {
    return forwardShade<T>(input, isFrontFace);
}

[shader("vertex")] StandardVaryings vsOverlay<T : IMaterial>(
    [[vk::location(0)]] float3 position : POSITION,
    [[vk::location(1)]] float3 normal : NORMAL,
    [[vk::location(2)]] float4 tangent : TANGENT,
    [[vk::location(3)]] float2 uv0 : TEXCOORD0,
    [[vk::location(4)]] float2 uv1 : TEXCOORD1,
    EOS_SKIN_INPUTS
    uint vertexIndex : SV_VertexID,
    uint instance : SV_InstanceID) {
    return EOS_TRANSFORM(position, normal, tangent, uv0, uv1, vertexIndex, instance);
}

[shader("fragment")] float4 fsOverlay<T : IMaterial>(
    StandardVaryings input,
    bool isFrontFace : SV_IsFrontFace) : SV_Target {
    return forwardShade<T>(input, isFrontFace);
}

[shader("vertex")] StandardVaryings vsEyebrow<T : IMaterial>(
    [[vk::location(0)]] float3 position : POSITION,
    [[vk::location(1)]] float3 normal : NORMAL,
    [[vk::location(2)]] float4 tangent : TANGENT,
    [[vk::location(3)]] float2 uv0 : TEXCOORD0,
    [[vk::location(4)]] float2 uv1 : TEXCOORD1,
    EOS_SKIN_INPUTS
    uint vertexIndex : SV_VertexID,
    uint instance : SV_InstanceID) {
    StandardVaryings out = EOS_TRANSFORM(position, normal, tangent, uv0, uv1, vertexIndex, instance);
    // A bounded, depth-only nudge. Keeping the shading position unmodified
    // avoids changing view-dependent shading, and the cap prevents an authored
    // value from pushing the eyebrow through the skull or past the camera.
    const float kMaxEyebrowDepthPush = 0.1;
    const CharacterData character = characterForInstance(instance);
    const float push = clamp(T.eyebrowDepthPush() + character.settings.y, 0.0, kMaxEyebrowDepthPush);
    const float3 toCamera = view.cameraPosExposure.xyz - out.worldPosition;
    if (push > 0.0 && dot(toCamera, toCamera) > 1.0e-8) {
        const float4 pushed = mul(pass.passViewProj, float4(out.worldPosition + normalize(toCamera) * push, 1.0));
        if (pushed.w > 1.0e-8)
            out.position.z = pushed.z / pushed.w * out.position.w;
    }
    return out;
}

[shader("fragment")] float4 fsEyebrow<T : IMaterial>(
    StandardVaryings input,
    bool isFrontFace : SV_IsFrontFace) : SV_Target {
    return forwardShade<T>(input, isFrontFace);
}
#endif
