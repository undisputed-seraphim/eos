#include "eos/attributes.slang"

#define EOS_MATERIAL_ATTRIBUTES                                                                                        \
    [eosMaterial("MToonMaterial")] [eosPass("main", "forward")] [eosPass("prepass", "prepass")]                        \
        [eosPass("shadow", "shadow")] [eosPass("outline", "outline")]                                                  \
            [eosPassEnable("outline", "outlineWidth")] [eosVariants("skinning,morph")] [eosShadow(1, 1, 1)]

#include "eos/mtoon_material.slang"
#include "eos/passes.slang"
