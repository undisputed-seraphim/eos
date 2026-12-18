#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace eos::render {

struct MaterialPackSource {
	std::string name;
	std::string_view json;
};

struct RendererConfig {
	std::vector<MaterialPackSource> materialPacks;
	std::string_view outputJson;
	std::string_view prepassJson;
	std::string_view shadowJson;
	// Optional screen-space edge post passes. Empty disables the pass.
	std::string_view edgeJson;
	std::string_view edgeMaskJson;
	// Dual-filter bloom post passes. Empty uses the built-in packs.
	std::string_view bloomDownJson;
	std::string_view bloomUpJson;
	std::string_view outputName = "lit_output";
	std::string_view prepassName = "lit_prepass";
	std::string_view shadowName = "lit_shadow";
	std::string_view edgeName = "lit_edges";
	std::string_view edgeMaskName = "lit_edge_mask";
	std::string_view bloomDownName = "lit_bloom_down";
	std::string_view bloomUpName = "lit_bloom_up";
	// Debug/testing switch: skip camera and shadow caster culling.
	bool debugDisableCulling = false;
};

} // namespace eos::render
