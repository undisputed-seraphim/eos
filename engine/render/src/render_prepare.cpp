#include "eos/render/renderer.h"

#include <span>

#include "eos/core/math.h"

namespace eos::render {

eos::math::AABB Renderer::worldBoundsFor(const RenderItem& item) const noexcept {
	const Mesh* mesh = findMesh(item.mesh);
	if (mesh == nullptr)
		return eos::math::AABB::empty();
	const uint32_t skin = deform_.resolve(item.skin);
	const SkinResource* skinResource = deform_.get(item.skin);
	const bool skinned = skin != 0 && skinResource != nullptr && !skinResource->palette.empty() &&
						 mesh->maxJointIndex < skinResource->palette.size();
	if (!skinned)
		return eos::math::transformed(mesh->bounds, item.transform);
	return skinBoundsCache_.query(skin, item.mesh.index, mesh->bounds, skinResource->palette);
}

} // namespace eos::render
