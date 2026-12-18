#include "eos/world/skeleton.h"

#include <vector>

#include "eos/core/jobs.h"

namespace eos::world {

void SkeletonManager::add(Entity owner, SkinHandle skin, std::span<const SkinJoint> joints) {
	if (!owner)
		return;
	if (owner.index >= slots_.size())
		slots_.resize(owner.index + 1);

	Slot& slot = slots_[owner.index];
	if (!slot.alive || slot.generation != owner.generation) {
		slot = Slot{};
		slot.generation = owner.generation;
		slot.alive = true;
		++alive_;
	}
	slot.skin = skin;
	slot.joints.assign(joints.begin(), joints.end());
	slot.palette.resize(joints.size());
	slot.jointRevisions.assign(joints.size(), UINT64_MAX);
}

void SkeletonManager::remove(Entity owner) noexcept {
	Slot* slot = find(owner);
	if (slot == nullptr)
		return;
	slot->alive = false;
	slot->generation = 0;
	slot->skin = {};
	slot->joints.clear();
	slot->palette.clear();
	slot->jointRevisions.clear();
	--alive_;
}

void SkeletonManager::clear() noexcept {
	slots_.clear();
	updates_.clear();
	alive_ = 0;
}

std::span<const SkeletonUpdate> SkeletonManager::update(TransformManager& transforms) {
	transforms.update();
	updates_.clear();
	if (slots_.empty())
		return updates_;
	// Native builds rebuild independent skeleton palettes on the job system
	// (one job per skeleton/instance); the wasm fallback runs inline because
	// defaultThreadCount() is zero there.
	static eos::jobs::System jobs(eos::jobs::defaultThreadCount());
	const TransformManager& readOnly = transforms;
	std::vector<uint8_t> changed(slots_.size(), 0);
	jobs.parallelFor(slots_.size(), 1, [&](size_t begin, size_t end) {
		for (size_t index = begin; index < end; ++index) {
			Slot& slot = slots_[index];
			if (!slot.alive || slot.joints.empty())
				continue;
			if (slot.jointRevisions.size() != slot.joints.size())
				slot.jointRevisions.assign(slot.joints.size(), UINT64_MAX);
			bool slotChanged = false;
			for (size_t joint = 0; joint < slot.joints.size(); ++joint) {
				const uint64_t revision = readOnly.worldRevision(slot.joints[joint].entity);
				if (revision != slot.jointRevisions[joint]) {
					slot.jointRevisions[joint] = revision;
					slotChanged = true;
				}
			}
			if (!slotChanged)
				continue;
			slot.palette.resize(slot.joints.size());
			for (size_t joint = 0; joint < slot.joints.size(); ++joint) {
				slot.palette[joint] = readOnly.world(slot.joints[joint].entity) * slot.joints[joint].inverseBind;
			}
			changed[index] = 1;
		}
	});
	for (size_t index = 0; index < slots_.size(); ++index) {
		if (changed[index] != 0)
			updates_.push_back({slots_[index].skin, slots_[index].palette});
	}
	return updates_;
}

SkeletonManager::Slot* SkeletonManager::find(Entity owner) noexcept {
	if (!owner || owner.index >= slots_.size())
		return nullptr;
	Slot& slot = slots_[owner.index];
	if (!slot.alive || slot.generation != owner.generation)
		return nullptr;
	return &slot;
}

} // namespace eos::world
