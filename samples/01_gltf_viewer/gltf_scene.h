#pragma once

#include <memory>
#include <utility>

#include "eos/asset_runtime/instance.h"
#include "eos/assets/gltf.h"
#include "eos/core/error.h"
#include "eos/render/renderer.h"
#include "eos/world/scene.h"

namespace eos::samples {

// One glTF viewer world: shared uploaded resources plus one instantiated asset
// in a sample-owned scene.
struct GltfScene {
	GltfScene() = default;
	GltfScene(const GltfScene&) = delete;
	GltfScene& operator=(const GltfScene&) = delete;
	GltfScene(GltfScene&&) noexcept = default;
	// Release the destination instance before replacing its scene, then move
	// the stable scene pointer and its instance in the safe order.
	GltfScene& operator=(GltfScene&& other) noexcept {
		if (this == &other)
			return *this;
		instance = {};
		scene = std::move(other.scene);
		resources = std::move(other.resources);
		instance = std::move(other.instance);
		view = other.view;
		return *this;
	}

	// The scene address is stable across moves so instances keep a valid pointer.
	std::unique_ptr<eos::world::Scene> scene = std::make_unique<eos::world::Scene>();
	std::shared_ptr<eos::asset_runtime::AssetResources> resources;
	eos::asset_runtime::Instance instance;
	eos::render::View view;
};

// Uploads the asset once, instantiates one instance into a sample scene,
// frames the camera and optionally applies one animation clip at a fixed time.
[[nodiscard]] eos::Result<GltfScene> buildGltfScene(
	eos::render::Renderer& renderer,
	const eos::assets::GltfAsset& asset,
	float ev100,
	float animationTime = -1.0f,
	size_t animationIndex = 0);

} // namespace eos::samples
