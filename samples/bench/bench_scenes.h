#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "eos/asset_runtime/asset_resources.h"
#include "eos/asset_runtime/instance.h"
#include "eos/core/error.h"
#include "eos/render/renderer.h"
#include "eos/world/pose.h"
#include "eos/world/scene.h"

namespace eos::bench {

// A deterministic benchmark scene and its fixed camera/animation path. Both the
// native eos_bench tool and the web bench page reuse the same builders.
struct BenchScene {
	struct AnimatedNode {
		uint32_t node = UINT32_MAX;
		eos::world::AnimationBasePose base{};
		float yawAmplitude = 0.0f;
		float pitchAmplitude = 0.0f;
		float speed = 1.0f;
	};

	std::string name;
	std::unique_ptr<eos::world::Scene> scene = std::make_unique<eos::world::Scene>();
	std::shared_ptr<eos::asset_runtime::AssetResources> resources;
	std::vector<eos::asset_runtime::Instance> instances;
	std::vector<eos::world::ExpressionDefinition> expressions;
	std::vector<AnimatedNode> animatedNodes;
	eos::render::View view;
	uint32_t instanceCount = 0;
	bool characters = false;
	bool cameraInside = false;

	[[nodiscard]] eos::Result<void> update(double seconds);
};

// sceneName: "characters", "scale" or "scale-inside". assetPath is the
// Seed-san VRM used by the characters scene and ignored by scales.
[[nodiscard]] eos::Result<BenchScene>
createBenchScene(eos::render::Renderer& renderer, std::string_view sceneName, std::string_view assetPath);

[[nodiscard]] bool isValidBenchSceneName(std::string_view name) noexcept;

} // namespace eos::bench
