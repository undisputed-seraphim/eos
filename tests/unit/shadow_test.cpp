#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <vector>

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

BOOST_AUTO_TEST_CASE(cascade_slice_matches_brute_force_corner_clip) {
	Camera camera;
	camera.position = {0.0f, 0.0f, 10.0f};
	camera.target = {0.0f, 0.0f, 0.0f};
	camera.fovYRadians = eos::math::radians(45.0f);
	camera.nearPlane = 0.1f;
	camera.shadowDistance = 50.0f;
	const DirectionalLight light{
		eos::math::normalize(eos::math::Vec3f{0.4f, 0.8f, 0.5f}), {1.0f, 1.0f, 1.0f}, 100000.0f};
	const eos::render::ShadowCascades cascades = eos::render::computeShadowCascades(camera, light, 1.0f, 4, 1024);
	uint32_t state = 0xC0FFEEu;
	const auto nextFloat = [&](float minimum, float maximum) {
		state = state * 1664525u + 1013904223u;
		const float unit = static_cast<float>(state >> 8) / static_cast<float>(0x00FFFFFFu);
		return minimum + (maximum - minimum) * unit;
	};
	size_t hits = 0;
	size_t misses = 0;
	for (size_t sample = 0; sample < 512; ++sample) {
		const eos::math::Vec3f center{nextFloat(-30.0f, 30.0f), nextFloat(-30.0f, 30.0f), nextFloat(-40.0f, 20.0f)};
		const eos::math::Vec3f half{nextFloat(0.1f, 4.0f), nextFloat(0.1f, 4.0f), nextFloat(0.1f, 4.0f)};
		const eos::math::AABB bounds{center - half, center + half};
		for (uint32_t cascade = 0; cascade < cascades.count; ++cascade) {
			const eos::math::Mat4f& matrix = cascades.cascades[cascade].lightViewProjection;
			eos::math::Vec3f minimum{1.0e30f, 1.0e30f, 1.0e30f};
			eos::math::Vec3f maximum{-1.0e30f, -1.0e30f, -1.0e30f};
			for (int corner = 0; corner < 8; ++corner) {
				const eos::math::Vec3f point{
					(corner & 1) ? bounds.max.x : bounds.min.x,
					(corner & 2) ? bounds.max.y : bounds.min.y,
					(corner & 4) ? bounds.max.z : bounds.min.z,
				};
				const eos::math::Vec3f clip = eos::math::transformPoint(matrix, point);
				minimum = eos::math::min(minimum, clip);
				maximum = eos::math::max(maximum, clip);
			}
			const bool reference = maximum.x >= -1.0f && minimum.x <= 1.0f && maximum.y >= -1.0f && minimum.y <= 1.0f &&
								   maximum.z >= 0.0f && minimum.z <= 1.0f;
			eos::render::ShadowCascadeSliceTest test;
			test.initialize(cascades.cascades[cascade]);
			BOOST_CHECK_EQUAL(test.intersects(bounds), reference);
			BOOST_CHECK_EQUAL(eos::render::casterIntersectsCascadeSlice(bounds, cascades.cascades[cascade]), reference);
			if (reference)
				++hits;
			else
				++misses;
		}
	}
	BOOST_CHECK(hits > 0);
	BOOST_CHECK(misses > 0);
}

BOOST_AUTO_TEST_CASE(camera_extrusion_fast_path_never_false_negatives) {
	Camera camera;
	camera.position = {0.0f, 2.0f, 10.0f};
	camera.target = {0.0f, 0.0f, 0.0f};
	camera.fovYRadians = eos::math::radians(45.0f);
	camera.nearPlane = 0.1f;
	camera.shadowDistance = 40.0f;
	const DirectionalLight light{
		eos::math::normalize(eos::math::Vec3f{0.35f, 0.8f, 0.55f}), {1.0f, 1.0f, 1.0f}, 100000.0f};
	eos::render::ShadowCameraCull cull;
	cull.initialize(camera, light, 16.0f / 9.0f, camera.shadowDistance);
	BOOST_CHECK_LE(cull.axisCount, 27u);

	uint32_t state = 0xBADC0DEu;
	const auto nextFloat = [&](float minimum, float maximum) {
		state = state * 1103515245u + 12345u;
		const float unit = static_cast<float>((state >> 9) & 0x7FFFFFu) / static_cast<float>(0x7FFFFFu);
		return minimum + (maximum - minimum) * unit;
	};
	const auto slow = [&](const eos::math::AABB& bounds) {
		if (!bounds.valid())
			return false;
		const eos::math::Vec3f center = bounds.center();
		const eos::math::Vec3f half = (bounds.max - bounds.min) * 0.5f;
		const float sideExtent = eos::math::dot(half, cull.absSide);
		const float upExtent = eos::math::dot(half, cull.absUp);
		const float forwardExtent = eos::math::dot(half, cull.absForward);
		const float centerSide = eos::math::dot(center, cull.side);
		const float centerUp = eos::math::dot(center, cull.up);
		const float minForward = eos::math::dot(center, cull.forward) - forwardExtent;
		if (minForward > cull.cameraMaxForward + 1.0e-4f)
			return false;
		const std::array<float, 3> boxMin{{
			centerSide - sideExtent,
			centerUp - upExtent,
			minForward,
		}};
		const std::array<float, 3> boxMax{{
			centerSide + sideExtent,
			centerUp + upExtent,
			std::max(cull.cameraMaxForward, minForward),
		}};
		for (uint32_t index = 0; index < cull.axisCount; ++index) {
			const auto& axis = cull.axes[index];
			float boxMinimum = 0.0f;
			float boxMaximum = 0.0f;
			for (size_t component = 0; component < 3; ++component) {
				const float value = axis.direction[component];
				if (value >= 0.0f) {
					boxMinimum += boxMin[component] * value;
					boxMaximum += boxMax[component] * value;
				} else {
					boxMinimum += boxMax[component] * value;
					boxMaximum += boxMin[component] * value;
				}
			}
			if (axis.cameraMax < boxMinimum - 1.0e-4f || boxMaximum < axis.cameraMin - 1.0e-4f)
				return false;
		}
		return true;
	};
	size_t culled = 0;
	size_t fastAccepted = 0;
	for (size_t sample = 0; sample < 512; ++sample) {
		const eos::math::Vec3f center{nextFloat(-40.0f, 40.0f), nextFloat(-40.0f, 40.0f), nextFloat(-50.0f, 30.0f)};
		const eos::math::Vec3f half{nextFloat(0.1f, 4.0f), nextFloat(0.1f, 4.0f), nextFloat(0.1f, 4.0f)};
		const eos::math::AABB bounds{center - half, center + half};
		const bool fast = cull.extrusionHits(bounds);
		const bool reference = slow(bounds);
		// The camera-frustum quick accept is conservative (the p-vertex test can
		// accept a box grazing a frustum corner), so the correct culling
		// invariant is that the fast path never rejects a caster the exact SAT
		// test accepts; the fast path may conservatively accept extra casters.
		if (reference)
			BOOST_CHECK(fast);
		if (cull.cameraFrustum.intersects(bounds))
			BOOST_CHECK(fast);
		if (fast)
			++fastAccepted;
		else
			++culled;
	}
	BOOST_CHECK(culled > 0);
	BOOST_CHECK(fastAccepted > 0);
}

BOOST_AUTO_TEST_CASE(shadow_culling_ten_thousand_casters_stays_within_budget) {
	Camera camera;
	camera.position = {0.0f, 0.0f, 10.0f};
	camera.target = {0.0f, 0.0f, 0.0f};
	camera.fovYRadians = eos::math::radians(45.0f);
	camera.nearPlane = 0.1f;
	camera.shadowDistance = 50.0f;
	const DirectionalLight light{
		eos::math::normalize(eos::math::Vec3f{0.4f, 0.8f, 0.5f}), {1.0f, 1.0f, 1.0f}, 100000.0f};
	const eos::render::ShadowCascades cascades = eos::render::computeShadowCascades(camera, light, 1.0f, 4, 1024);
	eos::render::ShadowCameraCull cull;
	cull.initialize(camera, light, 1.0f, camera.shadowDistance);
	std::array<eos::render::ShadowCascadeSliceTest, 4> slices{};
	for (uint32_t cascade = 0; cascade < 4; ++cascade)
		slices[cascade].initialize(cascades.cascades[cascade]);
	std::vector<eos::math::AABB> boxes;
	boxes.reserve(10000);
	for (uint32_t index = 0; index < 10000; ++index) {
		const float x = static_cast<float>(index % 20) - 10.0f;
		const float y = static_cast<float>((index / 20) % 20) - 10.0f;
		const eos::math::Vec3f center{x * 1.1f, y * 1.1f, -static_cast<float>(index % 17)};
		boxes.push_back({center - eos::math::Vec3f{0.4f, 0.4f, 0.4f}, center + eos::math::Vec3f{0.4f, 0.4f, 0.4f}});
	}
	size_t selected = 0;
	constexpr int kIterations = 5;
	std::array<double, kIterations> elapsedMs{};
	for (int iteration = 0; iteration < kIterations; ++iteration) {
		const auto start = std::chrono::steady_clock::now();
		for (const eos::math::AABB& bounds : boxes) {
			if (!cull.extrusionHits(bounds))
				continue;
			for (uint32_t cascade = 0; cascade < 4; ++cascade)
				selected += slices[cascade].intersects(bounds) ? 1u : 0u;
		}
		elapsedMs[iteration] =
			std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
	}
	std::sort(elapsedMs.begin(), elapsedMs.end());
	const double medianMs = elapsedMs[kIterations / 2];
	const double nsPerCaster = medianMs * 1.0e6 / static_cast<double>(boxes.size());
	BOOST_CHECK(selected > 0);
#if defined(NDEBUG) && !defined(__EMSCRIPTEN__)
	constexpr double kMaxNsPerCaster = 200.0;
#else
	constexpr double kMaxNsPerCaster = 5000.0;
#endif
	BOOST_CHECK_LT(nsPerCaster, kMaxNsPerCaster);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
