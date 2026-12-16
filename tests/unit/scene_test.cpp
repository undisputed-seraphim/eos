#include <boost/test/unit_test.hpp>

#include <cmath>
#include <type_traits>

#include "eos/world/scene.h"

namespace {

BOOST_AUTO_TEST_SUITE(scene_suite)

BOOST_AUTO_TEST_CASE(scene_is_pinned_for_instance_references) {
	BOOST_CHECK(!std::is_copy_constructible_v<eos::world::Scene>);
	BOOST_CHECK(!std::is_move_constructible_v<eos::world::Scene>);
	BOOST_CHECK(!std::is_move_assignable_v<eos::world::Scene>);
}

BOOST_AUTO_TEST_CASE(camera_exposure) {
	eos::world::Camera camera;
	camera.ev100 = 15.0f;
	BOOST_CHECK_CLOSE(camera.exposure(), 1.0f / (1.2f * 32768.0f), 0.01);
}

BOOST_AUTO_TEST_CASE(camera_photographic_exposure) {
	eos::world::Camera camera;
	camera.setExposure(2.0f, 1.0f / 125.0f, 100.0f);
	BOOST_CHECK_CLOSE(camera.ev100, std::log2(500.0f), 0.1);

	camera.setExposure(2.0f, 1.0f / 125.0f, 200.0f);
	BOOST_CHECK_CLOSE(camera.ev100, std::log2(250.0f), 0.1);

	// Direct EV assignment remains the override path.
	camera.ev100 = 14.0f;
	BOOST_CHECK_CLOSE(camera.exposure(), 1.0f / (1.2f * std::exp2(14.0f)), 0.01);
}

BOOST_AUTO_TEST_CASE(camera_projects_forward) {
	eos::world::Camera camera;
	camera.position = {0.0f, 0.0f, 5.0f};
	camera.target = {0.0f, 0.0f, 0.0f};
	const eos::math::Mat4f viewProjection = camera.viewProjection(1.0f);
	const eos::math::Vec4f clip = viewProjection * eos::math::Vec4f{0.0f, 0.0f, 0.0f, 1.0f};
	BOOST_CHECK_GT(clip.w, 0.0f);
	BOOST_CHECK(clip.z / clip.w >= 0.0f);
	BOOST_CHECK(clip.z / clip.w <= 1.0f);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
