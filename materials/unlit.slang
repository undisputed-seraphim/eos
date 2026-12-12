#include "eos/attributes.slang"

// Unlit is a material definition, not a variant of PBCel. The surface block is
// shared so the prepass contract and parameter bindings stay identical.
#define EOS_MATERIAL_ATTRIBUTES                                                                                        \
    [eosMaterial("UnlitMaterial")] [eosPass("main", "forward")] [eosPass("outline", "outline")] [eosShadow(1, 1, 1)]

#include "eos/toon_material.slang"
#include "eos/passes.slang"
