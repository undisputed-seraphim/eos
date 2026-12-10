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

	const Camera base = camera;
	const float texel = first.cascades[0].texelWorldSize;
	const float texelClip = 2.0f / 1024.0f;

	// A sub-texel move may not change anything, or may cross exactly one texel
	// boundary. It may never slide by a fraction.
	camera.position.x += texel * 0.3f;
	const eos::render::ShadowCascades second = eos::render::computeShadowCascades(camera, light, 1.0f, 4, 1024);
	const float smallDelta =
		std::abs(second.cascades[0].lightViewProjection(3, 0) - first.cascades[0].lightViewProjection(3, 0));
	BOOST_CHECK(smallDelta < 1.0e-6f || std::abs(smallDelta - texelClip) < 1.0e-6f);

	// A 1.3-texel move lands one or two whole texels away.
	camera.position = base.position;
	camera.position.x += texel * 1.3f;
	const eos::render::ShadowCascades third = eos::render::computeShadowCascades(camera, light, 1.0f, 4, 1024);
	const float largeDelta =
		std::abs(third.cascades[0].lightViewProjection(3, 0) - first.cascades[0].lightViewProjection(3, 0));
	const float texelsMoved = largeDelta / texelClip;
	BOOST_CHECK(std::abs(texelsMoved - std::round(texelsMoved)) < 1.0e-4f);
	BOOST_CHECK(texelsMoved > 0.5f);
}

BOOST_AUTO_TEST_CASE(cascades_include_casters_toward_the_light) {
	Camera camera;
	camera.position = {0.0f, 0.0f, 10.0f};
	camera.target = {0.0f, 0.0f, 0.0f};
	camera.fovYRadians = eos::math::radians(45.0f);
	camera.nearPlane = 0.1f;
	camera.shadowDistance = 50.0f;

	DirectionalLight light;
	light.direction = {0.4f, 0.8f, 0.5f};
	const eos::math::Vec3f lightToward = eos::math::normalize(light.direction);

	const float casterReach = 40.0f;
	const eos::render::ShadowCascades cascades =
		eos::render::computeShadowCascades(camera, light, 1.0f, 4, 1024, casterReach);
	const eos::render::ShadowCascade& cascade = cascades.cascades[0];
	const eos::math::Vec3f caster = cascade.center + lightToward * (cascade.radius + casterReach * 0.5f);
	const eos::math::Vec3f ndc = eos::math::transformPoint(cascade.lightViewProjection, caster);
	BOOST_CHECK(ndc.z >= 0.0f && ndc.z <= 1.0f);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
