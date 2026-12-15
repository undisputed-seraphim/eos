#include "gltf_scene.h"

#include "scene_helpers.h"

namespace eos::samples {

GltfScene::GltfScene(GltfScene&& other) noexcept
	: scene(std::move(other.scene))
	, resources(std::move(other.resources))
	, instance(std::move(other.instance))
	, view(other.view) {
	if (instance.resources() != nullptr)
		instance.rebindScene(scene);
}

GltfScene& GltfScene::operator=(GltfScene&& other) noexcept {
	if (this == &other)
		return *this;
	instance = {};
	scene = std::move(other.scene);
	resources = std::move(other.resources);
	instance = std::move(other.instance);
	view = other.view;
	if (instance.resources() != nullptr)
		instance.rebindScene(scene);
	return *this;
}

eos::Result<GltfScene> buildGltfScene(
	eos::render::Renderer& renderer,
	const eos::assets::GltfAsset& asset,
	float ev100,
	float animationTime,
	size_t animationIndex) {
	auto uploaded = eos::asset_runtime::upload(renderer, asset);
	if (!uploaded)
		return eos::makeError(uploaded.error().message, uploaded.error().code);
	GltfScene result;
	result.resources = std::make_shared<eos::asset_runtime::AssetResources>(std::move(*uploaded));
	auto instance = eos::asset_runtime::instantiate(result.scene, result.resources);
	if (!instance)
		return eos::makeError(instance.error().message, instance.error().code);
	result.instance = std::move(*instance);
	frameBounds(result.scene.camera, result.resources->bounds());
	configureGltfLighting(result.scene, ev100);
	if (animationTime >= 0.0f) {
		if (auto applied = result.instance.applyAnimation(result.scene, animationIndex, animationTime); !applied)
			return eos::makeError(applied.error().message, applied.error().code);
	}
	return result;
}

} // namespace eos::samples
