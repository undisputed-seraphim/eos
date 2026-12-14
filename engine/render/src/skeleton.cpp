#include "eos/render/skeleton.h"

namespace eos::render {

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
	for (Slot& slot : slots_) {
		if (!slot.alive || slot.joints.empty())
			continue;
		if (slot.jointRevisions.size() != slot.joints.size())
			slot.jointRevisions.assign(slot.joints.size(), UINT64_MAX);
		bool changed = false;
		for (size_t joint = 0; joint < slot.joints.size(); ++joint) {
			const uint64_t revision = transforms.worldRevision(slot.joints[joint].entity);
			if (revision != slot.jointRevisions[joint]) {
				slot.jointRevisions[joint] = revision;
				changed = true;
			}
		}
		if (!changed)
			continue;
		slot.palette.resize(slot.joints.size());
		for (size_t joint = 0; joint < slot.joints.size(); ++joint)
			slot.palette[joint] = transforms.world(slot.joints[joint].entity) * slot.joints[joint].inverseBind;
		updates_.push_back({slot.skin, slot.palette});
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

} // namespace eos::render
