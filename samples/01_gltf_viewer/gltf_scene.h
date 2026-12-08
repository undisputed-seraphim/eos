#pragma once

#include "eos/assets/gltf.h"
#include "eos/core/error.h"
#include "eos/render/renderer.h"
#include "eos/render/scene.h"

namespace eos::samples {

struct GltfScene {
	eos::render::Scene scene;
	eos::render::View view;
};

// Registers every mesh and material in the asset with the renderer, then builds
// the entity scene from the glTF nodes. The renderer must already be
// initialized.
[[nodiscard]] eos::Result<GltfScene>
buildGltfScene(eos::render::Renderer& renderer, const eos::assets::GltfAsset& asset, float ev100);

} // namespace eos::samples
