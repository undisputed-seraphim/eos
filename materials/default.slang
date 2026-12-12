#include "eos/attributes.slang"

#define EOS_MATERIAL_ATTRIBUTES                                                                                        \
    [eosMaterial("PBCelMaterial")] [eosPass("main", "forward")] [eosPass("outline", "outline")]                         \
    [eosPassEnable("outline", "outlineWidth")] [eosShadow(1, 1, 1)]

#include "eos/toon_material.slang"
#include "eos/passes.slang"
