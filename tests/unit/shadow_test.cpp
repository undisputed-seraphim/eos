#include <boost/test/unit_test.hpp>

#include <cmath>

#include "eos/render/frame_data.h"
#include "eos/render/shadow.h"

namespace {

using eos::render::kShadowCascadeCount;
using eos::world::Camera;
using eos::world::DirectionalLight;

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

BOOST_AUTO_TEST_CASE(cascades_use_caster_bounds) {
	Camera camera;
	camera.position = {0.0f, 0.0f, 10.0f};
	camera.target = {0.0f, 0.0f, 0.0f};
	camera.fovYRadians = eos::math::radians(45.0f);
	camera.nearPlane = 0.1f;
	camera.shadowDistance = 50.0f;

	DirectionalLight light;
	light.direction = {0.4f, 0.8f, 0.5f};
	const eos::math::Vec3f lightToward = eos::math::normalize(light.direction);

	const eos::render::ShadowCascades without = eos::render::computeShadowCascades(camera, light, 1.0f, 4, 1024);
	const eos::render::ShadowCascade& cascade = without.cascades[0];
	const eos::math::Vec3f casterCenter = cascade.center + lightToward * (cascade.radius + 10.0f);
	const eos::math::AABB caster{
		casterCenter - eos::math::Vec3f{0.5f, 0.5f, 0.5f},
		casterCenter + eos::math::Vec3f{0.5f, 0.5f, 0.5f},
	};

	const eos::render::ShadowCascades withBounds =
		eos::render::computeShadowCascades(camera, light, 1.0f, 4, 1024, std::span<const eos::math::AABB>(&caster, 1));
	const eos::math::Vec3f ndc = eos::math::transformPoint(withBounds.cascades[0].lightViewProjection, casterCenter);
	BOOST_CHECK(ndc.z >= 0.0f && ndc.z <= 1.0f);
	BOOST_CHECK(withBounds.cascades[0].depthScale < without.cascades[0].depthScale);
}

BOOST_AUTO_TEST_CASE(caster_bounds_outside_cascade_xy_do_not_extend_range) {
	Camera camera;
	camera.position = {0.0f, 0.0f, 10.0f};
	camera.target = {0.0f, 0.0f, 0.0f};
	camera.fovYRadians = eos::math::radians(45.0f);
	camera.nearPlane = 0.1f;
	camera.shadowDistance = 50.0f;

	DirectionalLight light;
	light.direction = {0.4f, 0.8f, 0.5f};
	const eos::math::Vec3f lightForward = eos::math::normalize(-light.direction);
	const eos::math::Vec3f up =
		std::abs(lightForward.y) > 0.99f ? eos::math::Vec3f{0.0f, 0.0f, 1.0f} : eos::math::Vec3f{0.0f, 1.0f, 0.0f};
	const eos::math::Vec3f lightSide = eos::math::normalize(eos::math::cross(lightForward, up));

	const eos::render::ShadowCascades without = eos::render::computeShadowCascades(camera, light, 1.0f, 4, 1024);
	const eos::render::ShadowCascade& cascade = without.cascades[0];
	const eos::math::Vec3f casterCenter = cascade.center + lightSide * 100.0f + lightForward * (cascade.radius + 10.0f);
	const eos::math::AABB caster{
		casterCenter - eos::math::Vec3f{0.5f, 0.5f, 0.5f},
		casterCenter + eos::math::Vec3f{0.5f, 0.5f, 0.5f},
	};

	const eos::render::ShadowCascades withBounds =
		eos::render::computeShadowCascades(camera, light, 1.0f, 4, 1024, std::span<const eos::math::AABB>(&caster, 1));
	BOOST_CHECK_CLOSE(withBounds.cascades[0].depthScale, without.cascades[0].depthScale, 1.0e-5f);
}

BOOST_AUTO_TEST_CASE(packed_view_params_fill_every_cascade) {
	eos::world::Scene scene;
	scene.camera.position = {0.0f, 1.0f, 6.0f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	scene.camera.fovYRadians = eos::math::radians(60.0f);
	scene.camera.ev100 = 14.0f;
	scene.camera.shadowDistance = 100.0f;
	scene.lights.keyLight().direction = {0.4f, 0.8f, 0.5f};
	scene.lights.keyLight().illuminance = 100000.0f;
	scene.lights.setAmbientFraction(0.05f);

	const eos::render::ShadowCascades cascades =
		eos::render::computeShadowCascades(scene.camera, scene.lights.keyLight(), 16.0f / 9.0f, 4, 1024);
	const eos::render::ViewParams params = eos::render::packViewParams(
		scene.camera, scene.lights.keyLight(), scene.lights.ambientFraction(), cascades, 1920, 1080);

	BOOST_CHECK_CLOSE(params.shadowParams.x, eos::render::kShadowDepthBiasTexels, 0.001f);
	BOOST_CHECK_CLOSE(params.shadowParams.y, eos::render::kShadowNormalOffsetTexels, 0.001f);
	BOOST_CHECK_EQUAL(params.shadowParams.z, 4.0f);
	BOOST_CHECK_CLOSE(params.shadowParams.w, 1.0f / 1024.0f, 0.001f);
	for (uint32_t index = 0; index < kShadowCascadeCount; ++index) {
		BOOST_CHECK(params.cascadeTexelSize[index] > 0.0f);
		BOOST_CHECK(params.cascadeDepthScale[index] > 0.0f);
		BOOST_CHECK(std::abs(params.shadowMatrices[index](3, 3)) > 0.0f);
		if (index > 0) {
			BOOST_CHECK(params.cascadeSplits[index] > params.cascadeSplits[index - 1]);
			BOOST_CHECK(params.cascadeTexelSize[index] > params.cascadeTexelSize[index - 1]);
		}
	}

	// A partial cascade count repeats the last active split so the shader's
	// cascadeSplits.w far-distance check stays valid.
	const eos::render::ShadowCascades two =
		eos::render::computeShadowCascades(scene.camera, scene.lights.keyLight(), 16.0f / 9.0f, 2, 1024);
	const eos::render::ViewParams partial = eos::render::packViewParams(
		scene.camera, scene.lights.keyLight(), scene.lights.ambientFraction(), two, 1920, 1080);
	BOOST_CHECK_CLOSE(partial.cascadeSplits.w, partial.cascadeSplits.y, 0.001f);
}

BOOST_AUTO_TEST_CASE(receiver_aware_extrusion_culls_casters_missing_the_camera) {
	Camera camera;
	camera.position = {0.0f, 0.0f, 10.0f};
	camera.target = {0.0f, 0.0f, 0.0f};
	camera.fovYRadians = eos::math::radians(45.0f);
	camera.nearPlane = 0.1f;
	camera.shadowDistance = 50.0f;
	const DirectionalLight light{eos::math::Vec3f{0.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, 100000.0f};
	eos::render::ShadowCameraCull cull;
	cull.initialize(camera, light, 1.0f, camera.shadowDistance);
	const auto box = [](const eos::math::Vec3f& center) {
		return eos::math::AABB{
			center - eos::math::Vec3f{0.5f, 0.5f, 0.5f}, center + eos::math::Vec3f{0.5f, 0.5f, 0.5f}};
	};
	BOOST_CHECK(cull.extrusionHits(box({0.0f, 5.0f, 0.0f})));
	BOOST_CHECK(!cull.extrusionHits(box({100.0f, 5.0f, 0.0f})));
	BOOST_CHECK(!cull.extrusionHits(box({0.0f, 5.0f, 12.0f})));
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
