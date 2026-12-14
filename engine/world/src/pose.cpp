#include "eos/world/pose.h"

#include <algorithm>
#include <cmath>
#include <map>

#include "eos/world/transform.h"

namespace eos::world {
namespace {

[[nodiscard]] AnimationBasePose decomposeLocal(const eos::math::Mat4f& matrix) noexcept {
	AnimationBasePose pose;
	pose.translation = {matrix(3, 0), matrix(3, 1), matrix(3, 2)};
	eos::math::Vec3f x{matrix(0, 0), matrix(0, 1), matrix(0, 2)};
	eos::math::Vec3f y{matrix(1, 0), matrix(1, 1), matrix(1, 2)};
	eos::math::Vec3f z{matrix(2, 0), matrix(2, 1), matrix(2, 2)};
	const float sx = eos::math::length(x);
	const float sy = eos::math::length(y);
	const float sz = eos::math::length(z);
	pose.scale = {sx, sy, sz};
	if (sx > 1.0e-8f)
		x = x / sx;
	if (sy > 1.0e-8f)
		y = y / sy;
	if (sz > 1.0e-8f)
		z = z / sz;
	if (eos::math::dot(eos::math::cross(x, y), z) < 0.0f) {
		pose.scale.x = -pose.scale.x;
		x = x * -1.0f;
	}
	const float trace = x.x + y.y + z.z;
	if (trace > 0.0f) {
		const float s = std::sqrt(trace + 1.0f) * 2.0f;
		pose.rotation = {(y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, 0.25f * s};
	} else if (x.x > y.y && x.x > z.z) {
		const float s = std::sqrt(1.0f + x.x - y.y - z.z) * 2.0f;
		pose.rotation = {0.25f * s, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s};
	} else if (y.y > z.z) {
		const float s = std::sqrt(1.0f + y.y - x.x - z.z) * 2.0f;
		pose.rotation = {(y.x + x.y) / s, 0.25f * s, (z.y + y.z) / s, (z.x - x.z) / s};
	} else {
		const float s = std::sqrt(1.0f + z.z - x.x - y.y) * 2.0f;
		pose.rotation = {(z.x + x.z) / s, (z.y + y.z) / s, 0.25f * s, (x.y - y.x) / s};
	}
	pose.rotation = eos::math::normalize(pose.rotation);
	return pose;
}

} // namespace

void InstancePose::bind(
	const Scene& scene,
	std::span<const Entity> nodes,
	std::span<const std::vector<Entity>> nodeRenderables,
	std::span<const MorphTargetBase> morphTargets) {
	nodes_.assign(nodes.begin(), nodes.end());
	nodeRenderables_.clear();
	nodeRenderables_.reserve(nodeRenderables.size());
	for (const auto& list : nodeRenderables)
		nodeRenderables_.push_back(list);
	basePose_.resize(nodes_.size());
	for (size_t index = 0; index < nodes_.size(); ++index)
		basePose_[index] = decomposeLocal(scene.transforms().local(nodes_[index]));
	for (LocalSource& source : localSources_)
		source.overrides.clear();
	morphChannels_.clear();
	std::map<uint64_t, size_t> indexByKey;
	for (const MorphTargetBase& target : morphTargets) {
		const uint64_t key = morphKey(target.node, target.target);
		if (indexByKey.contains(key))
			continue;
		indexByKey.emplace(key, morphChannels_.size());
		MorphChannel channel;
		channel.node = target.node;
		channel.target = target.target;
		channel.base = target.baseWeight;
		morphChannels_.push_back(channel);
	}
	resolvedMorph_.clear();
	bound_ = true;
}

void InstancePose::clearSource(PoseSource source) {
	const size_t index = static_cast<size_t>(source);
	localSources_[index].overrides.clear();
	for (MorphChannel& channel : morphChannels_)
		channel.modes[index] = 0;
}

void InstancePose::setLocal(PoseSource source, uint32_t node, const AnimationBasePose& pose) {
	if (node >= nodes_.size())
		return;
	const size_t index = static_cast<size_t>(source);
	auto& overrides = localSources_[index].overrides;
	if (overrides.size() != nodes_.size())
		overrides.resize(nodes_.size());
	overrides[node] = pose;
}

void InstancePose::setMorph(PoseSource source, uint32_t node, uint32_t target, float value, bool additive) {
	const uint64_t key = morphKey(node, target);
	auto found = std::find_if(morphChannels_.begin(), morphChannels_.end(), [&](const MorphChannel& channel) {
		return morphKey(channel.node, channel.target) == key;
	});
	if (found == morphChannels_.end()) {
		MorphChannel channel;
		channel.node = node;
		channel.target = target;
		morphChannels_.push_back(channel);
		found = std::prev(morphChannels_.end());
	}
	const size_t index = static_cast<size_t>(source);
	found->values[index] = value;
	found->modes[index] = additive ? 2 : 1;
}

void InstancePose::setClipSamples(std::span<const AnimationSample> samples, std::span<const float> weights) {
	clearSource(PoseSource::Clip);
	const size_t sourceIndex = static_cast<size_t>(PoseSource::Clip);
	auto& overrides = localSources_[sourceIndex].overrides;
	overrides.resize(nodes_.size());
	for (const AnimationSample& sample : samples) {
		if (sample.node >= nodes_.size())
			continue;
		if (sample.path == AnimationPath::Weights) {
			for (uint32_t target = 0; target < sample.weightCount; ++target) {
				const size_t weightIndex = sample.weightOffset + target;
				if (weightIndex < weights.size())
					setMorph(PoseSource::Clip, sample.node, target, weights[weightIndex]);
			}
			continue;
		}
		if (!overrides[sample.node])
			overrides[sample.node] = basePose_[sample.node];
		AnimationBasePose& value = *overrides[sample.node];
		switch (sample.path) {
		case AnimationPath::Translation:
			value.translation = {sample.value.x, sample.value.y, sample.value.z};
			break;
		case AnimationPath::Rotation:
			value.rotation = eos::math::normalize({sample.value.x, sample.value.y, sample.value.z, sample.value.w});
			break;
		case AnimationPath::Scale:
			value.scale = {sample.value.x, sample.value.y, sample.value.z};
			break;
		case AnimationPath::Weights:
			break;
		}
	}
}

void InstancePose::apply(Scene& scene) {
	if (!bound_)
		return;
	std::vector<AnimationBasePose> poses = basePose_;
	for (size_t source = 0; source < static_cast<size_t>(PoseSource::Count); ++source) {
		const auto& overrides = localSources_[source].overrides;
		if (overrides.size() != nodes_.size())
			continue;
		for (size_t node = 0; node < nodes_.size(); ++node) {
			if (overrides[node])
				poses[node] = *overrides[node];
		}
	}
	for (size_t node = 0; node < nodes_.size(); ++node) {
		if (!nodes_[node])
			continue;
		scene.transforms().setLocal(
			nodes_[node], eos::math::compose(poses[node].translation, poses[node].rotation, poses[node].scale));
	}

	uint32_t maxTarget = 0;
	for (const MorphChannel& channel : morphChannels_)
		maxTarget = std::max(maxTarget, channel.target + 1);
	resolvedMorph_.assign(nodes_.size(), {});
	for (auto& weights : resolvedMorph_)
		weights.assign(maxTarget, 0.0f);
	for (const MorphChannel& channel : morphChannels_) {
		if (channel.node >= resolvedMorph_.size())
			continue;
		float value = channel.base;
		for (size_t source = 0; source < static_cast<size_t>(PoseSource::Count); ++source) {
			if (channel.modes[source] == 1)
				value = channel.values[source];
			else if (channel.modes[source] == 2)
				value += channel.values[source];
		}
		resolvedMorph_[channel.node][channel.target] = value;
	}
	for (size_t node = 0; node < nodes_.size(); ++node) {
		if (node >= nodeRenderables_.size())
			continue;
		for (const Entity entity : nodeRenderables_[node]) {
			Renderable* renderable = scene.renderables().get(entity);
			if (renderable == nullptr)
				continue;
			if (!resolvedMorph_[node].empty())
				renderable->morphWeights = resolvedMorph_[node];
		}
	}
}

} // namespace eos::world
