#pragma once

#include "eos/passes/vertex.slang"

// Inverted-hull outline entry. The material supplies the width and width mode;
// PassParams carries the projection and viewport conversion factors.
#ifndef EOS_MATC_PROBE
[shader("vertex")] StandardVaryings vsOutline<T : IMaterial>(
    [[vk::location(0)]] float3 position : POSITION,
    [[vk::location(1)]] float3 normal : NORMAL,
    [[vk::location(2)]] float4 tangent : TANGENT,
    [[vk::location(3)]] float2 uv0 : TEXCOORD0,
    [[vk::location(4)]] float2 uv1 : TEXCOORD1,
    [[vk::location(5)]] float3 outlineNormal : OUTLINE_NORMAL,
    EOS_SKIN_INPUTS
    uint vertexIndex : SV_VertexID,
    uint instance : SV_InstanceID) {
    const DeformedVertex deformed = EOS_DEFORM(position, normal, tangent, outlineNormal, uv0, uv1, vertexIndex, instance);
    const ProjectedVertex projected = projectVertex(deformed, instance);
    StandardVaryings out;
    out.position = projected.position;
    out.worldPosition = projected.worldPosition;
    out.normal = projected.normal;
    out.tangent = projected.tangent;
    out.uv0 = projected.uv0;
    out.uv1 = projected.uv1;
    const CharacterData character = characterForInstance(instance);
    out.spare0 = float4(0.0, 0.0, 0.0, 0.0);
    out.spare1 = float4(0.0, 0.0, 0.0, 0.0);
    out.characterIndex = objectForInstance(instance).characterIndex;
    const float width = max(T.outlineWidth(out), 0.0) * max(character.settings.z, 0.0);
    if (width <= 0.0)
        return out;

    // A missing outline-normal stream falls back to the shading normal. Authored
    // and CPU-welded normals take priority unless the material requests the
    // regular vertex normal, as three-vrm does for VRM conformance.
    const float3 objectOutlineNormal = T.outlineNormalSource() > 0.5
        ? deformed.normal
        : (dot(deformed.outlineNormal, deformed.outlineNormal) > 1.0e-8 ? deformed.outlineNormal : deformed.normal);
    const ObjectData object = objectForInstance(instance);
    const float3 worldOutlineNormal =
        normalize(mul(object.normalMatrix, float4(objectOutlineNormal, 0.0)).xyz);

    if (T.outlineMode() > 0.5) {
        // Screen-space width in NDC units, matching three-vrm. Normalize the
        // direction in pixel space so diagonal normals do not get skewed on a
        // non-square viewport.
        const float4 clipNormal = mul(pass.passViewProj, float4(worldOutlineNormal, 0.0));
        const float2 pixelDirection = clipNormal.xy * pass.viewport.xy;
        const float lengthSquared = dot(pixelDirection, pixelDirection);
        if (lengthSquared > 1.0e-8) {
            const float2 direction = pixelDirection * rsqrt(lengthSquared);
            // The direction is unit length in pixel space. Convert it back to
            // NDC so a screen-space width stays equal in pixels on both axes.
            const float2 ndcScale = float2(pass.viewport.y * pass.viewport.z, 1.0);
            out.position.xy += direction * ndcScale * width * pass.outline.y * out.position.w;
        }
    } else {
        // World-space metres. Extrude after the model transform so a scaled
        // object keeps the authored world width.
        float4 world = mul(object.model, float4(deformed.position, 1.0));
        world.xyz += worldOutlineNormal * width;
        out.position = mul(pass.passViewProj, world);
        out.worldPosition = world.xyz;
    }
    // Match three-vrm's tiny clip-space nudge toward the camera.
    out.position.z += out.position.w * 1.0e-6;
    return out;
}

[shader("fragment")] float4 fsOutline<T : IMaterial>(
    StandardVaryings input,
    bool isFrontFace : SV_IsFrontFace) : SV_Target {
    float alpha;
    T.Model.Surface surface = T.surface(input, isFrontFace, alpha);
    if (alpha < T.alphaCutoff())
        discard;

    const float3 outline = T.outlineColor(surface);
    const float mix = saturate(T.outlineLightingMix(surface));
    // Unlit outlines skip the entire lighting path. This is a runtime branch,
    // not a separate shader variant, so materials can animate the mix.
    if (mix <= 0.0)
        return float4(outline, alpha);

    T.Model model = {};
    const float3 geometricNormal = normalize(input.normal) * (isFrontFace ? 1.0 : -1.0);
    const CharacterData character = characterForIndex(input.characterIndex);
    const float3 lit = T.finish(
        surface,
        shade(
            model,
            surface,
            T.shadingNormal(surface),
            input.worldPosition,
            geometricNormal,
            T.receiveShadow(surface),
            character.lightDirIntensity,
            character.lightColor));
    return float4(outline * lerp(float3(1.0, 1.0, 1.0), lit, mix), alpha);
}
#endif
