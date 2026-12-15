#include <boost/test/unit_test.hpp>

#include "eos/core/math.h"

namespace {

using namespace eos::math;

BOOST_AUTO_TEST_SUITE(math_suite)

BOOST_AUTO_TEST_CASE(vec_operations) {
	const Vec3f a{1.0f, 2.0f, 3.0f};
	const Vec3f b{4.0f, 5.0f, 6.0f};
	BOOST_CHECK_EQUAL(dot(a, b), 32.0f);
	BOOST_CHECK(nearlyEqual(cross(Vec3f{1.0f, 0.0f, 0.0f}, Vec3f{0.0f, 1.0f, 0.0f}), Vec3f{0.0f, 0.0f, 1.0f}, 1e-6f));
	BOOST_CHECK(nearlyEqual(normalize(Vec3f{3.0f, 0.0f, 0.0f}), Vec3f{1.0f, 0.0f, 0.0f}, 1e-6f));
	BOOST_CHECK(nearlyEqual(Vec4f{1.0f, 2.0f, 3.0f, 4.0f}.xyz(), Vec3f{1.0f, 2.0f, 3.0f}, 1e-6f));
}

BOOST_AUTO_TEST_CASE(matrix_identity_and_multiply) {
	const Mat4f identity = Mat4f::identity();
	const Mat4f translation = translationMatrix({1.0f, 2.0f, 3.0f});
	const Mat4f product = identity * translation;
	BOOST_CHECK(nearlyEqual(transformPointAffine(product, {0.0f, 0.0f, 0.0f}), Vec3f{1.0f, 2.0f, 3.0f}, 1e-6f));
}

BOOST_AUTO_TEST_CASE(matrix_inverse) {
	const Mat4f matrix = compose({1.0f, 2.0f, 3.0f}, fromEuler(0.3f, -0.2f, 0.1f), {2.0f, 3.0f, 4.0f});
	const Mat4f inverseMatrix = inverse(matrix);
	const Mat4f product = matrix * inverseMatrix;
	const Mat4f identity = Mat4f::identity();
	for (size_t column = 0; column < 4; ++column)
		for (size_t row = 0; row < 4; ++row)
			BOOST_CHECK_SMALL(product(column, row) - identity(column, row), 1e-4f);
}

BOOST_AUTO_TEST_CASE(singular_inverse_is_identity) {
	Mat4f singular = Mat4f::identity();
	singular(0, 0) = 0.0f;
	singular(1, 1) = 0.0f;

	const Mat4f result = inverse(singular);
	const Mat4f identity = Mat4f::identity();
	for (size_t column = 0; column < 4; ++column)
		for (size_t row = 0; row < 4; ++row)
			BOOST_CHECK_SMALL(result(column, row) - identity(column, row), 1e-6f);
}

BOOST_AUTO_TEST_CASE(look_at_maps_eye_to_origin) {
	const Mat4f view = lookAt({0.0f, 0.0f, 5.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f});
	BOOST_CHECK(nearlyEqual(transformPointAffine(view, {0.0f, 0.0f, 5.0f}), Vec3f{0.0f, 0.0f, 0.0f}, 1e-5f));
	BOOST_CHECK(nearlyEqual(transformPointAffine(view, {0.0f, 0.0f, 0.0f}), Vec3f{0.0f, 0.0f, -5.0f}, 1e-5f));
}

BOOST_AUTO_TEST_CASE(reverse_z_projection) {
	const float nearPlane = 0.1f;
	const float farPlane = 100.0f;
	const Mat4f projection = perspectiveReverseZFinite(radians(60.0f), 1.0f, nearPlane, farPlane);
	const Vec4f nearPoint = projection * Vec4f{0.0f, 0.0f, -nearPlane, 1.0f};
	const Vec4f farPoint = projection * Vec4f{0.0f, 0.0f, -farPlane, 1.0f};
	BOOST_CHECK_CLOSE(nearPoint.z / nearPoint.w, 1.0f, 1e-4);
	BOOST_CHECK_SMALL(farPoint.z / farPoint.w, 1e-4f);

	const Mat4f infinite = perspectiveReverseZ(radians(60.0f), 1.0f, nearPlane);
	const Vec4f nearInfinite = infinite * Vec4f{0.0f, 0.0f, -nearPlane, 1.0f};
	const Vec4f distant = infinite * Vec4f{0.0f, 0.0f, -1.0e6f, 1.0f};
	BOOST_CHECK_CLOSE(nearInfinite.z / nearInfinite.w, 1.0f, 1e-4);
	BOOST_CHECK_SMALL(distant.z / distant.w, 1e-4f);
}

BOOST_AUTO_TEST_CASE(quaternion_rotation) {
	const Quat rotation = fromAxisAngle({0.0f, 0.0f, 1.0f}, radians(90.0f));
	BOOST_CHECK(nearlyEqual(rotate(rotation, {1.0f, 0.0f, 0.0f}), Vec3f{0.0f, 1.0f, 0.0f}, 1e-6f));
}

BOOST_AUTO_TEST_CASE(transform_compose) {
	const Transform transform{{1.0f, 2.0f, 3.0f}, fromEuler(0.0f, 0.0f, 0.0f), {2.0f, 2.0f, 2.0f}};
	BOOST_CHECK(
		nearlyEqual(transformPointAffine(transform.matrix(), {1.0f, 0.0f, 0.0f}), Vec3f{3.0f, 2.0f, 3.0f}, 1e-6f));
}

BOOST_AUTO_TEST_CASE(frustum_culling) {
	const Mat4f view = lookAt({0.0f, 0.0f, 5.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f});
	const Mat4f projection = perspectiveReverseZ(radians(60.0f), 1.0f, 0.1f);
	const Frustum frustum = Frustum::fromViewProj(projection * view);
	BOOST_CHECK(frustum.intersects({{-1.0f, -1.0f, -1.0f}, {1.0f, 1.0f, 1.0f}}));
	BOOST_CHECK(!frustum.intersects({{-1.0f, -1.0f, 20.0f}, {1.0f, 1.0f, 22.0f}}));
}

BOOST_AUTO_TEST_CASE(decompose_trs_round_trip) {
	const Vec3f translation{1.0f, -2.0f, 3.5f};
	const Quat rotation = fromEuler(0.45f, -0.3f, 0.8f);
	const Vec3f scale{2.0f, 3.0f, 0.5f};
	const Transform decomposed = decomposeTrs(compose(translation, rotation, scale));
	BOOST_CHECK(nearlyEqual(decomposed.translation, translation, 1e-5f));
	BOOST_CHECK(nearlyEqual(decomposed.scale, scale, 1e-5f));
	BOOST_CHECK(nearlyEqual(rotate(decomposed.rotation, {1.0f, 0.0f, 0.0f}), rotate(rotation, {1.0f, 0.0f, 0.0f}), 1e-5f));

	const Transform reflected = decomposeTrs(compose({0.0f, 0.0f, 0.0f}, rotation, {-2.0f, 3.0f, 0.5f}));
	BOOST_CHECK(nearlyEqual(reflected.scale, {-2.0f, 3.0f, 0.5f}, 1e-3f));
	const Mat4f rebuilt = compose(reflected.translation, reflected.rotation, reflected.scale);
	const Mat4f original = compose({0.0f, 0.0f, 0.0f}, rotation, {-2.0f, 3.0f, 0.5f});
	for (size_t column = 0; column < 4; ++column)
		for (size_t row = 0; row < 4; ++row)
			BOOST_CHECK_SMALL(rebuilt(column, row) - original(column, row), 1e-4f);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
