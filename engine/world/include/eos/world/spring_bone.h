#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "eos/core/math.h"
#include "eos/world/entity.h"
#include "eos/world/scene.h"

namespace eos::world {

enum class SpringColliderShape {
	Sphere,
	Capsule,
};

struct SpringCollider {
	uint32_t node = UINT32_MAX;
	SpringColliderShape shape = SpringColliderShape::Sphere;
	eos::math::Vec3f offset{};
	eos::math::Vec3f tail{};
	float radius = 0.0f;
};

struct SpringColliderGroup {
	std::vector<uint32_t> colliders;
};

struct SpringJoint {
	uint32_t node = UINT32_MAX;
	float hitRadius = 0.0f;
	float stiffness = 1.0f;
	float gravityPower = 0.0f;
	eos::math::Vec3f gravityDir{0.0f, -1.0f, 0.0f};
	float dragForce = 0.4f;
};

struct Spring {
	std::string name;
	uint32_t center = UINT32_MAX;
	std::vector<uint32_t> colliderGroups;
	std::vector<SpringJoint> joints;
};

struct SpringBone {
	std::vector<SpringCollider> colliders;
	std::vector<SpringColliderGroup> colliderGroups;
	std::vector<Spring> springs;
};

// Deterministic VRMC_springBone solver matching three-vrm's VRMSpringBoneJoint
// update: rest bone axis is the normalized child local translation, inertia
// and positions live in the spring center's space, and pairwise joints skip
// the final tail node. Sphere and capsule colliders, stiffness, drag and
// gravity are supported. Step explicitly for fixed-time captures.
class SpringBoneSolver {
public:
	void bind(Scene& scene, std::span<const Entity> nodeEntities, const SpringBone& springBone);
	void clear() noexcept;
	[[nodiscard]] bool empty() const noexcept { return joints_.empty(); }

	void step(Scene& scene, float deltaSeconds);

private:
	struct JointState {
		Entity entity{};
		Entity child{};
		Entity center{};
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
		Entity entity{};
		SpringCollider shape;
	};

	struct SpringState {
		Entity center{};
		std::vector<size_t> joints;
		std::vector<size_t> colliders;
	};

	std::vector<JointState> joints_;
	std::vector<ColliderState> colliders_;
	std::vector<SpringState> springs_;
};

} // namespace eos::world
