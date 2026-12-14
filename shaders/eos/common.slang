#pragma once

float3 linearToSrgb(float3 c) {
    float3 low = c * 12.92;
    float3 high = 1.055 * pow(max(c, float3(0.0)), float3(1.0 / 2.4)) - 0.055;
    return lerp(low, high, step(float3(0.0031308), c));
}

float3 srgbToLinear(float3 c) {
    float3 low = c / 12.92;
    float3 high = pow((c + 0.055) / 1.055, float3(2.4));
    return lerp(low, high, step(float3(0.04045), c));
}

float2 eosApplyUvTransform(float2 uv, float4 offsetScale, float rotation) {
    const float c = cos(rotation);
    const float s = sin(rotation);
    const float2 scaled = uv * offsetScale.zw;
    return float2(
        scaled.x * c + scaled.y * s + offsetScale.x,
        -scaled.x * s + scaled.y * c + offsetScale.y);
}

float2 eosTransformUv(float2 uv0, float2 uv1, float4 offsetScale, float4 rotationAndSet) {
    const float2 uv = rotationAndSet.y > 0.5 ? uv1 : uv0;
    return eosApplyUvTransform(uv, offsetScale, rotationAndSet.x);
}
