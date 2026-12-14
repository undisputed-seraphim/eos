#pragma once

struct ObjectData {
    float4x4 model;
    float4x4 normalMatrix;
    // id: entity id; edgeGroup: screen-space edge group (0 = none);
    // skinOffset: first joint matrix for this instance (0 = identity).
    uint id;
    uint edgeGroup;
    uint characterIndex;
    uint skinOffset;
};

[[vk::binding(0, 3)]] StructuredBuffer<ObjectData> objects;
