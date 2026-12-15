#include "eos/builtin_materials/materials.h"

#include "lit_bloom_down_material.h"
#include "lit_bloom_up_material.h"
#include "lit_edge_mask_material.h"
#include "lit_edges_material.h"
#include "lit_eyebrow_material.h"
#include "lit_flat_material.h"
#include "lit_hair_material.h"
#include "lit_mtoon_material.h"
#include "lit_output_material.h"
#include "lit_pbcel_material.h"
#include "lit_prepass_material.h"
#include "lit_shadow_material.h"
#include "lit_unlit_material.h"

namespace eos::builtin {
namespace {

const MaterialPack kMaterialPacks[] = {
	{"lit_pbcel", eos::generated::kLitPbcelMaterialJson()},
	{"lit_unlit", eos::generated::kLitUnlitMaterialJson()},
	{"lit_flat", eos::generated::kLitFlatMaterialJson()},
	{"lit_mtoon", eos::generated::kLitMtoonMaterialJson()},
	{"lit_hair", eos::generated::kLitHairMaterialJson()},
	{"lit_eyebrow", eos::generated::kLitEyebrowMaterialJson()},
};

} // namespace

const MaterialAssets& materialAssets() {
	static const MaterialAssets assets{
		kMaterialPacks,
		eos::generated::kLitOutputMaterialJson(),
		eos::generated::kLitPrepassMaterialJson(),
		eos::generated::kLitShadowMaterialJson(),
		eos::generated::kLitEdgesMaterialJson(),
		eos::generated::kLitEdgeMaskMaterialJson(),
		eos::generated::kLitBloomDownMaterialJson(),
		eos::generated::kLitBloomUpMaterialJson(),
	};
	return assets;
}

} // namespace eos::builtin
