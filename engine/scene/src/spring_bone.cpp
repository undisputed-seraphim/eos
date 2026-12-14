#include "eos/scene/spring_bone.h"

#include <algorithm>
#include <cmath>

namespace eos::scene {
namespace {

[[nodiscard]] eos::math::Quat decomposeRotation(const eos::math::Mat4f& matrix) noexcept {
	eos::math::Vec3f x{matrix(0, 0), matrix(0, 1), matrix(0, 2)};
	eos::math::Vec3f y{matrix(1, 0), matrix(1, 1), matrix(1, 2)};
	eos::math::Vec3f z{matrix(2, 0), matrix(2, 1), matrix(2, 2)};
	const float sx = eos::math::length(x);
	const float sy = eos::math::length(y);
	const float sz = eos::math::length(z);
	if (sx > 1.0e-8f)
		x = x / sx;
	if (sy > 1.0e-8f)
		y = y / sy;
	if (sz > 1.0e-8f)
		z = z / sz;
	if (eos::math::dot(eos::math::cross(x, y), z) < 0.0f)
		x = x * -1.0f;
	const float trace = x.x + y.y + z.z;
	eos::math::Quat rotation;
	if (trace > 0.0f) {
		const float s = std::sqrt(trace + 1.0f) * 2.0f;
		rotation = {(y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, 0.25f * s};
	} else if (x.x > y.y && x.x > z.z) {
		const float s = std::sqrt(1.0f + x.x - y.y - z.z) * 2.0f;
		rotation = {0.25f * s, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s};
	} else if (y.y > z.z) {
		const float s = std::sqrt(1.0f + y.y - x.x - z.z) * 2.0f;
		rotation = {(y.x + x.y) / s, 0.25f * s, (z.y + y.z) / s, (z.x - x.z) / s};
	} else {
		const float s = std::sqrt(1.0f + z.z - x.x - y.y) * 2.0f;
		rotation = {(z.x + x.z) / s, (z.y + y.z) / s, 0.25f * s, (x.y - y.x) / s};
	}
	return eos::math::normalize(rotation);
}

[[nodiscard]] eos::math::Quat rotationFromTo(const eos::math::Vec3f& from, const eos::math::Vec3f& to) noexcept {
	const float lengths = std::sqrt(eos::math::dot(from, from) * eos::math::dot(to, to));
	if (lengths < 1.0e-8f)
		return eos::math::Quat::identity();
	const float cosine = std::clamp(eos::math::dot(from, to) / lengths, -1.0f, 1.0f);
	if (cosine > 0.9999f)
		return eos::math::Quat::identity();
	if (cosine < -0.9999f) {
		eos::math::Vec3f axis = eos::math::cross(from, {1.0f, 0.0f, 0.0f});
		if (eos::math::dot(axis, axis) < 1.0e-8f)
			axis = eos::math::cross(from, {0.0f, 1.0f, 0.0f});
		return eos::math::fromAxisAngle(axis, 3.14159265358979323846f);
	}
	const eos::math::Vec3f axis = eos::math::cross(from, to);
	const float s = std::sqrt((1.0f + cosine) * 2.0f);
	return eos::math::normalize({axis.x / s, axis.y / s, axis.z / s, s * 0.5f});
}

[[nodiscard]] eos::math::Mat3f rotationBasis(const eos::math::Mat4f& world) noexcept {
	eos::math::Mat3f out;
	for (size_t column = 0; column < 3; ++column) {
		eos::math::Vec3f axis{
			world(column, 0),
			world(column, 1),
			world(column, 2),
		};
		const float length = eos::math::length(axis);
		if (length > 1.0e-8f)
			axis = axis / length;
		out(column, 0) = axis.x;
		out(column, 1) = axis.y;
		out(column, 2) = axis.z;
	}
	return out;
}

[[nodiscard]] eos::math::Vec3f
closestPointOnSegment(const eos::math::Vec3f& point, const eos::math::Vec3f& a, const eos::math::Vec3f& b) noexcept {
	const eos::math::Vec3f ab = b - a;
	const float lengthSquared = eos::math::dot(ab, ab);
	if (lengthSquared < 1.0e-10f)
		return a;
	const float t = std::clamp(eos::math::dot(point - a, ab) / lengthSquared, 0.0f, 1.0f);
	return a + ab * t;
}

} // namespace

void SpringBoneSolver::clear() noexcept {
	joints_.clear();
	colliders_.clear();
	springs_.clear();
}

void SpringBoneSolver::bind(
	eos::render::Scene& scene,
	std::span<const eos::render::Entity> nodeEntities,
	const eos::assets::VrmSpringBone& springBone) {
	clear();
	if (springBone.springs.empty())
		return;
	colliders_.reserve(springBone.colliders.size());
	for (const eos::assets::VrmSpringCollider& source : springBone.colliders) {
		ColliderState state;
		if (source.node < nodeEntities.size())
			state.entity = nodeEntities[source.node];
		state.shape = source;
		colliders_.push_back(state);
	}
	for (const eos::assets::VrmSpring& source : springBone.springs) {
		SpringState spring;
		if (source.center < nodeEntities.size())
			spring.center = nodeEntities[source.center];
		for (const uint32_t groupIndex : source.colliderGroups) {
			if (groupIndex >= springBone.colliderGroups.size())
				continue;
			for (const uint32_t colliderIndex : springBone.colliderGroups[groupIndex].colliders)
				if (colliderIndex < colliders_.size())
					spring.colliders.push_back(colliderIndex);
		}
		for (size_t jointIndex = 0; jointIndex < source.joints.size(); ++jointIndex) {
			const eos::assets::VrmSpringJoint& joint = source.joints[jointIndex];
			if (joint.node >= nodeEntities.size())
				continue;
			JointState state;
			state.entity = nodeEntities[joint.node];
			state.parent = scene.transforms().parent(state.entity);
			const eos::math::Mat4f local = scene.transforms().local(state.entity);
			state.restTranslation = {local(3, 0), local(3, 1), local(3, 2)};
			state.restScale = {
				eos::math::length(eos::math::Vec3f{local(0, 0), local(0, 1), local(0, 2)}),
				eos::math::length(eos::math::Vec3f{local(1, 0), local(1, 1), local(1, 2)}),
				eos::math::length(eos::math::Vec3f{local(2, 0), local(2, 1), local(2, 2)}),
			};
			state.restRotation = decomposeRotation(local);
			state.hitRadius = joint.hitRadius;
			state.stiffness = joint.stiffness;
			state.gravityPower = joint.gravityPower;
			state.gravityDir = joint.gravityDir;
			state.dragForce = joint.dragForce;
			bool foundChildLength = false;
			if (jointIndex + 1 < source.joints.size()) {
				const uint32_t nextNode = source.joints[jointIndex + 1].node;
				if (nextNode < nodeEntities.size() &&
					scene.transforms().parent(nodeEntities[nextNode]) == state.entity) {
					const eos::math::Mat4f childLocal = scene.transforms().local(nodeEntities[nextNode]);
					const float length =
						eos::math::length(eos::math::Vec3f{childLocal(3, 0), childLocal(3, 1), childLocal(3, 2)});
					if (length > 1.0e-5f) {
						state.length = length;
						foundChildLength = true;
					}
				}
			}
			if (!foundChildLength) {
				for (const eos::render::Entity child : nodeEntities) {
					if (scene.transforms().parent(child) != state.entity)
						continue;
					const eos::math::Mat4f childLocal = scene.transforms().local(child);
					const float length =
						eos::math::length(eos::math::Vec3f{childLocal(3, 0), childLocal(3, 1), childLocal(3, 2)});
					if (length > 1.0e-5f) {
						state.length = length;
						break;
					}
				}
			}
			const size_t stored = joints_.size();
			joints_.push_back(state);
			spring.joints.push_back(stored);
		}
		if (!spring.joints.empty())
			springs_.push_back(std::move(spring));
	}
}

void SpringBoneSolver::step(eos::render::Scene& scene, float deltaSeconds) {
	if (deltaSeconds <= 0.0f || joints_.empty())
		return;
	const float dt = std::min(deltaSeconds, 0.05f);
	scene.transforms().update();
	for (SpringState& spring : springs_) {
		for (const size_t jointIndex : spring.joints) {
			JointState& joint = joints_[jointIndex];
			if (!joint.entity)
				continue;
			const eos::math::Mat4f parentWorld =
				joint.parent ? scene.transforms().world(joint.parent) : eos::math::Mat4f::identity();
			const eos::math::Mat4f world = scene.transforms().world(joint.entity);
			const eos::math::Vec3f head{world(3, 0), world(3, 1), world(3, 2)};
			const eos::math::Mat3f parentBasis = rotationBasis(parentWorld);
			const eos::math::Vec3f restAxis = eos::math::rotate(joint.restRotation, {0.0f, 1.0f, 0.0f});
			const eos::math::Vec3f restDirection = parentBasis * restAxis;
			const eos::math::Vec3f restTail = head + restDirection * joint.length;
			if (!joint.initialized) {
				joint.currentTail = restTail;
				joint.previousTail = restTail;
				joint.initialized = true;
			}
			eos::math::Vec3f tail = joint.currentTail;
			const eos::math::Vec3f velocity = tail - joint.previousTail;
			joint.previousTail = joint.currentTail;

			// Verlet-style mass-spring toward the rest tail, with drag damping.
			const float drag = std::clamp(1.0f - joint.dragForce * dt, 0.0f, 1.0f);
			tail = tail + velocity * drag;
			tail = tail + joint.gravityDir * (joint.gravityPower * dt * dt * 9.81f);
			const float stiffness = std::clamp(joint.stiffness * dt, 0.0f, 1.0f);
			tail = tail + (restTail - tail) * stiffness;

			// Keep the segment length fixed around the joint head.
			eos::math::Vec3f direction = tail - head;
			if (eos::math::dot(direction, direction) < 1.0e-10f)
				direction = restDirection;
			direction = eos::math::normalize(direction);
			tail = head + direction * joint.length;

			// Sphere and capsule colliders push the tail away from their surface.
			for (const size_t colliderIndex : spring.colliders) {
				const ColliderState& collider = colliders_[colliderIndex];
				if (!collider.entity)
					continue;
				const eos::math::Mat4f colliderWorld = scene.transforms().world(collider.entity);
				const eos::math::Vec3f center = eos::math::transformPointAffine(colliderWorld, collider.shape.offset);
				eos::math::Vec3f nearest = center;
				if (collider.shape.shape == eos::assets::VrmColliderShape::Capsule) {
					const eos::math::Vec3f tailWorld =
						eos::math::transformPointAffine(colliderWorld, collider.shape.tail);
					nearest = closestPointOnSegment(tail, center, tailWorld);
				}
				const float minimum = std::max(collider.shape.radius + joint.hitRadius, 0.0f);
				eos::math::Vec3f delta = tail - nearest;
				const float distanceSquared = eos::math::dot(delta, delta);
				if (distanceSquared < minimum * minimum) {
					const float distance = std::sqrt(distanceSquared);
					const eos::math::Vec3f normal =
						distance > 1.0e-6f ? delta / distance : eos::math::Vec3f{0.0f, 1.0f, 0.0f};
					tail = nearest + normal * minimum;
					direction = eos::math::normalize(tail - head);
					tail = head + direction * joint.length;
				}
			}
			joint.currentTail = tail;

			// Convert the world-space tail direction into a local rotation that
			// preserves the joint's rest translation and scale.
			const eos::math::Vec3f parentDirection = eos::math::transpose(parentBasis) * direction;
			const eos::math::Quat delta = rotationFromTo(restAxis, parentDirection);
			const eos::math::Quat localRotation = eos::math::normalize(delta * joint.restRotation);
			const eos::math::Mat4f local = eos::math::compose(joint.restTranslation, localRotation, joint.restScale);
			scene.transforms().setLocal(joint.entity, local);
			scene.transforms().update();
		}
	}
}

} // namespace eos::scene
