#include <boost/test/unit_test.hpp>

#include "eos/render/mtoon_reference.h"

namespace {

using eos::math::Vec3f;
using eos::render::mtoonDiffuse;
using eos::render::mtoonLinearStep;
using eos::render::mtoonParametricRim;
using eos::render::mtoonShading;

BOOST_AUTO_TEST_SUITE(mtoon_suite)

BOOST_AUTO_TEST_CASE(shading_uses_signed_ndl_and_width) {
	// toony=1 is a hard terminator at zero.
	BOOST_CHECK_CLOSE(eos::render::mtoonShading(0.1f, 1.0f, 0.0f, 1.0f), 1.0f, 0.001f);
	BOOST_CHECK_CLOSE(eos::render::mtoonShading(-0.1f, 1.0f, 0.0f, 1.0f), 0.0f, 0.001f);

	// shift can move the terminator into the negative half-space.
	BOOST_CHECK_CLOSE(eos::render::mtoonShading(-0.5f, 1.0f, 0.75f, 0.5f), 0.75f, 0.001f);

	// toony=0.5 gives a feathered band from -0.5 to +0.5.
	BOOST_CHECK_CLOSE(eos::render::mtoonShading(0.25f, 1.0f, 0.0f, 0.5f), 0.75f, 0.001f);
}

BOOST_AUTO_TEST_CASE(diffuse_mixes_shade_and_base) {
	const Vec3f shade{0.1f, 0.2f, 0.3f};
	const Vec3f base{0.9f, 0.8f, 0.7f};
	const Vec3f mixed = mtoonDiffuse(shade, base, 0.25f);
	BOOST_CHECK_CLOSE(mixed.x, 0.3f, 0.001f);
	BOOST_CHECK_CLOSE(mixed.y, 0.35f, 0.001f);
	BOOST_CHECK_CLOSE(mixed.z, 0.4f, 0.001f);
}

BOOST_AUTO_TEST_CASE(rim_uses_lift_inside_the_power) {
	BOOST_CHECK_CLOSE(mtoonParametricRim(0.5f, 0.0f, 2.0f), 0.25f, 0.001f);
	BOOST_CHECK_CLOSE(mtoonParametricRim(0.5f, 0.5f, 2.0f), 1.0f, 0.001f);
	BOOST_CHECK_CLOSE(mtoonParametricRim(1.0f, 0.0f, 2.0f), 0.0f, 0.001f);
}

BOOST_AUTO_TEST_CASE(linearstep_handles_zero_width) {
	BOOST_CHECK_CLOSE(mtoonLinearStep(0.0f, 0.0f, 0.1f), 1.0f, 0.001f);
	BOOST_CHECK_CLOSE(mtoonLinearStep(0.0f, 0.0f, -0.1f), 0.0f, 0.001f);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
