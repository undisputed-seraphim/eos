#pragma once

#include <algorithm>
#include <cmath>

#include "eos/core/math.h"
#include "eos/world/camera.h"
#include "eos/world/scene.h"

namespace eos::samples {

// Sample-side camera framing helper. Asset instantiation deliberately does not
// own camera or lighting state.
inline void frameBounds(eos::world::Camera& camera, const eos::math::AABB& bounds) {
	const eos::math::Vec3f center = bounds.center();
	const eos::math::Vec3f extents = bounds.extents();
	const float radius = std::max({extents.x, extents.y, extents.z});
	camera.position = center;
	camera.target = center;
	camera.fovYRadians = eos::math::radians(45.0f);
	const float distance = radius / std::tan(camera.fovYRadians * 0.5f) * 1.7f;
	camera.position += eos::math::normalize(eos::math::Vec3f{0.6f, 0.35f, 1.0f}) * distance;
}

// Default glTF viewer rig: EV100 plus a physically scaled key light.
inline void configureGltfLighting(eos::world::Scene& scene, float ev100) {
	scene.camera.ev100 = ev100;
	scene.lights.keyLight().direction = {0.4f, 0.8f, 0.6f};
	scene.lights.keyLight().color = {1.0f, 0.96f, 0.9f};
	scene.lights.keyLight().illuminance = 100000.0f;
}

} // namespace eos::samples
