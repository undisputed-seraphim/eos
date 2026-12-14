#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace eos {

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

} // namespace eos
