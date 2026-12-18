#include <boost/test/unit_test.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "eos/core/math.h"
#include "eos/render/sparse_morph.h"

namespace {

BOOST_AUTO_TEST_SUITE(deform_suite)

BOOST_AUTO_TEST_CASE(half_round_trip_stays_within_precision) {
	BOOST_CHECK_EQUAL(eos::render::floatToHalf(0.0f), 0u);
	BOOST_CHECK_EQUAL(eos::render::floatToHalf(0.5f), 0x3800u);
	BOOST_CHECK_CLOSE(eos::render::halfToFloat(eos::render::floatToHalf(1.0f)), 1.0f, 0.001f);
	BOOST_CHECK_CLOSE(eos::render::halfToFloat(eos::render::floatToHalf(-2.0f)), -2.0f, 0.001f);
	constexpr std::array<float, 6> values{0.0002f, 0.1f, -0.35f, 1.2345f, 17.75f, -42.5f};
	for (const float value : values) {
		const float roundTrip = eos::render::halfToFloat(eos::render::floatToHalf(value));
		const float tolerance = std::max(std::abs(value) * 0.001f, 0.0001f);
		BOOST_CHECK_SMALL(std::abs(roundTrip - value), tolerance);
	}
}

BOOST_AUTO_TEST_CASE(sparse_runs_cover_exact_nonzero_deltas) {
	std::vector<eos::math::Vec3f> positions(5);
	positions[1] = {0.5f, 0.0f, 0.0f};
	positions[3] = {0.0f, 0.001f, -0.25f};
	std::vector<eos::math::Vec3f> normals(5);
	normals[4] = {0.0f, 0.0f, 0.1f};
	std::vector<eos::math::Vec3f> tangents(5);
	tangents[2] = {0.0f, 0.0f, 0.0f};
	auto built = eos::render::buildSparseMorphTarget(positions, normals, tangents);
	BOOST_REQUIRE(built);
	BOOST_REQUIRE_EQUAL(built->size(), 3u);
	BOOST_CHECK_EQUAL((*built)[0].vertex, 1u);
	BOOST_CHECK_EQUAL((*built)[1].vertex, 3u);
	BOOST_CHECK_EQUAL((*built)[2].vertex, 4u);

	const auto unpack = [](uint32_t xy, uint32_t z) {
		return eos::math::Vec3f{
			eos::render::halfToFloat(static_cast<uint16_t>(xy & 0xFFFFu)),
			eos::render::halfToFloat(static_cast<uint16_t>(xy >> 16)),
			eos::render::halfToFloat(static_cast<uint16_t>(z & 0xFFFFu))};
	};
	const eos::math::Vec3f first = unpack((*built)[0].positionXY, (*built)[0].positionZ);
	BOOST_CHECK_SMALL(std::abs(first.x - 0.5f), 0.001f);
	BOOST_CHECK_SMALL(std::abs(first.y), 0.001f);
	BOOST_CHECK_SMALL(std::abs(first.z), 0.001f);
	const eos::math::Vec3f fourth = unpack((*built)[2].normalXY, (*built)[2].normalZ);
	BOOST_CHECK_SMALL(std::abs(fourth.z - 0.1f), 0.001f);
}

BOOST_AUTO_TEST_CASE(active_target_list_with_all_zero_weights_dispatches_nothing) {
	const std::array<float, 4> zeroWeights{0.0f, 0.0f, 0.0f, 0.0f};
	const auto active = eos::render::buildActiveMorphTargets(zeroWeights, 7);
	BOOST_CHECK(active.empty());
	BOOST_CHECK_EQUAL(eos::render::morphDispatchWorkgroups(active.size(), 128u), 0u);

	const std::array<float, 3> weights{0.0f, 0.5f, -1.0f};
	const auto mixed = eos::render::buildActiveMorphTargets(weights, 7);
	BOOST_REQUIRE_EQUAL(mixed.size(), 2u);
	BOOST_CHECK_EQUAL(mixed[0].runIndex, 8u);
	BOOST_CHECK_CLOSE(mixed[0].weight, 0.5f, 0.001f);
	BOOST_CHECK_EQUAL(mixed[1].runIndex, 9u);
	BOOST_CHECK_CLOSE(mixed[1].weight, -1.0f, 0.001f);
	BOOST_CHECK_GT(eos::render::morphDispatchWorkgroups(mixed.size(), 128u), 0u);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
