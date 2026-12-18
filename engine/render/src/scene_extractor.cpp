#include "eos/render/scene_extractor.h"

namespace eos::render {

std::span<const RenderItem> SceneExtractor::extract(eos::world::Scene& scene) {
	scene.transforms().update();
	const eos::world::TransformManager& transforms = scene.transforms();
	const auto updates = scene.skeletons().update(scene.transforms());
	skeletonUpdates_.assign(updates.begin(), updates.end());
	items_.clear();
	scene.renderables().forEach([&](eos::world::Entity entity, const eos::world::Renderable& renderable) {
		if (!renderable.visible)
			return;
		const eos::math::Mat4f world = transforms.world(entity);
		items_.push_back({
			world,
			entity.index + 1,
			renderable.mesh,
			renderable.material,
			renderable.queue,
			renderable.priority,
			renderable.edgeGroup,
			renderable.skin,
			renderable.character,
			renderable.morphWeights,
			renderable.stencilReference,
		});
	});
	camera_ = scene.camera;
	lights_ = scene.lights;
	return items_;
}

} // namespace eos::render
