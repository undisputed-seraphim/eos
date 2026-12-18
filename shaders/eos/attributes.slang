#pragma once

// Attributes consumed by eos-matc and the runtime material reflection.
//
// Material-level attributes live on the group-2 parameter-block global. Slang
// does not reflect attributes on structs or non-entry functions, so every
// material declares its pass list and material type there.

// Material type specialized into the engine-owned generic entry points.
[__AttributeUsage(_AttributeTargets.Var)]
struct eosMaterial {
    string type;
};

// One repeated pass declaration: NAME, KIND. Entry names are fixed per kind.
[__AttributeUsage(_AttributeTargets.Var)]
struct eosPass {
    string name;
    string kind;
};

// Custom/overlay pass with explicit entry names.
[__AttributeUsage(_AttributeTargets.Var)]
struct eosPassEntry {
    string name;
    string kind;
    string vertexEntry;
    string fragmentEntry;
};

// Partial render-state override for one pass. The value is a semicolon-separated
// list of key=value pairs, e.g. "cull=front;stencil.front.compare=equal".
[__AttributeUsage(_AttributeTargets.Var)]
struct eosPassState {
    string pass;
    string value;
};

// Names the material parameter that enables a pass at runtime.
[__AttributeUsage(_AttributeTargets.Var)]
struct eosPassEnable {
    string pass;
    string parameter;
};

// Material-level shadow flags: cast, receive, self.
[__AttributeUsage(_AttributeTargets.Var)]
struct eosShadow {
    int cast;
    int receive;
    int self;
};

// Declared feature axes. Skinning and morph declare deforming-mesh support and
// select engine pre-deform compute variants; alphaMask/shadowReceive generate
// material draw variants.
[__AttributeUsage(_AttributeTargets.Var)]
struct eosVariants {
    // Comma-separated feature axes, e.g. "skinning,morph".
    string value;
};

// Add material draw axes to one pass.
// The value is a comma-separated axis list.
[__AttributeUsage(_AttributeTargets.Var)]
struct eosPassVariants {
    string pass;
    string axes;
};

// Legacy entry-point render-state attributes, used by hand-written packs and
// the engine-owned output/prepass/shadow packs.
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

// Marks a texture binding as a depth texture. Slang reflection reports depth
// textures as float resources, so matc relies on this explicit authoring marker
// instead of inspecting generated WGSL names.
[__AttributeUsage(_AttributeTargets.Var)]
struct eosDepthTexture {};
