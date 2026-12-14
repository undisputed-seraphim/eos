#include <boost/test/unit_test.hpp>

#include <array>
#include <cmath>
#include <string>

#include "eos/assets/gltf.h"
#include "eos/render/scene.h"
#include "eos/scene/spring_bone.h"

namespace {

eos::assets::VrmSpringJoint makeJoint(uint32_t node, float stiffness, float gravityPower, float dragForce = 0.5f) {
	eos::assets::VrmSpringJoint joint;
	joint.node = node;
	joint.stiffness = stiffness;
	joint.gravityPower = gravityPower;
	joint.gravityDir = {0.0f, -1.0f, 0.0f};
	joint.dragForce = dragForce;
	return joint;
}

BOOST_AUTO_TEST_SUITE(spring_bone_suite)

BOOST_AUTO_TEST_CASE(vrm_deform_fixture_imports_humanoid_and_animation) {
	const std::string path = std::string(EOS_FIXTURE_DIR) + "/VrmDeform.vrm";
	auto asset = eos::assets::loadGltf(path);
	BOOST_REQUIRE(asset);
	BOOST_REQUIRE(asset->vrm.present);
	BOOST_CHECK_EQUAL(asset->vrm.meta.name, "Eos Deform Fixture");
	BOOST_CHECK_EQUAL(asset->vrm.humanoid.find("hips"), 1u);
	BOOST_CHECK_EQUAL(asset->vrm.humanoid.find("head"), 2u);
	BOOST_REQUIRE_EQUAL(asset->animations.size(), 1u);
	BOOST_CHECK_EQUAL(asset->animations[0].name, "Wave");
	BOOST_CHECK_EQUAL(asset->animations[0].channels.size(), 2u);
	BOOST_CHECK_CLOSE(asset->animations[0].duration, 1.0f, 0.001f);
	BOOST_REQUIRE_EQUAL(asset->skins.size(), 1u);
	BOOST_CHECK_EQUAL(asset->skins[0].joints.size(), 2u);
	BOOST_REQUIRE_EQUAL(asset->meshes.size(), 1u);
	BOOST_CHECK_EQUAL(asset->meshes[0].morphTargets.size(), 1u);
}

BOOST_AUTO_TEST_CASE(identity_negative_y_chain_hangs_under_gravity) {
	eos::render::Scene scene;
	const eos::render::Entity root = scene.create();
	const eos::render::Entity jointA = scene.create();
	const eos::render::Entity jointB = scene.create();
	scene.transforms().setParent(jointA, root);
	scene.transforms().setParent(jointB, jointA);
	scene.transforms().setLocal(jointA, eos::math::Mat4f::identity());
	scene.transforms().setLocal(jointB, eos::math::translationMatrix({0.0f, -0.2f, 0.0f}));

	eos::assets::VrmSpringBone bones;
	eos::assets::VrmSpring spring;
	spring.name = "down";
	spring.joints = {makeJoint(1, 0.1f, 9.0f), makeJoint(2, 0.1f, 9.0f)};
	bones.springs.push_back(spring);
	const std::array<eos::render::Entity, 3> nodes = {root, jointA, jointB};
	eos::scene::SpringBoneSolver solver;
	solver.bind(scene, nodes, bones);
	BOOST_REQUIRE(!solver.empty());
	for (int step = 0; step < 60; ++step)
		solver.step(scene, 1.0f / 60.0f);
	scene.transforms().update();
	const eos::math::Mat4f world = scene.transforms().world(jointA);
	const eos::math::Vec3f head = eos::math::transformPointAffine(world, {0.0f, 0.0f, 0.0f});
	const eos::math::Vec3f tail = eos::math::transformPointAffine(world, {0.0f, -0.2f, 0.0f});
	const eos::math::Vec3f direction = eos::math::normalize(tail - head);
	BOOST_CHECK_CLOSE(eos::math::length(tail - head), 0.2f, 0.5f);
	// The rest axis is -Y, so gravity must keep the chain hanging down instead
	// of flipping it toward the old hard-coded +Y axis.
	BOOST_CHECK_LT(direction.y, -0.9f);
	BOOST_CHECK_GT(direction.y, -1.001f);
}

BOOST_AUTO_TEST_CASE(center_space_prevents_root_translation_swing) {
	eos::render::Scene scene;
	const eos::render::Entity center = scene.create();
	const eos::render::Entity jointA = scene.create();
	const eos::render::Entity jointB = scene.create();
	scene.transforms().setParent(jointA, center);
	scene.transforms().setParent(jointB, jointA);
	scene.transforms().setLocal(jointA, eos::math::Mat4f::identity());
	scene.transforms().setLocal(jointB, eos::math::translationMatrix({0.0f, -0.2f, 0.0f}));

	eos::assets::VrmSpringBone bones;
	eos::assets::VrmSpring spring;
	spring.name = "centered";
	spring.center = 0;
	spring.joints = {makeJoint(1, 0.2f, 0.0f), makeJoint(2, 0.2f, 0.0f)};
	bones.springs.push_back(spring);
	const std::array<eos::render::Entity, 3> nodes = {center, jointA, jointB};
	eos::scene::SpringBoneSolver solver;
	solver.bind(scene, nodes, bones);
	BOOST_REQUIRE(!solver.empty());

	// Move the center node/root after binding. With center-space integration the
	// chain translates rigidly and does not swing from the old tail position.
	scene.transforms().setLocal(center, eos::math::translationMatrix({1.5f, 0.25f, -0.75f}));
	for (int step = 0; step < 30; ++step)
		solver.step(scene, 1.0f / 60.0f);
	scene.transforms().update();
	const eos::math::Mat4f world = scene.transforms().world(jointA);
	const eos::math::Vec3f head = eos::math::transformPointAffine(world, {0.0f, 0.0f, 0.0f});
	const eos::math::Vec3f tail = eos::math::transformPointAffine(world, {0.0f, -0.2f, 0.0f});
	const eos::math::Vec3f direction = eos::math::normalize(tail - head);
	BOOST_CHECK_CLOSE(head.x, 1.5f, 0.01f);
	BOOST_CHECK_CLOSE(head.y, 0.25f, 0.01f);
	BOOST_CHECK_CLOSE(head.z, -0.75f, 0.01f);
	BOOST_CHECK_LT(direction.y, -0.99f);
	BOOST_CHECK_SMALL(direction.x, 0.01f);
	BOOST_CHECK_SMALL(direction.z, 0.01f);
}

BOOST_AUTO_TEST_CASE(pairwise_solver_skips_the_tail_joint) {
	eos::render::Scene scene;
	const eos::render::Entity root = scene.create();
	const eos::render::Entity jointA = scene.create();
	const eos::render::Entity jointB = scene.create();
	const eos::render::Entity tail = scene.create();
	scene.transforms().setParent(jointA, root);
	scene.transforms().setParent(jointB, jointA);
	scene.transforms().setParent(tail, jointB);
	scene.transforms().setLocal(jointA, eos::math::translationMatrix({0.0f, 0.0f, 0.0f}));
	scene.transforms().setLocal(jointB, eos::math::translationMatrix({0.0f, -0.2f, 0.0f}));
	scene.transforms().setLocal(tail, eos::math::translationMatrix({0.0f, -0.2f, 0.0f}));

	eos::assets::VrmSpringBone bones;
	eos::assets::VrmSpring spring;
	spring.joints = {makeJoint(1, 0.0f, 2.0f), makeJoint(2, 0.0f, 2.0f), makeJoint(3, 0.0f, 2.0f)};
	bones.springs.push_back(spring);
	const std::array<eos::render::Entity, 4> nodes = {root, jointA, jointB, tail};
	eos::scene::SpringBoneSolver solver;
	solver.bind(scene, nodes, bones);
	for (int step = 0; step < 10; ++step)
		solver.step(scene, 1.0f / 60.0f);
	scene.transforms().update();
	const eos::math::Mat4f tailLocal = scene.transforms().local(tail);
	const eos::math::Mat4f expectedTail = eos::math::translationMatrix({0.0f, -0.2f, 0.0f});
	for (size_t index = 0; index < 16; ++index)
		BOOST_CHECK_CLOSE(tailLocal.data[index] + 1.0e-5f, expectedTail.data[index] + 1.0e-5f, 0.05f);
}

BOOST_AUTO_TEST_CASE(spring_collider_pushes_tail_outward) {
	eos::render::Scene scene;
	const eos::render::Entity root = scene.create();
	const eos::render::Entity joint = scene.create();
	const eos::render::Entity tip = scene.create();
	const eos::render::Entity collider = scene.create();
	scene.transforms().setParent(joint, root);
	scene.transforms().setLocal(
		joint, eos::math::rotationMatrix(eos::math::fromAxisAngle({1.0f, 0.0f, 0.0f}, 1.57079632679f)));
	scene.transforms().setParent(tip, joint);
	scene.transforms().setLocal(tip, eos::math::translationMatrix({0.0f, 0.2f, 0.0f}));
	scene.transforms().setLocal(collider, eos::math::translationMatrix({0.05f, 0.0f, 0.2f}));

	eos::assets::VrmSpringBone bones;
	eos::assets::VrmSpringCollider sphere;
	sphere.node = 3;
	sphere.shape = eos::assets::VrmColliderShape::Sphere;
	sphere.offset = {0.0f, 0.0f, 0.0f};
	sphere.radius = 0.08f;
	bones.colliders.push_back(sphere);
	eos::assets::VrmSpringColliderGroup group;
	group.colliders = {0};
	bones.colliderGroups.push_back(group);
	eos::assets::VrmSpring spring;
	spring.colliderGroups = {0};
	eos::assets::VrmSpringJoint first = makeJoint(1, 100.0f, 0.0f);
	first.hitRadius = 0.01f;
	spring.joints = {first, makeJoint(2, 0.0f, 0.0f)};
	bones.springs.push_back(spring);
	const std::array<eos::render::Entity, 4> nodes = {root, joint, tip, collider};
	eos::scene::SpringBoneSolver solver;
	solver.bind(scene, nodes, bones);
	BOOST_REQUIRE(!solver.empty());
	for (int step = 0; step < 20; ++step)
		solver.step(scene, 1.0f / 60.0f);
	scene.transforms().update();
	const eos::math::Mat4f world = scene.transforms().world(joint);
	const eos::math::Vec3f tail = eos::math::transformPointAffine(world, {0.0f, 0.2f, 0.0f});
	const eos::math::Vec3f center = {0.05f, 0.0f, 0.2f};
	const float minimum = 0.08f + 0.01f;
	const float distance = eos::math::length(tail - center);
	BOOST_CHECK_GT(distance, 0.05f);
	BOOST_CHECK_GT(distance, minimum - 0.01f);
	BOOST_CHECK_LT(tail.x, 0.01f);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
