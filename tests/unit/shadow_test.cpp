#include <boost/test/unit_test.hpp>

#include <cmath>

#include "eos/render/shadow.h"

namespace {

using eos::render::Camera;
using eos::render::DirectionalLight;
using eos::render::kShadowCascadeCount;

BOOST_AUTO_TEST_SUITE(shadow_suite)

BOOST_AUTO_TEST_CASE(cascade_splits_are_monotonic) {
	const auto splits = eos::render::cascadeSplitDistances(0.1f, 50.0f, 4);
	for (uint32_t index = 1; index < kShadowCascadeCount; ++index)
		BOOST_CHECK(splits[index] > splits[index - 1]);
	BOOST_CHECK_CLOSE(splits[3], 50.0f, 0.001f);
}

BOOST_AUTO_TEST_CASE(cascades_are_snapped_to_texels) {
	Camera camera;
	camera.position = {0.0f, 0.0f, 10.0f};
	camera.target = {0.0f, 0.0f, 0.0f};
	camera.fovYRadians = eos::math::radians(45.0f);
	camera.nearPlane = 0.1f;
	camera.shadowDistance = 50.0f;

	DirectionalLight light;
	light.direction = {0.4f, 0.8f, 0.5f};

	const eos::render::ShadowCascades first = eos::render::computeShadowCascades(camera, light, 1.0f, 4, 1024);
	BOOST_REQUIRE_EQUAL(first.count, 4u);
	for (uint32_t index = 0; index < first.count; ++index) {
		BOOST_CHECK(first.cascades[index].texelWorldSize > 0.0f);
		BOOST_CHECK(first.cascades[index].radius > 0.0f);
		if (index > 0)
			BOOST_CHECK(first.cascades[index].splitDistance > first.cascades[index - 1].splitDistance);
	}
	BOOST_CHECK_CLOSE(first.cascades[3].splitDistance, camera.shadowDistance, 0.001f);

	// A sub-texel camera translation must not move the light-space x/y grid.
	const float shift = first.cascades[0].texelWorldSize * 0.001f;
	camera.position.x += shift;
	const eos::render::ShadowCascades second = eos::render::computeShadowCascades(camera, light, 1.0f, 4, 1024);
	for (uint32_t cascade = 0; cascade < first.count; ++cascade) {
		for (uint32_t row = 0; row < 2; ++row) {
			for (uint32_t column = 0; column < 4; ++column) {
				BOOST_CHECK_SMALL(
					first.cascades[cascade].lightViewProjection(column, row) -
						second.cascades[cascade].lightViewProjection(column, row),
					1.0e-4f);
			}
		}
	}

	// A larger move changes the projected x/y grid.
	camera.position.x += first.cascades[0].texelWorldSize * 3.0f;
	const eos::render::ShadowCascades third = eos::render::computeShadowCascades(camera, light, 1.0f, 4, 1024);
	BOOST_CHECK(
		std::abs(first.cascades[0].lightViewProjection(3, 0) - third.cascades[0].lightViewProjection(3, 0)) > 1.0e-5f);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
