#include <boost/test/unit_test.hpp>

#include <array>

#include "eos/render/scene.h"

namespace {

BOOST_AUTO_TEST_SUITE(skeleton_suite)

BOOST_AUTO_TEST_CASE(joint_palettes_follow_transform_dirty_flags) {
	eos::render::Scene scene;
	const eos::render::Entity root = scene.create();
	const eos::render::Entity child = scene.create();
	scene.transforms().setLocal(root, eos::math::translationMatrix({0.0f, 1.0f, 0.0f}));
	scene.transforms().setLocal(child, eos::math::translationMatrix({0.0f, 0.0f, 1.0f}));
	scene.transforms().setParent(child, root);

	const std::array<eos::render::SkinJoint, 2> joints = {{
		{root, eos::math::Mat4f::identity()},
		{child, eos::math::Mat4f::identity()},
	}};
	const eos::render::Entity owner = scene.create();
	scene.skeletons().add(owner, eos::render::SkinHandle{1, 1}, joints);

	auto updates = scene.skeletons().update(scene.transforms());
	BOOST_REQUIRE_EQUAL(updates.size(), 1u);
	BOOST_REQUIRE_EQUAL(updates[0].palette.size(), 2u);
	BOOST_CHECK_CLOSE(updates[0].palette[0](3, 1), 1.0f, 0.001f);
	// The child inherits the root translation through the transform hierarchy.
	BOOST_CHECK_CLOSE(updates[0].palette[1](3, 1), 1.0f, 0.001f);
	BOOST_CHECK_CLOSE(updates[0].palette[1](3, 2), 1.0f, 0.001f);

	// No transform change means no palette rebuild.
	BOOST_CHECK(scene.skeletons().update(scene.transforms()).empty());

	// Moving an ancestor updates the descendant's joint matrix.
	scene.transforms().setLocal(root, eos::math::translationMatrix({0.0f, 2.0f, 0.0f}));
	updates = scene.skeletons().update(scene.transforms());
	BOOST_REQUIRE_EQUAL(updates.size(), 1u);
	BOOST_CHECK_CLOSE(updates[0].palette[0](3, 1), 2.0f, 0.001f);
	BOOST_CHECK_CLOSE(updates[0].palette[1](3, 1), 2.0f, 0.001f);
	BOOST_CHECK_CLOSE(updates[0].palette[1](3, 2), 1.0f, 0.001f);

	scene.skeletons().remove(owner);
	BOOST_CHECK_EQUAL(scene.skeletons().size(), 0u);
}

BOOST_AUTO_TEST_CASE(palettes_use_world_times_inverse_bind_for_rotated_joints) {
	eos::render::Scene scene;
	const eos::render::Entity first = scene.create();
	const eos::render::Entity second = scene.create();
	const eos::math::Mat4f firstWorld = eos::math::translationMatrix({1.0f, 2.0f, 3.0f}) *
										eos::math::rotationMatrix(eos::math::fromAxisAngle({0.0f, 1.0f, 0.0f}, 0.7f));
	const eos::math::Mat4f secondWorld = eos::math::translationMatrix({-0.5f, 1.0f, 0.25f}) *
										 eos::math::rotationMatrix(eos::math::fromAxisAngle({1.0f, 0.0f, 0.0f}, -0.4f));
	scene.transforms().setLocal(first, firstWorld);
	scene.transforms().setLocal(second, secondWorld);
	const std::array<eos::render::SkinJoint, 2> joints = {{
		{first, eos::math::inverse(firstWorld)},
		{second, eos::math::inverse(secondWorld)},
	}};
	const eos::render::Entity owner = scene.create();
	scene.skeletons().add(owner, eos::render::SkinHandle{1, 1}, joints);
	auto updates = scene.skeletons().update(scene.transforms());
	BOOST_REQUIRE_EQUAL(updates.size(), 1u);
	for (const eos::math::Mat4f& palette : updates[0].palette) {
		for (size_t index = 0; index < 16; ++index)
			BOOST_CHECK_CLOSE(
				palette.data[index] + 1.0e-5f * (index + 1),
				eos::math::Mat4f::identity().data[index] + 1.0e-5f * (index + 1),
				0.05f);
	}
}

BOOST_AUTO_TEST_CASE(skeleton_removal_is_scoped_to_its_owner) {
	eos::render::Scene scene;
	const eos::render::Entity joint = scene.create();
	const std::array<eos::render::SkinJoint, 1> joints = {{
		{joint, eos::math::Mat4f::identity()},
	}};
	const eos::render::Entity first = scene.create();
	const eos::render::Entity second = scene.create();
	scene.skeletons().add(first, eos::render::SkinHandle{1, 1}, joints);
	scene.skeletons().add(second, eos::render::SkinHandle{2, 1}, joints);
	BOOST_CHECK_EQUAL(scene.skeletons().size(), 2u);

	scene.destroy(first);
	BOOST_CHECK_EQUAL(scene.skeletons().size(), 1u);
	BOOST_CHECK_EQUAL(scene.skeletons().update(scene.transforms()).size(), 1u);

	scene.clear();
	BOOST_CHECK_EQUAL(scene.skeletons().size(), 0u);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
