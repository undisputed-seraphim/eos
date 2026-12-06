#pragma once

struct ObjectData {
    float4x4 model;
    float4x4 normalMatrix;
    uint id;
    uint pad0;
    uint pad1;
    uint pad2;
};

[[vk::binding(0, 3)]] StructuredBuffer<ObjectData> objects;
