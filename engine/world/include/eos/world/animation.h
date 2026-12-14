#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "eos/core/math.h"
#include "eos/world/entity.h"

namespace eos::world {

class Scene;

enum class AnimationInterpolation {
	Step,
	Linear,
	// Cubic spline is accepted by the loader but sampled linearly for now.
	CubicSpline,
};

enum class AnimationPath {
	Translation,
	Rotation,
	Scale,
	Weights,
};

struct AnimationSampler {
	std::vector<float> times;
	// TRS values use components; weight values are flat key * weightCount.
	std::vector<float> values;
	uint32_t components = 0;
	uint32_t weightCount = 0;
	AnimationInterpolation interpolation = AnimationInterpolation::Linear;
};

struct AnimationChannel {
	uint32_t node = UINT32_MAX;
	uint32_t sampler = 0;
	AnimationPath path = AnimationPath::Translation;
};

struct AnimationClip {
	std::string name;
	std::vector<AnimationSampler> samplers;
	std::vector<AnimationChannel> channels;
	float duration = 0.0f;
};

struct AnimationSample {
	uint32_t node = UINT32_MAX;
	AnimationPath path = AnimationPath::Translation;
	eos::math::Vec4f value{};
	// For Weights samples, the interpolated values live in weights().
	uint32_t weightOffset = 0;
	uint32_t weightCount = 0;
};

struct AnimationBasePose {
	eos::math::Vec3f translation{0.0f, 0.0f, 0.0f};
	eos::math::Quat rotation = eos::math::Quat::identity();
	eos::math::Vec3f scale{1.0f, 1.0f, 1.0f};
};

// Minimal looping-capable player: one clip, a time cursor and per-channel
// samples. No blending or state machine.
class AnimationPlayer {
public:
	void setClip(AnimationClip clip);
	[[nodiscard]] const AnimationClip& clip() const noexcept { return clip_; }
	void setPlaying(bool playing) noexcept { playing_ = playing; }
	[[nodiscard]] bool playing() const noexcept { return playing_; }
	void setLooping(bool looping) noexcept { looping_ = looping; }
	[[nodiscard]] bool looping() const noexcept { return looping_; }
	void setTime(float seconds) noexcept;
	[[nodiscard]] float time() const noexcept { return time_; }
	void advance(float deltaSeconds) noexcept;

	// Re-samples the clip at the current time. apply() samples internally once;
	// lastSamples() exposes that result without sampling a second time.
	[[nodiscard]] std::span<const AnimationSample> sample();
	[[nodiscard]] std::span<const AnimationSample> lastSamples() const noexcept { return samples_; }
	[[nodiscard]] std::span<const float> weights() const noexcept { return weights_; }

	// Captures the authored local TRS once. apply() starts from this pose rather
	// than from the previous animated frame.
	void bind(Scene& scene, std::span<const Entity> nodes);
	[[nodiscard]] bool bound() const noexcept { return bound_; }

	// Applies sampled TRS channels to scene entities by node index. Weight
	// channels are available through weights() for the caller to upload.
	void apply(Scene& scene, std::span<const Entity> nodes);

private:
	AnimationClip clip_;
	float time_ = 0.0f;
	bool playing_ = false;
	bool looping_ = true;
	std::vector<AnimationSample> samples_;
	std::vector<float> weights_;
	std::vector<AnimationBasePose> basePose_;
	std::vector<AnimationBasePose> scratchPoses_;
	std::vector<uint8_t> scratchTouched_;
	std::vector<uint8_t> previousTouched_;
	bool bound_ = false;
};

} // namespace eos::world
