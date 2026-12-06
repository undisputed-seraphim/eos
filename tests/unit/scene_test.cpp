#include <boost/test/unit_test.hpp>

#include "eos/render/scene.h"

namespace {

BOOST_AUTO_TEST_SUITE(scene_suite)

BOOST_AUTO_TEST_CASE(camera_exposure) {
	eos::render::Camera camera;
	camera.ev100 = 15.0f;
	BOOST_CHECK_CLOSE(camera.exposure(), 1.0f / (1.2f * 32768.0f), 0.01);
}

BOOST_AUTO_TEST_CASE(camera_projects_forward) {
	eos::render::Camera camera;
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
