#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "eos/assets/gltf.h"
#include "eos/core/math.h"
#include "eos/render/entity.h"
#include "eos/render/scene.h"

namespace eos::scene {

// Deterministic VRMC_springBone subset: one or more chains resolved from the
// asset's spring groups, sphere and capsule colliders, stiffness, drag and
// gravity. The solver writes local rotations back through the scene transform
// manager and is stepped explicitly by the caller so fixed-time captures are
// reproducible.
class SpringBoneSolver {
public:
	void bind(
		eos::render::Scene& scene,
		std::span<const eos::render::Entity> nodeEntities,
		const eos::assets::VrmSpringBone& springBone);
	void clear() noexcept;
	[[nodiscard]] bool empty() const noexcept { return joints_.empty(); }

	void step(eos::render::Scene& scene, float deltaSeconds);

private:
	struct JointState {
		eos::render::Entity entity{};
		eos::render::Entity parent{};
		eos::math::Vec3f restTranslation{};
		eos::math::Quat restRotation = eos::math::Quat::identity();
		eos::math::Vec3f restScale{1.0f, 1.0f, 1.0f};
		float length = 0.07f;
		float hitRadius = 0.0f;
		float stiffness = 1.0f;
		float gravityPower = 0.0f;
		eos::math::Vec3f gravityDir{0.0f, -1.0f, 0.0f};
		float dragForce = 0.5f;
		eos::math::Vec3f currentTail{};
		eos::math::Vec3f previousTail{};
		bool initialized = false;
	};

	struct ColliderState {
		eos::render::Entity entity{};
		eos::assets::VrmSpringCollider shape;
	};

	struct SpringState {
		eos::render::Entity center{};
		std::vector<size_t> joints;
		std::vector<size_t> colliders;
	};

	std::vector<JointState> joints_;
	std::vector<ColliderState> colliders_;
	std::vector<SpringState> springs_;
};

} // namespace eos::scene
