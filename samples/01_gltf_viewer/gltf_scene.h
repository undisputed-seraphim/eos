#pragma once

#include <memory>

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
	GltfScene(GltfScene&& other) noexcept;
	GltfScene& operator=(GltfScene&& other) noexcept;

	eos::world::Scene scene;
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
