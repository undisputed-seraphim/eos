#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "eos/world/animation.h"
#include "eos/world/entity.h"
#include "eos/world/renderable.h"
#include "eos/world/scene.h"

namespace eos::world {

enum class PoseSource : uint32_t {
	Clip = 0,
	Expression = 1,
	LookAt = 2,
	Procedural = 3,
	Count = 4,
};

struct MorphTargetBase {
	uint32_t node = 0;
	uint32_t target = 0;
	float baseWeight = 0.0f;
};

// Per-instance local TRS buffer plus morph channels keyed by (node, target).
// Sources accumulate in a fixed order (clip, expression, look-at, procedural)
// and one apply step writes both transforms and renderable morph weights;
// spring bones run afterward.
class InstancePose {
public:
	void bind(
		const Scene& scene,
		std::span<const Entity> nodes,
		std::span<const std::vector<Entity>> nodeRenderables,
		std::span<const MorphTargetBase> morphTargets = {});
	[[nodiscard]] bool bound() const noexcept { return bound_; }

	void clearSource(PoseSource source);
	void setLocal(PoseSource source, uint32_t node, const AnimationBasePose& pose);
	void setMorph(PoseSource source, uint32_t node, uint32_t target, float value, bool additive = false);
	void setClipSamples(std::span<const AnimationSample> samples, std::span<const float> weights);

	void apply(Scene& scene);

private:
	[[nodiscard]] static uint64_t morphKey(uint32_t node, uint32_t target) noexcept {
		return (static_cast<uint64_t>(node) << 32) | target;
	}

	struct LocalSource {
		std::vector<std::optional<AnimationBasePose>> overrides;
	};
	struct MorphChannel {
		uint32_t node = 0;
		uint32_t target = 0;
		float base = 0.0f;
		std::array<float, static_cast<size_t>(PoseSource::Count)> values{};
		std::array<uint8_t, static_cast<size_t>(PoseSource::Count)> modes{};
	};

	std::vector<Entity> nodes_;
	std::vector<std::vector<Entity>> nodeRenderables_;
	std::vector<AnimationBasePose> basePose_;
	std::array<LocalSource, static_cast<size_t>(PoseSource::Count)> localSources_;
	std::vector<MorphChannel> morphChannels_;
	std::vector<std::vector<float>> resolvedMorph_;
	bool bound_ = false;
};

} // namespace eos::world
