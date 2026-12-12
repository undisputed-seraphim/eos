#include "eos/attributes.slang"

#define EOS_MATERIAL_ATTRIBUTES                                                                                        \
    [eosMaterial("PBCelMaterial")] [eosPass("main", "forward")] [eosShadow(1, 1, 1)]

#include "eos/toon_material.slang"
#include "eos/passes.slang"
