#include "gltf_scene.h"

namespace eos::samples {

eos::Result<GltfScene> buildGltfScene(
	eos::render::Renderer& renderer,
	const eos::assets::GltfAsset& asset,
	float ev100,
	float animationTime,
	size_t animationIndex) {
	auto built = eos::scene::instantiateGltf(renderer, asset, ev100);
	if (!built)
		return eos::makeError(built.error().message, built.error().code);
	if (animationTime >= 0.0f) {
		if (auto result = built->applyAnimation(animationIndex, animationTime); !result)
			return eos::makeError(result.error().message, result.error().code);
	}
	return built;
}

} // namespace eos::samples
