#pragma once

#include <span>
#include <string_view>

namespace eos::builtin {

struct MaterialPack {
	std::string_view name;
	std::string_view json;
};

// Engine-owned material/shader packs registered by Renderer by default.
struct MaterialAssets {
	std::span<const MaterialPack> materialPacks;
	std::string_view outputJson;
	std::string_view prepassJson;
	std::string_view shadowJson;
	std::string_view edgeJson;
	std::string_view edgeMaskJson;
	std::string_view bloomDownJson;
	std::string_view bloomUpJson;
};

[[nodiscard]] const MaterialAssets& materialAssets();

} // namespace eos::builtin
