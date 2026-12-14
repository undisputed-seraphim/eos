#include "eos/render/animation.h"

#include <algorithm>
#include <cmath>

#include "eos/render/scene.h"

namespace eos::render {
namespace {

[[nodiscard]] size_t findKey(std::span<const float> times, float time) noexcept {
	if (times.size() < 2)
		return 0;
	const auto found = std::upper_bound(times.begin(), times.end(), time);
	if (found == times.begin())
		return 0;
	return static_cast<size_t>(found - times.begin() - 1);
}

[[nodiscard]] float keyFactor(std::span<const float> times, size_t key, float time) noexcept {
	if (key + 1 >= times.size())
		return 0.0f;
	const float span = times[key + 1] - times[key];
	if (span <= 1.0e-8f)
		return 0.0f;
	return std::clamp((time - times[key]) / span, 0.0f, 1.0f);
}

[[nodiscard]] eos::math::Vec4f
sampleVector(const AnimationSampler& sampler, size_t key, float factor, AnimationPath path) noexcept {
	const eos::math::Vec4f a{
		sampler.values[key * sampler.components + 0],
		sampler.values[key * sampler.components + 1],
		sampler.values[key * sampler.components + 2],
		sampler.components > 3 ? sampler.values[key * sampler.components + 3] : 0.0f};
	if (sampler.interpolation == AnimationInterpolation::Step || key + 1 >= sampler.times.size())
		return a;
	const eos::math::Vec4f b{
		sampler.values[(key + 1) * sampler.components + 0],
		sampler.values[(key + 1) * sampler.components + 1],
		sampler.values[(key + 1) * sampler.components + 2],
		sampler.components > 3 ? sampler.values[(key + 1) * sampler.components + 3] : 0.0f};
	if (path == AnimationPath::Rotation) {
		const eos::math::Quat rotation = eos::math::slerp({a.x, a.y, a.z, a.w}, {b.x, b.y, b.z, b.w}, factor);
		return {rotation.x, rotation.y, rotation.z, rotation.w};
	}
	return a + (b - a) * factor;
}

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
	// Column-major rotation matrix to quaternion.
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

void AnimationPlayer::setClip(AnimationClip clip) {
	clip_ = std::move(clip);
	time_ = 0.0f;
	samples_.clear();
	weights_.clear();
}

void AnimationPlayer::setTime(float seconds) noexcept {
	time_ = std::max(seconds, 0.0f);
	if (clip_.duration > 0.0f) {
		if (looping_)
			time_ = std::fmod(time_, clip_.duration);
		else
			time_ = std::min(time_, clip_.duration);
	}
}

void AnimationPlayer::advance(float deltaSeconds) noexcept {
	if (playing_)
		setTime(time_ + std::max(deltaSeconds, 0.0f));
}

void AnimationPlayer::bind(Scene& scene, std::span<const Entity> nodes) {
	basePose_.resize(nodes.size());
	for (size_t index = 0; index < nodes.size(); ++index)
		basePose_[index] = decomposeLocal(scene.transforms().local(nodes[index]));
	previousTouched_.assign(nodes.size(), 0);
	bound_ = true;
}

void AnimationPlayer::apply(Scene& scene, std::span<const Entity> nodes) {
	if (!bound_ || basePose_.size() != nodes.size())
		bind(scene, nodes);
	scratchPoses_ = basePose_;
	scratchTouched_.assign(nodes.size(), 0);
	auto& values = scratchPoses_;
	auto& touched = scratchTouched_;
	const std::span<const AnimationSample> sampled = sample();
	for (const AnimationSample& sampleValue : sampled) {
		if (sampleValue.node >= values.size() || sampleValue.path == AnimationPath::Weights)
			continue;
		AnimationBasePose& value = values[sampleValue.node];
		touched[sampleValue.node] = 1;
		switch (sampleValue.path) {
		case AnimationPath::Translation:
			value.translation = {sampleValue.value.x, sampleValue.value.y, sampleValue.value.z};
			break;
		case AnimationPath::Rotation:
			value.rotation = eos::math::normalize(
				{sampleValue.value.x, sampleValue.value.y, sampleValue.value.z, sampleValue.value.w});
			break;
		case AnimationPath::Scale:
			value.scale = {sampleValue.value.x, sampleValue.value.y, sampleValue.value.z};
			break;
		case AnimationPath::Weights:
			break;
		}
	}
	if (previousTouched_.size() != values.size())
		previousTouched_.assign(values.size(), 0);
	for (size_t index = 0; index < values.size(); ++index) {
		// Nodes touched by a previous clip but not this one return to the
		// authored base pose instead of keeping the stale clip pose.
		if ((!touched[index] && !previousTouched_[index]) || !nodes[index])
			continue;
		scene.transforms().setLocal(
			nodes[index], eos::math::compose(values[index].translation, values[index].rotation, values[index].scale));
	}
	previousTouched_ = touched;
}

std::span<const AnimationSample> AnimationPlayer::sample() {
	samples_.clear();
	weights_.clear();
	if (clip_.samplers.empty())
		return samples_;
	const float time = clip_.duration > 0.0f ? std::min(time_, clip_.duration) : time_;
	for (const AnimationChannel& channel : clip_.channels) {
		if (channel.sampler >= clip_.samplers.size())
			continue;
		const AnimationSampler& sampler = clip_.samplers[channel.sampler];
		const size_t key = findKey(sampler.times, time);
		const float factor = keyFactor(sampler.times, key, time);
		if (sampler.times.empty())
			continue;
		const size_t nextKey = std::min(key + 1, sampler.times.size() - 1);
		if (channel.path == AnimationPath::Weights) {
			if (sampler.weightCount == 0 ||
				(nextKey + 1) * static_cast<size_t>(sampler.weightCount) > sampler.values.size()) {
				continue;
			}
			const uint32_t offset = static_cast<uint32_t>(weights_.size());
			for (uint32_t weight = 0; weight < sampler.weightCount; ++weight) {
				const size_t index = key * sampler.weightCount + weight;
				const float a = sampler.values[index];
				float value = a;
				if (sampler.interpolation != AnimationInterpolation::Step && key + 1 < sampler.times.size()) {
					const float b = sampler.values[(key + 1) * sampler.weightCount + weight];
					value = a + (b - a) * factor;
				}
				weights_.push_back(value);
			}
			samples_.push_back({channel.node, channel.path, {}, offset, sampler.weightCount});
			continue;
		}
		const uint32_t minimumComponents = channel.path == AnimationPath::Rotation ? 4u : 3u;
		if (sampler.components < minimumComponents ||
			(nextKey + 1) * static_cast<size_t>(sampler.components) > sampler.values.size()) {
			continue;
		}
		samples_.push_back({channel.node, channel.path, sampleVector(sampler, key, factor, channel.path), 0, 0});
	}
	return samples_;
}

} // namespace eos::render
