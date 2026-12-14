#include "eos/render/mesh_registry.h"

#include <algorithm>

namespace eos::render {

MeshRegistry::Handle MeshRegistry::insert(Mesh mesh) { return meshes_.emplace(std::move(mesh)); }

bool MeshRegistry::destroy(Handle handle) noexcept {
	const Mesh* mesh = meshes_.get(handle);
	if (mesh == nullptr)
		return false;
	const size_t morphCount = static_cast<size_t>(mesh->morphTargetCount) * static_cast<size_t>(mesh->morphVertexCount);
	if (morphCount != 0)
		releaseMorph(mesh->morphOffset, morphCount);
	return meshes_.destroy(handle);
}

Mesh* MeshRegistry::get(Handle handle) noexcept { return meshes_.get(handle); }

const Mesh* MeshRegistry::get(Handle handle) const noexcept { return meshes_.get(handle); }

Result<size_t> MeshRegistry::allocateMorph(size_t count, uint64_t maxStorageBytes) {
	if (count == 0)
		return size_t{0};
	const size_t previousSize = morphData_.size();
	const auto previousRanges = freeMorphRanges_;
	size_t offset = previousSize;
	bool reused = false;
	for (size_t rangeIndex = 0; rangeIndex < freeMorphRanges_.size(); ++rangeIndex) {
		MorphRange& range = freeMorphRanges_[rangeIndex];
		if (range.count < count)
			continue;
		offset = range.offset;
		reused = true;
		if (range.count == count) {
			freeMorphRanges_.erase(freeMorphRanges_.begin() + static_cast<std::ptrdiff_t>(rangeIndex));
		} else {
			range.offset += count;
			range.count -= count;
		}
		break;
	}
	if (!reused)
		morphData_.resize(previousSize + count);
	const uint64_t requiredBytes = static_cast<uint64_t>(morphData_.size()) * sizeof(MorphDeltaVertex);
	if (requiredBytes > maxStorageBytes) {
		morphData_.resize(previousSize);
		freeMorphRanges_ = previousRanges;
		return makeError("mesh morph deltas exceed the storage buffer binding limit", "eos.render");
	}
	return offset;
}

void MeshRegistry::releaseMorph(size_t offset, size_t count) noexcept {
	if (count == 0)
		return;
	freeMorphRanges_.push_back({offset, count});
	std::sort(freeMorphRanges_.begin(), freeMorphRanges_.end(), [](const MorphRange& a, const MorphRange& b) {
		return a.offset < b.offset;
	});
	for (size_t range = 1; range < freeMorphRanges_.size();) {
		MorphRange& previous = freeMorphRanges_[range - 1];
		const MorphRange& current = freeMorphRanges_[range];
		if (previous.offset + previous.count == current.offset) {
			previous.count += current.count;
			freeMorphRanges_.erase(freeMorphRanges_.begin() + static_cast<std::ptrdiff_t>(range));
		} else {
			++range;
		}
	}
	while (!freeMorphRanges_.empty() &&
		   freeMorphRanges_.back().offset + freeMorphRanges_.back().count == morphData_.size()) {
		morphData_.resize(freeMorphRanges_.back().offset);
		freeMorphRanges_.pop_back();
	}
}

void MeshRegistry::clear() noexcept {
	meshes_.clear();
	morphData_.clear();
	freeMorphRanges_.clear();
}

} // namespace eos::render
