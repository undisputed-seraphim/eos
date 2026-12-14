#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "eos/assets/gltf.h"
#include "eos/core/error.h"
#include "eos/render/animation.h"
#include "eos/render/renderer.h"
#include "eos/render/scene.h"

namespace eos::scene {

// One instantiated glTF asset. Top-level nodes hang off root, rigid primitives
// are children of their node entity, and skinned primitives follow their joint
// entities. Animation clips are the engine clip type directly.
struct GltfScene {
	eos::render::Scene scene;
	eos::render::View view;
	eos::render::Entity root{};
	std::vector<eos::render::Entity> nodeEntities;
	std::vector<std::vector<eos::render::Entity>> nodeRenderables;
	std::vector<eos::AnimationClip> animations;

	// Applies node TRS and morph-weight channels at a fixed clip time. The
	// authored local pose is captured on first use.
	eos::Result<void> applyAnimation(size_t clipIndex, float time);

private:
	eos::render::AnimationPlayer player_;
	size_t activeClip_ = UINT32_MAX;
	bool bound_ = false;
};

[[nodiscard]] eos::Result<GltfScene>
instantiateGltf(eos::render::Renderer& renderer, const eos::assets::GltfAsset& asset, float ev100);

} // namespace eos::scene
