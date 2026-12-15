#include "eos/world/animation.h"

#include <algorithm>
#include <cmath>

#include "eos/world/scene.h"

namespace eos::world {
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

} // namespace eos::world
