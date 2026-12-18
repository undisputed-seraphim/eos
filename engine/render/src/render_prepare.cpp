#include "eos/render/renderer.h"

#include <span>

#include "eos/core/math.h"

namespace eos::render {

eos::math::AABB Renderer::worldBoundsFor(const RenderItem& item, const Mesh* mesh) const noexcept {
	if (mesh == nullptr)
		return eos::math::AABB::empty();
	if ((mesh->featureMask & eos::material::kDeformationFeatureMask) != 0) {
		if (const auto found = cachedDeformedBounds_.find(item.objectId); found != cachedDeformedBounds_.end()) {
			if (found->second.bounds.valid())
				return found->second.bounds;
		}
	}
	const uint32_t skin = deform_.resolve(item.skin);
	const SkinResource* skinResource = deform_.get(item.skin);
	const bool skinned = skin != 0 && skinResource != nullptr && !skinResource->palette.empty() &&
						 mesh->maxJointIndex < skinResource->palette.size();
	if (!skinned)
		return eos::math::transformed(mesh->bounds, item.transform);
	// Frame-zero fallback before the GPU bounds readback lands: the bind-pose
	// AABB transformed by every joint palette matrix, computed directly (no
	// per-frame skin-bounds cache).
	eos::math::AABB bounds = eos::math::AABB::empty();
	for (const eos::math::Mat4f& joint : skinResource->palette)
		bounds = bounds.merged(eos::math::transformed(mesh->bounds, joint));
	return bounds;
}

} // namespace eos::render
