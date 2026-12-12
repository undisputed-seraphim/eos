#pragma once

struct ObjectData {
    float4x4 model;
    float4x4 normalMatrix;
    // id: entity id; edgeGroup: screen-space edge group (0 = none);
    // characterIndex and skinOffset are reserved for M2.7.
    uint id;
    uint edgeGroup;
    uint characterIndex;
    uint skinOffset;
};

[[vk::binding(0, 3)]] StructuredBuffer<ObjectData> objects;
