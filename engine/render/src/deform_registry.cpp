#include "eos/render/deform_registry.h"

namespace eos::render {

DeformRegistry::Handle DeformRegistry::create() { return slots_.emplace(); }

Result<void> DeformRegistry::setPalette(Handle handle, std::span<const eos::math::Mat4f> palette) {
	SkinResource* skin = slots_.get(handle);
	if (skin == nullptr)
		return makeError("invalid skin handle", "eos.render");
	skin->palette.assign(palette.begin(), palette.end());
	return {};
}

bool DeformRegistry::destroy(Handle handle) noexcept { return slots_.destroy(handle); }

void DeformRegistry::beginFrame() {
	skinData_.assign(1, eos::math::Mat4f::identity());
	morphWeightData_.assign(1, 0.0f);
}

uint32_t DeformRegistry::appendSkinPalette(std::span<const eos::math::Mat4f> palette) {
	const uint32_t offset = static_cast<uint32_t>(skinData_.size());
	skinData_.insert(skinData_.end(), palette.begin(), palette.end());
	return offset;
}

uint32_t DeformRegistry::appendMorphWeights(std::span<const float> weights) {
	const uint32_t offset = static_cast<uint32_t>(morphWeightData_.size());
	morphWeightData_.insert(morphWeightData_.end(), weights.begin(), weights.end());
	return offset;
}

void DeformRegistry::clear() noexcept {
	slots_.clear();
	skinData_.clear();
	morphWeightData_.clear();
}

} // namespace eos::render
