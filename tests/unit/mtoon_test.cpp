#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <cmath>

#include "mtoon_reference.h"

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

BOOST_AUTO_TEST_CASE(shadow_mask_applies_after_width_operator) {
	// A cast shadow must reach the full shade colour at every toony value.
	// This is the case the old ndl*shadow formula missed: shadow=0 returned 0.5
	// for feathered toony and stayed fully lit at toony=1.
	for (const float toony : {0.0f, 0.5f, 0.9f, 1.0f}) {
		BOOST_CHECK_SMALL(eos::render::mtoonShading(0.3f, 0.0f, 0.0f, toony), 1.0e-6f);
		BOOST_CHECK_SMALL(eos::render::mtoonShading(0.8f, 0.0f, 0.0f, toony), 1.0e-6f);
		BOOST_CHECK_SMALL(eos::render::mtoonShading(-0.3f, 0.0f, 0.25f, toony), 1.0e-6f);
	}

	// A fully lit mask keeps the width result.
	BOOST_CHECK_CLOSE(eos::render::mtoonShading(0.3f, 1.0f, 0.0f, 0.5f), 0.8f, 0.001f);
	BOOST_CHECK_CLOSE(eos::render::mtoonShading(0.3f, 1.0f, 0.0f, 1.0f), 1.0f, 0.001f);
}

BOOST_AUTO_TEST_CASE(matches_three_vrm_get_shading) {
	// Port of three-vrm's getShading() with a non-zero-width guard, kept here
	// so the reference is anchored to the spec rather than to the shader.
	const auto threeVrm = [](float dotNL, float shadow, float shift, float toony) {
		float shading = dotNL + shift;
		const float a = -1.0f + toony;
		const float b = 1.0f - toony;
		if (std::abs(b - a) < 1.0e-5f)
			shading = shading >= a ? 1.0f : 0.0f;
		else
			shading = std::clamp((shading - a) / (b - a), 0.0f, 1.0f);
		return shading * shadow;
	};

	for (const float toony : {0.0f, 0.2f, 0.5f, 0.8f}) {
		for (const float shadow : {0.0f, 0.5f, 1.0f}) {
			for (const float shift : {-0.25f, 0.0f, 0.25f}) {
				for (const float ndl : {-0.6f, -0.1f, 0.1f, 0.6f}) {
					BOOST_CHECK_CLOSE(
						eos::render::mtoonShading(ndl, shadow, shift, toony),
						threeVrm(ndl, shadow, shift, toony),
						0.001f);
				}
			}
		}
	}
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

BOOST_AUTO_TEST_CASE(rim_multiply_and_shadowed_lighting_mix) {
	const Vec3f rimColor{1.0f, 0.0f, 0.0f};
	const Vec3f matcap{0.0f, 0.45f, 0.0f};
	const Vec3f multiply{0.5f, 0.5f, 0.5f};
	const Vec3f lit = eos::render::mtoonRim(rimColor, matcap, multiply, 1.0f, Vec3f{1.0f, 1.0f, 1.0f}, 0.0f);
	BOOST_CHECK_CLOSE(lit.x, 0.5f, 0.001f);
	// rimMultiply applies to matcap as well as parametric rim.
	BOOST_CHECK_CLOSE(lit.y, 0.225f, 0.001f);
	// A shadowed surface with rimLightingMix=1 receives no rim light.
	const Vec3f shadowed = eos::render::mtoonRim(rimColor, matcap, multiply, 1.0f, Vec3f{}, 1.0f);
	BOOST_CHECK_SMALL(shadowed.x, 1.0e-6f);
	BOOST_CHECK_SMALL(shadowed.y, 1.0e-6f);
}

BOOST_AUTO_TEST_CASE(linearstep_handles_zero_width) {
	BOOST_CHECK_CLOSE(mtoonLinearStep(0.0f, 0.0f, 0.1f), 1.0f, 0.001f);
	BOOST_CHECK_CLOSE(mtoonLinearStep(0.0f, 0.0f, -0.1f), 0.0f, 0.001f);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
