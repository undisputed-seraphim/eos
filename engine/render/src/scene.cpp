#include "eos/render/scene.h"

namespace eos::render {

std::span<const RenderItem> Scene::buildRenderItems() {
	transforms_.update();
	items_.clear();

	renderables_.forEach([&](Entity entity, const Renderable& renderable) {
		if (!renderable.visible)
			return;

		const eos::math::Mat4f world = transforms_.world(entity);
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

	return items_;
}

} // namespace eos::render
