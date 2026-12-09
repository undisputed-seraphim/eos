#include "eos/render/scene.h"

#include <algorithm>

namespace eos::render {

std::span<const RenderItem> Scene::buildRenderItems() {
	transforms_.update();
	items_.clear();

	const eos::math::Vec3f eye = camera.position;
	renderables_.forEach([&](Entity entity, const Renderable& renderable) {
		if (!renderable.visible)
			return;

		const eos::math::Mat4f world = transforms_.world(entity);
		const eos::math::Vec3f origin = eos::math::transformPointAffine(world, {0.0f, 0.0f, 0.0f});
		const float distance = eos::math::length(origin - eye);
		// The renderer sorts per pass. 16-bit depth is enough until M2.3 widens
		// the sort fields; clamp before the float-to-integer conversion.
		const float scaled = std::min(distance * 256.0f, 65535.0f);
		const uint32_t depth = static_cast<uint32_t>(scaled);

		items_.push_back({
			world,
			entity.index + 1,
			renderable.mesh,
			renderable.material,
			depth,
			renderable.queue,
			renderable.priority,
		});
	});

	return items_;
}

} // namespace eos::render
