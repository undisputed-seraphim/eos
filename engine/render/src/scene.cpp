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
		// 24-bit-safe clamp: UINT32_MAX is not representable as a float.
		const float scaled = std::min(distance * 4096.0f, 4294967040.0f);
		const uint32_t depth = static_cast<uint32_t>(scaled);

		items_.push_back({
			world,
			entity.index + 1,
			renderable.mesh,
			renderable.material,
			makeSortKey(renderable.queue, renderable.priority, renderable.material, depth),
		});
	});

	std::stable_sort(
		items_.begin(), items_.end(), [](const RenderItem& a, const RenderItem& b) { return a.sortKey < b.sortKey; });
	return items_;
}

} // namespace eos::render
