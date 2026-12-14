#pragma once

#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

#include "eos/core/handle.h"
#include "eos/core/math.h"
#include "eos/render/entity.h"
#include "eos/render/light.h"
#include "eos/render/renderable.h"
#include "eos/render/skeleton.h"
#include "eos/render/transform.h"

namespace eos::render {

// Physical camera with a reverse-Z projection and photographic exposure.
struct Camera {
	eos::math::Vec3f position{0.0f, 0.0f, 5.0f};
	eos::math::Vec3f target{0.0f, 0.0f, 0.0f};
	eos::math::Vec3f up{0.0f, 1.0f, 0.0f};
	float fovYRadians = eos::math::radians(60.0f);
	float nearPlane = 0.1f;
	// Distance covered by the shadow cascade range. The camera projection is
	// infinite far; this only bounds CSM fitting.
	float shadowDistance = 100.0f;
	float ev100 = 15.0f;

	// Filament-style photographic exposure: EV100 = log2(N^2 / t * 100 / S).
	// Assigning ev100 directly remains the override path.
	void setExposure(float fNumber, float shutterTime, float iso) noexcept {
		const float aperture = fNumber > 0.0f ? fNumber : 1.0f;
		const float shutter = shutterTime > 0.0f ? shutterTime : 1.0f;
		const float sensitivity = iso > 0.0f ? iso : 100.0f;
		ev100 = std::log2((aperture * aperture) / shutter * (100.0f / sensitivity));
	}

	[[nodiscard]] float exposure() const noexcept { return 1.0f / (1.2f * std::exp2(ev100)); }
	[[nodiscard]] eos::math::Mat4f view() const noexcept { return eos::math::lookAt(position, target, up); }
	[[nodiscard]] eos::math::Mat4f projection(float aspect) const noexcept {
		return eos::math::perspectiveReverseZ(fovYRadians, aspect, nearPlane);
	}
	[[nodiscard]] eos::math::Mat4f viewProjection(float aspect) const noexcept { return projection(aspect) * view(); }
};

// A set of entities plus the environment. The managers hold the components;
// Scene only coordinates lifetime and builds the sorted draw list. The scene
// owns the active camera and environment; a View only carries per-view output
// overrides.
class Scene {
public:
	[[nodiscard]] Entity create() { return entities_.create(); }

	// Destroys this entity's components. Transform children are re-rooted to
	// world space rather than destroyed with it.
	void destroy(Entity entity) noexcept {
		transforms_.remove(entity);
		renderables_.remove(entity);
		skeletons_.remove(entity);
		entities_.destroy(entity);
	}

	void clear() noexcept {
		entities_.clear();
		transforms_.clear();
		renderables_.clear();
		skeletons_.clear();
		items_.clear();
	}

	[[nodiscard]] EntityManager& entities() noexcept { return entities_; }
	[[nodiscard]] const EntityManager& entities() const noexcept { return entities_; }
	[[nodiscard]] TransformManager& transforms() noexcept { return transforms_; }
	[[nodiscard]] const TransformManager& transforms() const noexcept { return transforms_; }
	[[nodiscard]] RenderableManager& renderables() noexcept { return renderables_; }
	[[nodiscard]] const RenderableManager& renderables() const noexcept { return renderables_; }
	[[nodiscard]] SkeletonManager& skeletons() noexcept { return skeletons_; }
	[[nodiscard]] const SkeletonManager& skeletons() const noexcept { return skeletons_; }

	// Updates world transforms and returns the visible draw list. The renderer
	// sorts it per pass; the span stays valid until the next call.
	[[nodiscard]] std::span<const RenderItem> buildRenderItems();
	[[nodiscard]] std::span<const RenderItem> renderItems() const noexcept { return items_; }

	Camera camera;
	LightManager lights;

private:
	EntityManager entities_;
	TransformManager transforms_;
	RenderableManager renderables_;
	SkeletonManager skeletons_;
	std::vector<RenderItem> items_;
};

} // namespace eos::render
