#include "eos/render/pipeline_desc.h"

#include <algorithm>
#include <utility>

namespace eos::render {

uint64_t shaderContentHash(
	std::string_view vertexEntry,
	std::string_view vertexWgsl,
	std::string_view fragmentEntry,
	std::string_view fragmentWgsl) noexcept {
	uint64_t hash = 14695981039346656037ull;
	const auto mix = [&](std::string_view bytes) {
		for (const unsigned char byte : bytes) {
			hash ^= byte;
			hash *= 1099511628211ull;
		}
		// Separator so concatenation boundaries are content-distinct.
		hash ^= 0xFFu;
		hash *= 1099511628211ull;
	};
	mix(vertexEntry);
	mix(vertexWgsl);
	mix(fragmentEntry);
	mix(fragmentWgsl);
	return hash;
}

PipelineRegistry::Entry PipelineRegistry::intern(PipelineDesc desc) {
	normalize(desc);
	if (const auto found = byDesc_.find(desc); found != byDesc_.end()) {
		const Slot& slot = slots_[found->second];
		return {found->second, slot.generation};
	}

	uint32_t index = UINT32_MAX;
	if (!freeSlots_.empty()) {
		index = freeSlots_.back();
		freeSlots_.pop_back();
	} else {
		index = static_cast<uint32_t>(slots_.size());
		slots_.push_back({});
	}
	Slot& slot = slots_[index];
	slot.desc = std::move(desc);
	slot.live = true;
	++slot.generation;
	byDesc_.emplace(slot.desc, index);
	++revision_;
	return {index, slot.generation};
}

PipelineRegistry::Entry PipelineRegistry::find(const PipelineDesc& desc) const {
	PipelineDesc normalized = desc;
	normalize(normalized);
	const auto found = byDesc_.find(normalized);
	if (found == byDesc_.end())
		return {};
	return {found->second, slots_[found->second].generation};
}

std::optional<uint32_t> PipelineRegistry::erase(const PipelineDesc& desc) {
	PipelineDesc normalized = desc;
	normalize(normalized);
	const auto found = byDesc_.find(normalized);
	if (found == byDesc_.end())
		return std::nullopt;
	const uint32_t index = found->second;
	byDesc_.erase(found);
	slots_[index].live = false;
	freeSlots_.push_back(index);
	++revision_;
	return index;
}

std::vector<uint32_t> PipelineRegistry::takeDefinition(uint32_t definition) {
	std::vector<uint32_t> ids;
	for (const auto& [desc, index] : byDesc_) {
		if (desc.definition == definition)
			ids.push_back(index);
	}
	for (const uint32_t index : ids) {
		const PipelineDesc& desc = slots_[index].desc;
		byDesc_.erase(desc);
		slots_[index].live = false;
		freeSlots_.push_back(index);
	}
	if (!ids.empty())
		++revision_;
	std::sort(ids.begin(), ids.end());
	return ids;
}

std::vector<uint32_t> PipelineRegistry::takeOwner(PipelineOwner owner) {
	std::vector<uint32_t> ids;
	for (const auto& [desc, index] : byDesc_) {
		if (desc.owner == owner)
			ids.push_back(index);
	}
	for (const uint32_t index : ids) {
		const PipelineDesc& desc = slots_[index].desc;
		byDesc_.erase(desc);
		slots_[index].live = false;
		freeSlots_.push_back(index);
	}
	if (!ids.empty())
		++revision_;
	std::sort(ids.begin(), ids.end());
	return ids;
}

uint32_t PipelineRegistry::generation(uint32_t id) const noexcept {
	if (id >= slots_.size())
		return 0;
	return slots_[id].generation;
}

PipelineRegistry::CountSummary PipelineRegistry::countForDefinition(uint32_t definition) const noexcept {
	CountSummary summary;
	FlatSet<uint64_t> variants;
	for (const auto& [desc, index] : byDesc_) {
		(void)index;
		if (desc.definition != definition)
			continue;
		++summary.statePermutations;
		const uint64_t key = (static_cast<uint64_t>(static_cast<uint8_t>(desc.passKind)) << 32) | desc.featureMask;
		variants.insert(key);
	}
	summary.variants = static_cast<uint32_t>(variants.size());
	return summary;
}

} // namespace eos::render
