#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include "eos/asset_runtime/instance.h"
#include "eos/assets/gltf.h"
#include "eos/core/error.h"
#include "eos/render/renderer.h"
#include "eos/world/scene.h"

namespace eos::samples {

// Canonical conformance rig shared with tests/vrm_reference/render.html.
inline constexpr float kVrmConformanceEv100 = -0.2630344058f; // -log2(1.2), exposure = 1
inline constexpr float kVrmCameraFovY = 0.6108652382f;		  // 35 degrees
inline constexpr float kVrmLightYaw = 0.5667292175f;
inline constexpr float kVrmLightPitch = 0.8870356412f;
inline constexpr float kVrmSpringStepSeconds = 1.0f / 60.0f;
inline constexpr float kVrmSpringPoseYaw = 0.55f;
inline constexpr float kVrmSpringPosePitch = -0.35f;

struct VrmViewerOptions {
	std::string model;
	float ev100 = kVrmConformanceEv100;
	float illuminance = 1.0f;
	float ambientFraction = 0.05f;
	uint32_t outputTransform = 0;
	bool outlines = true;
	bool shadows = true;
	bool edges = false;
	float lightYaw = kVrmLightYaw;
	float lightPitch = kVrmLightPitch;
	float cameraYaw = 0.0f;
	float animationTime = -1.0f;
	size_t animationIndex = 0;
	// Fixed-step spring capture. Zero leaves the authored rest pose untouched.
	int32_t springSteps = 0;
};

struct VrmViewerScene {
	VrmViewerScene() = default;
	VrmViewerScene(const VrmViewerScene&) = delete;
	VrmViewerScene& operator=(const VrmViewerScene&) = delete;
	VrmViewerScene(VrmViewerScene&&) noexcept = default;
	// Release the destination instance before replacing its scene, then move
	// the stable scene pointer and its instance in the safe order.
	VrmViewerScene& operator=(VrmViewerScene&& other) noexcept {
		if (this == &other)
			return *this;
		instance = {};
		scene = std::move(other.scene);
		resources = std::move(other.resources);
		instance = std::move(other.instance);
		view = other.view;
		return *this;
	}

	// The scene address is stable across moves so instances keep a valid pointer.
	std::unique_ptr<eos::world::Scene> scene = std::make_unique<eos::world::Scene>();
	std::shared_ptr<eos::asset_runtime::AssetResources> resources;
	eos::asset_runtime::Instance instance;
	eos::render::View view;
};

[[nodiscard]] eos::Result<VrmViewerScene> buildVrmViewerScene(
	eos::render::Renderer& renderer,
	const eos::assets::GltfAsset& asset,
	const VrmViewerOptions& options);

// Applies the same light-rig calculation the interactive viewer uses.
void applyVrmLight(eos::world::Scene& scene, const VrmViewerOptions& options);

} // namespace eos::samples
