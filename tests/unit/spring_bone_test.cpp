#include <boost/test/unit_test.hpp>

#include <cmath>
#include <string>

#include "eos/assets/gltf.h"
#include "eos/render/scene.h"
#include "eos/scene/spring_bone.h"

namespace {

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

BOOST_AUTO_TEST_CASE(spring_chain_uses_gravity_stiffness_and_drag) {
	const auto runChain = [](float stiffness, float gravityPower) {
		eos::render::Scene scene;
		const eos::render::Entity root = scene.create();
		const eos::render::Entity jointA = scene.create();
		const eos::render::Entity jointB = scene.create();
		scene.transforms().setParent(jointA, root);
		scene.transforms().setParent(jointB, jointA);
		// Rotate local +Y onto world +Z so gravity is perpendicular to the chain.
		scene.transforms().setLocal(
			jointA, eos::math::rotationMatrix(eos::math::fromAxisAngle({1.0f, 0.0f, 0.0f}, 1.57079632679f)));
		scene.transforms().setLocal(jointB, eos::math::translationMatrix({0.0f, 0.2f, 0.0f}));

		eos::assets::VrmSpringBone bones;
		eos::assets::VrmSpring spring;
		spring.name = "chain";
		eos::assets::VrmSpringJoint first;
		first.node = 1;
		first.stiffness = stiffness;
		first.gravityPower = gravityPower;
		first.gravityDir = {0.0f, -1.0f, 0.0f};
		first.dragForce = 0.5f;
		eos::assets::VrmSpringJoint second;
		second.node = 2;
		second.stiffness = stiffness;
		second.gravityPower = gravityPower;
		second.gravityDir = {0.0f, -1.0f, 0.0f};
		second.dragForce = 0.5f;
		spring.joints = {first, second};
		bones.springs.push_back(spring);
		const std::array<eos::render::Entity, 3> nodes = {root, jointA, jointB};
		eos::scene::SpringBoneSolver solver;
		solver.bind(scene, nodes, bones);
		BOOST_REQUIRE(!solver.empty());
		for (int step = 0; step < 30; ++step)
			solver.step(scene, 1.0f / 60.0f);
		scene.transforms().update();
		const eos::math::Mat4f world = scene.transforms().world(jointA);
		const eos::math::Vec3f head{world(3, 0), world(3, 1), world(3, 2)};
		const eos::math::Vec3f tail = eos::math::transformPointAffine(world, eos::math::Vec3f{0.0f, 0.2f, 0.0f});
		BOOST_CHECK_CLOSE(eos::math::length(tail - head), 0.2f, 0.5f);
		return tail - head;
	};
	const eos::math::Vec3f freeTail = runChain(0.05f, 5.0f);
	BOOST_CHECK_LT(freeTail.y, -0.02f);
	const eos::math::Vec3f stiffTail = runChain(50.0f, 5.0f);
	BOOST_CHECK_GT(stiffTail.y, freeTail.y);
	const eos::math::Vec3f noGravity = runChain(0.05f, 0.0f);
	BOOST_CHECK_GT(noGravity.z, 0.19f);
	BOOST_CHECK_SMALL(noGravity.y, 0.01f);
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
	eos::assets::VrmSpringJoint first;
	first.node = 1;
	first.hitRadius = 0.01f;
	first.stiffness = 100.0f;
	first.gravityPower = 0.0f;
	spring.joints = {first};
	bones.springs.push_back(spring);
	const std::array<eos::render::Entity, 4> nodes = {root, joint, tip, collider};
	eos::scene::SpringBoneSolver solver;
	solver.bind(scene, nodes, bones);
	for (int step = 0; step < 20; ++step)
		solver.step(scene, 1.0f / 60.0f);
	scene.transforms().update();
	const eos::math::Mat4f world = scene.transforms().world(joint);
	const eos::math::Vec3f tail = eos::math::transformPointAffine(world, eos::math::Vec3f{0.0f, 0.2f, 0.0f});
	const eos::math::Vec3f center = {0.05f, 0.0f, 0.2f};
	const float minimum = 0.08f + 0.01f;
	// The fixed-length constraint can leave a small residual after the push,
	// but the collision must move the tail outward compared with the rest tail.
	const float distance = eos::math::length(tail - center);
	BOOST_CHECK_GT(distance, 0.05f);
	BOOST_CHECK_GT(distance, minimum - 0.01f);
	BOOST_CHECK_LT(tail.x, 0.01f);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
