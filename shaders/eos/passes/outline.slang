#pragma once

#include "eos/passes/vertex.slang"

// Inverted-hull outline entry. Width mode is a material parameter; PassParams
// carries the conversion factors. 6b fills in the lit colour path.
#ifndef EOS_MATC_PROBE
[shader("vertex")] StandardVaryings vsOutline<T : IMaterial>(
    [[vk::location(0)]] float3 position : POSITION,
    [[vk::location(1)]] float3 normal : NORMAL,
    [[vk::location(2)]] float4 tangent : TANGENT,
    [[vk::location(3)]] float2 uv0 : TEXCOORD0,
    [[vk::location(4)]] float2 uv1 : TEXCOORD1,
    [[vk::location(5)]] float3 outlineNormal : OUTLINE_NORMAL,
    uint instance : SV_InstanceID) {
    StandardVaryings out = transformVertex(position, normal, tangent, uv0, uv1, instance);
    const float width = T.outlineWidth(out);
    if (pass.outline.z > 0.5) {
        // Screen-height fraction: offset in clip space so the pixel width is
        // stable across resolutions.
        const float4 clipNormal = mul(pass.passViewProj, float4(outlineNormal, 0.0));
        const float2 direction = clipNormal.xy;
        const float lengthSquared = dot(direction, direction);
        if (lengthSquared > 1.0e-8) {
            const float2 offset = normalize(direction) * width * 2.0 * pass.outline.y / pass.viewport.xy;
            out.position.xy += offset * out.position.w;
        }
    } else {
        const float4 world =
            mul(objects[instance].model, float4(position + outlineNormal * width, 1.0));
        out.position = mul(pass.passViewProj, world);
        out.worldPosition = world.xyz;
    }
    return out;
}

[shader("fragment")] float4 fsOutline<T : IMaterial>(
    StandardVaryings input,
    bool isFrontFace : SV_IsFrontFace) : SV_Target {
    float alpha;
    T.Model.Surface surface = T.surface(input, isFrontFace, alpha);
    if (alpha < T.alphaCutoff())
        discard;

    T.Model model = {};
    const float3 geometricNormal = normalize(input.normal) * (isFrontFace ? 1.0 : -1.0);
    const float shadow = sampleShadow(input.worldPosition, geometricNormal, T.receiveShadow(surface));
    const float3 lit = T.finish(surface, shade(model, surface, T.shadingNormal(surface), shadow));
    const float mix = saturate(T.outlineLightingMix(surface));
    return float4(T.outlineColor(surface) * lerp(float3(1.0, 1.0, 1.0), lit, mix), 1.0);
}
#endif
