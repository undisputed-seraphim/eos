#pragma once

#include <span>
#include <vector>

#include "eos/render/render_item.h"
#include "eos/world/scene.h"

namespace eos::render {

// Extracts render items plus the world environment/skeleton updates that the
// renderer consumes. This is the only path by which the renderer reads the
// world.
class SceneExtractor {
public:
	[[nodiscard]] std::span<const RenderItem> extract(eos::world::Scene& scene);
	[[nodiscard]] std::span<const RenderItem> items() const noexcept { return items_; }
	[[nodiscard]] const eos::world::Camera& camera() const noexcept { return camera_; }
	[[nodiscard]] const eos::world::LightManager& lights() const noexcept { return lights_; }
	[[nodiscard]] std::span<const eos::world::SkeletonUpdate> skeletonUpdates() const noexcept {
		return skeletonUpdates_;
	}

private:
	std::vector<RenderItem> items_;
	std::vector<eos::world::SkeletonUpdate> skeletonUpdates_;
	eos::world::Camera camera_;
	eos::world::LightManager lights_;
};

} // namespace eos::render
