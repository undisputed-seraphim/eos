#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "eos/assets/gltf.h"
#include "eos/core/math.h"
#include "eos/render/entity.h"
#include "eos/render/scene.h"

namespace eos::scene {

// Deterministic VRMC_springBone solver matching three-vrm's VRMSpringBoneJoint
// update: rest bone axis is the normalized child local translation, inertia
// and positions live in the spring center's space, and pairwise joints skip
// the final tail node. Sphere and capsule colliders, stiffness, drag and
// gravity are supported. Step explicitly for fixed-time captures.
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
		eos::render::Entity child{};
		eos::render::Entity center{};
		eos::math::Mat4f restLocalMatrix = eos::math::Mat4f::identity();
		eos::math::Vec3f restTranslation{};
		eos::math::Quat restRotation = eos::math::Quat::identity();
		eos::math::Vec3f restScale{1.0f, 1.0f, 1.0f};
		eos::math::Vec3f initialLocalChildPosition{0.0f, 0.0f, 0.07f};
		eos::math::Vec3f boneAxis{0.0f, 0.0f, 1.0f};
		float hitRadius = 0.0f;
		float stiffness = 1.0f;
		float gravityPower = 0.0f;
		eos::math::Vec3f gravityDir{0.0f, -1.0f, 0.0f};
		float dragForce = 0.4f;
		// Current and previous tails in spring-center space.
		eos::math::Vec3f currentTail{};
		eos::math::Vec3f previousTail{};
		std::vector<size_t> colliders;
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
