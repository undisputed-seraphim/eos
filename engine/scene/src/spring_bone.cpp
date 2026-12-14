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

[[nodiscard]] eos::math::Vec3f
closestPointOnSegment(const eos::math::Vec3f& point, const eos::math::Vec3f& a, const eos::math::Vec3f& b) noexcept {
	const eos::math::Vec3f ab = b - a;
	const float lengthSquared = eos::math::dot(ab, ab);
	if (lengthSquared < 1.0e-10f)
		return a;
	const float t = std::clamp(eos::math::dot(point - a, ab) / lengthSquared, 0.0f, 1.0f);
	return a + ab * t;
}

[[nodiscard]] eos::math::Vec3f normalizedOr(const eos::math::Vec3f& value, const eos::math::Vec3f& fallback) noexcept {
	const float length = eos::math::length(value);
	return length > 1.0e-8f ? value / length : fallback;
}

[[nodiscard]] eos::math::Vec3f translationOf(const eos::math::Mat4f& matrix) noexcept {
	return {matrix(3, 0), matrix(3, 1), matrix(3, 2)};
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
	scene.transforms().update();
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
		// Consecutive joints form one bone/tail pair. The final joint is only
		// the tail of the previous pair and is not simulated, matching three-vrm.
		for (size_t jointIndex = 0; jointIndex + 1 < source.joints.size(); ++jointIndex) {
			const eos::assets::VrmSpringJoint& joint = source.joints[jointIndex];
			const eos::assets::VrmSpringJoint& tail = source.joints[jointIndex + 1];
			if (joint.node >= nodeEntities.size() || tail.node >= nodeEntities.size())
				continue;
			JointState state;
			state.entity = nodeEntities[joint.node];
			state.child = nodeEntities[tail.node];
			state.center = spring.center;
			state.restLocalMatrix = scene.transforms().local(state.entity);
			state.restTranslation = translationOf(state.restLocalMatrix);
			state.restRotation = decomposeRotation(state.restLocalMatrix);
			state.restScale = {
				eos::math::length(
					eos::math::Vec3f{
						state.restLocalMatrix(0, 0), state.restLocalMatrix(0, 1), state.restLocalMatrix(0, 2)}),
				eos::math::length(
					eos::math::Vec3f{
						state.restLocalMatrix(1, 0), state.restLocalMatrix(1, 1), state.restLocalMatrix(1, 2)}),
				eos::math::length(
					eos::math::Vec3f{
						state.restLocalMatrix(2, 0), state.restLocalMatrix(2, 1), state.restLocalMatrix(2, 2)}),
			};
			const eos::math::Mat4f childLocal = scene.transforms().local(state.child);
			eos::math::Vec3f childPosition = translationOf(childLocal);
			if (eos::math::dot(childPosition, childPosition) < 1.0e-12f) {
				const eos::math::Vec3f restPosition = normalizedOr(state.restTranslation, {0.0f, 0.0f, 1.0f});
				childPosition = restPosition * 0.07f;
			}
			state.initialLocalChildPosition = childPosition;
			state.boneAxis = normalizedOr(childPosition, {0.0f, 0.0f, 1.0f});
			state.hitRadius = joint.hitRadius;
			state.stiffness = joint.stiffness;
			state.gravityPower = joint.gravityPower;
			state.gravityDir = joint.gravityDir;
			state.dragForce = joint.dragForce;
			state.colliders = spring.colliders;

			const eos::math::Mat4f centerWorld =
				state.center ? scene.transforms().world(state.center) : eos::math::Mat4f::identity();
			const eos::math::Mat4f worldToCenter =
				state.center ? eos::math::inverse(centerWorld) : eos::math::Mat4f::identity();
			const eos::math::Mat4f boneWorld = scene.transforms().world(state.entity);
			const eos::math::Vec3f tailWorld =
				eos::math::transformPointAffine(boneWorld, state.initialLocalChildPosition);
			state.currentTail = eos::math::transformPointAffine(worldToCenter, tailWorld);
			state.previousTail = state.currentTail;

			const size_t stored = joints_.size();
			joints_.push_back(std::move(state));
			spring.joints.push_back(stored);
		}
		if (!spring.joints.empty())
			springs_.push_back(std::move(spring));
	}
}

void SpringBoneSolver::step(eos::render::Scene& scene, float deltaSeconds) {
	if (deltaSeconds <= 0.0f || joints_.empty())
		return;
	const float delta = deltaSeconds;
	scene.transforms().update();
	for (const SpringState& spring : springs_) {
		for (const size_t jointIndex : spring.joints) {
			JointState& joint = joints_[jointIndex];
			if (!joint.entity)
				continue;
			const eos::math::Mat4f centerWorld =
				joint.center ? scene.transforms().world(joint.center) : eos::math::Mat4f::identity();
			const eos::math::Mat4f worldToCenter =
				joint.center ? eos::math::inverse(centerWorld) : eos::math::Mat4f::identity();
			const eos::math::Mat4f boneWorld = scene.transforms().world(joint.entity);
			const eos::math::Vec3f worldPosition = translationOf(boneWorld);
			const eos::math::Vec3f childWorldPosition =
				joint.child ? translationOf(scene.transforms().world(joint.child))
							: eos::math::transformPointAffine(boneWorld, joint.initialLocalChildPosition);
			const float worldSpaceBoneLength = eos::math::length(worldPosition - childWorldPosition);

			const eos::render::Entity parent = scene.transforms().parent(joint.entity);
			const eos::math::Mat4f parentWorld =
				parent ? scene.transforms().world(parent) : eos::math::Mat4f::identity();
			const eos::math::Mat4f restWorld = parentWorld * joint.restLocalMatrix;
			const eos::math::Mat4f restWorldInverse = eos::math::inverse(restWorld);
			const eos::math::Vec3f worldSpaceBoneAxis =
				normalizedOr(eos::math::transformVector(restWorld, joint.boneAxis), {0.0f, 0.0f, 1.0f});

			// Inertia is integrated in center space, then moved to world space
			// where stiffness and gravity are applied in spec units.
			eos::math::Vec3f nextCenter =
				joint.currentTail + (joint.currentTail - joint.previousTail) * (1.0f - joint.dragForce);
			eos::math::Vec3f nextTail = eos::math::transformPointAffine(centerWorld, nextCenter);
			nextTail = nextTail + worldSpaceBoneAxis * (joint.stiffness * delta) +
					   joint.gravityDir * (joint.gravityPower * delta);
			nextTail =
				worldPosition + normalizedOr(nextTail - worldPosition, worldSpaceBoneAxis) * worldSpaceBoneLength;

			for (const size_t colliderIndex : joint.colliders) {
				const ColliderState& collider = colliders_[colliderIndex];
				if (!collider.entity)
					continue;
				const eos::math::Mat4f colliderWorld = scene.transforms().world(collider.entity);
				const eos::math::Vec3f offsetPoint =
					eos::math::transformPointAffine(colliderWorld, collider.shape.offset);
				eos::math::Vec3f deltaVec{};
				if (collider.shape.shape == eos::assets::VrmColliderShape::Capsule) {
					const eos::math::Vec3f tailPoint =
						eos::math::transformPointAffine(colliderWorld, collider.shape.tail);
					const eos::math::Vec3f nearest = closestPointOnSegment(nextTail, offsetPoint, tailPoint);
					deltaVec = nextTail - nearest;
				} else {
					deltaVec = nextTail - offsetPoint;
				}
				const float distance = eos::math::length(deltaVec);
				const float signedDistance = distance - collider.shape.radius - joint.hitRadius;
				if (signedDistance < 0.0f) {
					const eos::math::Vec3f normal = normalizedOr(deltaVec, {0.0f, 1.0f, 0.0f});
					nextTail = nextTail + normal * (-signedDistance);
					nextTail = worldPosition +
							   normalizedOr(nextTail - worldPosition, worldSpaceBoneAxis) * worldSpaceBoneLength;
				}
			}

			joint.previousTail = joint.currentTail;
			joint.currentTail = eos::math::transformPointAffine(worldToCenter, nextTail);

			const eos::math::Vec3f localTail =
				normalizedOr(eos::math::transformPointAffine(restWorldInverse, nextTail), joint.boneAxis);
			const eos::math::Quat localRotation =
				eos::math::normalize(joint.restRotation * rotationFromTo(joint.boneAxis, localTail));
			scene.transforms().setLocal(
				joint.entity, eos::math::compose(joint.restTranslation, localRotation, joint.restScale));
			scene.transforms().update();
		}
	}
}

} // namespace eos::scene
