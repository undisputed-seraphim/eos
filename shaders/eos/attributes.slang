#pragma once

// Attributes consumed by eos-matc and the runtime material reflection.
[__AttributeUsage(_AttributeTargets.Function)]
struct eosQueue {
    int value;
};
[__AttributeUsage(_AttributeTargets.Function)]
struct eosPriority {
    int value;
};
[__AttributeUsage(_AttributeTargets.Function)]
struct eosCull {
    string value;
};
[__AttributeUsage(_AttributeTargets.Function)]
struct eosDepthTest {
    int value;
};
[__AttributeUsage(_AttributeTargets.Function)]
struct eosDepthWrite {
    int value;
};
[__AttributeUsage(_AttributeTargets.Function)]
struct eosBlend {
    string value;
};
[__AttributeUsage(_AttributeTargets.Function)]
struct eosCastShadow {
    int value;
};
[__AttributeUsage(_AttributeTargets.Function)]
struct eosReceiveShadow {
    int value;
};
[__AttributeUsage(_AttributeTargets.Function)]
struct eosSelfShadow {
    int value;
};
[__AttributeUsage(_AttributeTargets.Function)]
struct eosSkinned {
    int value;
};
[__AttributeUsage(_AttributeTargets.Function)]
struct eosVariants {
    // Comma-separated feature axes, e.g. "skinning,morph".
    string value;
};

// Parameter defaults emitted into the pack and applied when an instance is
// created. Vector parameters use the four-component form.
[__AttributeUsage(_AttributeTargets.Var)]
struct eosDefault {
    float value;
};
[__AttributeUsage(_AttributeTargets.Var)]
struct eosDefault4 {
    float x;
    float y;
    float z;
    float w;
};

// Semantic fallback for a texture binding: white, black, flatNormal or ramp.
[__AttributeUsage(_AttributeTargets.Var)]
struct eosTexture {
    string value;
};
