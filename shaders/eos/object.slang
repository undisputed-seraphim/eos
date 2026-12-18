#pragma once

#include "eos/view.slang"

struct ObjectData {
    float4x4 model;
    float4x4 normalMatrix;
    // id: entity id; edgeGroup: screen-space edge group (0 = none);
    // characterIndex: per-character overrides (0 = none).
    uint id;
    uint edgeGroup;
    uint characterIndex;
    uint pad;
};

struct CharacterData {
    float4 lightDirIntensity;
    float4 lightColor;
    // x: key-light normalization, y: eyebrow depth push, z: outline scale,
    // w: key-light override flag.
    float4 settings;
};

[[vk::binding(0, 3)]] StructuredBuffer<ObjectData> objects;
// Per-frame instance index -> persistent ObjectData slot. Draw instance ids
// stay dense while a renderable keeps the same slot across frames.
[[vk::binding(1, 3)]] StructuredBuffer<uint> instanceObjects;
[[vk::binding(2, 3)]] StructuredBuffer<CharacterData> characters;

ObjectData objectForInstance(uint instance) {
    return objects[instanceObjects[instance]];
}

CharacterData characterForIndex(uint index) {
    CharacterData data;
    if (index == 0) {
        data.lightDirIntensity = view.lightDirIntensity;
        data.lightColor = view.lightColor;
        data.settings = float4(0.0, 0.0, 1.0, 0.0);
        return data;
    }
    return characters[index - 1];
}

CharacterData characterForInstance(uint instance) {
    return characterForIndex(objectForInstance(instance).characterIndex);
}
