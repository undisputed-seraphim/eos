#pragma once

#include "eos/assets/gltf.h"
#include "eos/core/error.h"
#include "eos/scene/gltf_scene.h"

namespace eos::samples {

using GltfScene = eos::scene::GltfScene;

// Instantiates the glTF through the engine scene module and optionally applies
// one animation clip at a fixed time for deterministic capture.
[[nodiscard]] eos::Result<GltfScene> buildGltfScene(
	eos::render::Renderer& renderer,
	const eos::assets::GltfAsset& asset,
	float ev100,
	float animationTime = -1.0f,
	size_t animationIndex = 0);

} // namespace eos::samples
