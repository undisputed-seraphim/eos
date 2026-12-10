#pragma once

#include <array>
#include <cmath>
#include <cstddef>

#include "eos/core/math/constants.h"
#include "eos/core/math/quat.h"
#include "eos/core/math/vec.h"

namespace eos::math {

// Column-major matrix: data[column * R + row]. This matches WGSL's mat4x4
// memory layout and the std140/uniform rules used by the material pipeline.
template <class T, size_t C, size_t R>
struct Mat {
	std::array<T, C * R> data{};

	[[nodiscard]] constexpr T& operator()(size_t column, size_t row) noexcept { return data[column * R + row]; }
	[[nodiscard]] constexpr const T& operator()(size_t column, size_t row) const noexcept {
		return data[column * R + row];
	}
	[[nodiscard]] constexpr T& operator[](size_t index) noexcept { return data[index]; }
	[[nodiscard]] constexpr const T& operator[](size_t index) const noexcept { return data[index]; }

	[[nodiscard]] static constexpr Mat identity() noexcept
		requires(C == R)
	{
		Mat result;
		for (size_t i = 0; i < C; ++i)
			result(i, i) = T{1};
		return result;
	}
};

template <class T>
using Mat2 = Mat<T, 2, 2>;
// Tightly packed 3x3 (36 bytes). WGSL mat3x3 occupies 48 bytes (three vec4
// columns), so pad it before uploading to a uniform block.
template <class T>
using Mat3 = Mat<T, 3, 3>;
template <class T>
using Mat4 = Mat<T, 4, 4>;

using Mat2f = Mat2<float>;
using Mat3f = Mat3<float>;
using Mat4f = Mat4<float>;

template <class T, size_t CA, size_t RA, size_t CB>
[[nodiscard]] constexpr Mat<T, CB, RA> operator*(const Mat<T, CA, RA>& a, const Mat<T, CB, CA>& b) noexcept {
	Mat<T, CB, RA> result;
	for (size_t column = 0; column < CB; ++column) {
		for (size_t row = 0; row < RA; ++row) {
			T sum{};
			for (size_t k = 0; k < CA; ++k)
				sum += a(k, row) * b(column, k);
			result(column, row) = sum;
		}
	}
	return result;
}

template <class T, size_t C, size_t R>
[[nodiscard]] constexpr Vec<T, R> operator*(const Mat<T, C, R>& m, const Vec<T, C>& v) noexcept {
	Vec<T, R> result;
	for (size_t row = 0; row < R; ++row) {
		T sum{};
		for (size_t column = 0; column < C; ++column)
			sum += m(column, row) * v[column];
		result[row] = sum;
	}
	return result;
}

template <class T, size_t C, size_t R>
[[nodiscard]] constexpr Mat<T, R, C> transpose(const Mat<T, C, R>& m) noexcept {
	Mat<T, R, C> result;
	for (size_t column = 0; column < C; ++column)
		for (size_t row = 0; row < R; ++row)
			result(row, column) = m(column, row);
	return result;
}

template <class T>
[[nodiscard]] inline Mat<T, 4, 4> inverse(const Mat<T, 4, 4>& m) noexcept {
	// Gauss-Jordan on a row-major augmented copy. Performance is irrelevant for
	// the once-per-frame matrices the renderer inverts.
	T a[4][8] = {};
	for (size_t row = 0; row < 4; ++row) {
		for (size_t column = 0; column < 4; ++column)
			a[row][column] = m(column, row);
		a[row][4 + row] = T{1};
	}

	for (size_t column = 0; column < 4; ++column) {
		size_t pivot = column;
		for (size_t row = column + 1; row < 4; ++row) {
			if (std::abs(a[row][column]) > std::abs(a[pivot][column]))
				pivot = row;
		}
		if (std::abs(a[pivot][column]) <= epsilon)
			return Mat<T, 4, 4>::identity();
		if (pivot != column) {
			for (size_t k = 0; k < 8; ++k)
				std::swap(a[pivot][k], a[column][k]);
		}
		const T invPivot = T{1} / a[column][column];
		for (size_t k = 0; k < 8; ++k)
			a[column][k] *= invPivot;
		for (size_t row = 0; row < 4; ++row) {
			if (row == column)
				continue;
			const T factor = a[row][column];
			if (factor == T{})
				continue;
			for (size_t k = 0; k < 8; ++k)
				a[row][k] -= factor * a[column][k];
		}
	}

	Mat<T, 4, 4> result;
	for (size_t row = 0; row < 4; ++row)
		for (size_t column = 0; column < 4; ++column)
			result(column, row) = a[row][4 + column];
	return result;
}

template <class T>
[[nodiscard]] inline Mat<T, 3, 3> inverse(const Mat<T, 3, 3>& m) noexcept {
	T a[3][6] = {};
	for (size_t row = 0; row < 3; ++row) {
		for (size_t column = 0; column < 3; ++column)
			a[row][column] = m(column, row);
		a[row][3 + row] = T{1};
	}

	for (size_t column = 0; column < 3; ++column) {
		size_t pivot = column;
		for (size_t row = column + 1; row < 3; ++row) {
			if (std::abs(a[row][column]) > std::abs(a[pivot][column]))
				pivot = row;
		}
		if (std::abs(a[pivot][column]) <= epsilon)
			return Mat<T, 3, 3>::identity();
		if (pivot != column) {
			for (size_t k = 0; k < 6; ++k)
				std::swap(a[pivot][k], a[column][k]);
		}
		const T invPivot = T{1} / a[column][column];
		for (size_t k = 0; k < 6; ++k)
			a[column][k] *= invPivot;
		for (size_t row = 0; row < 3; ++row) {
			if (row == column)
				continue;
			const T factor = a[row][column];
			if (factor == T{})
				continue;
			for (size_t k = 0; k < 6; ++k)
				a[row][k] -= factor * a[column][k];
		}
	}

	Mat<T, 3, 3> result;
	for (size_t row = 0; row < 3; ++row)
		for (size_t column = 0; column < 3; ++column)
			result(column, row) = a[row][3 + column];
	return result;
}

[[nodiscard]] constexpr Mat4f translationMatrix(const Vec3f& translation) noexcept {
	Mat4f result = Mat4f::identity();
	result(3, 0) = translation.x;
	result(3, 1) = translation.y;
	result(3, 2) = translation.z;
	return result;
}

[[nodiscard]] constexpr Mat4f scaleMatrix(const Vec3f& scale) noexcept {
	Mat4f result = Mat4f::identity();
	result(0, 0) = scale.x;
	result(1, 1) = scale.y;
	result(2, 2) = scale.z;
	return result;
}

[[nodiscard]] inline Mat4f rotationMatrix(const Quat& q) noexcept {
	const float x = q.x;
	const float y = q.y;
	const float z = q.z;
	const float w = q.w;
	const float xx = x * x, yy = y * y, zz = z * z;
	const float xy = x * y, xz = x * z, yz = y * z;
	const float wx = w * x, wy = w * y, wz = w * z;

	Mat4f result = Mat4f::identity();
	result(0, 0) = 1.0f - 2.0f * (yy + zz);
	result(0, 1) = 2.0f * (xy + wz);
	result(0, 2) = 2.0f * (xz - wy);
	result(1, 0) = 2.0f * (xy - wz);
	result(1, 1) = 1.0f - 2.0f * (xx + zz);
	result(1, 2) = 2.0f * (yz + wx);
	result(2, 0) = 2.0f * (xz + wy);
	result(2, 1) = 2.0f * (yz - wx);
	result(2, 2) = 1.0f - 2.0f * (xx + yy);
	return result;
}

[[nodiscard]] inline Mat4f compose(const Vec3f& translation, const Quat& rotation, const Vec3f& scale) noexcept {
	return translationMatrix(translation) * rotationMatrix(rotation) * scaleMatrix(scale);
}

// Right-handed look-at, camera looks down -Z.
[[nodiscard]] inline Mat4f lookAt(const Vec3f& eye, const Vec3f& target, const Vec3f& up) noexcept {
	const Vec3f forward = normalize(target - eye);
	const Vec3f side = normalize(cross(forward, up));
	const Vec3f trueUp = cross(side, forward);

	Mat4f result = Mat4f::identity();
	result(0, 0) = side.x;
	result(0, 1) = trueUp.x;
	result(0, 2) = -forward.x;
	result(1, 0) = side.y;
	result(1, 1) = trueUp.y;
	result(1, 2) = -forward.y;
	result(2, 0) = side.z;
	result(2, 1) = trueUp.z;
	result(2, 2) = -forward.z;
	result(3, 0) = -dot(side, eye);
	result(3, 1) = -dot(trueUp, eye);
	result(3, 2) = dot(forward, eye);
	return result;
}

// WebGPU NDC: y up, z in [0,1]. Reverse-Z, infinite far plane: near -> 1,
// infinity -> 0. Pair with CompareFunction::Greater and a depth clear of 0.
[[nodiscard]] inline Mat4f perspectiveReverseZ(float fovYRadians, float aspect, float nearPlane) noexcept {
	Mat4f result;
	const float f = 1.0f / std::tan(fovYRadians * 0.5f);
	result(0, 0) = f / aspect;
	result(1, 1) = f;
	result(2, 3) = -1.0f;
	result(3, 2) = nearPlane;
	return result;
}

[[nodiscard]] inline Mat4f
perspectiveReverseZFinite(float fovYRadians, float aspect, float nearPlane, float farPlane) noexcept {
	Mat4f result;
	const float f = 1.0f / std::tan(fovYRadians * 0.5f);
	result(0, 0) = f / aspect;
	result(1, 1) = f;
	result(2, 2) = nearPlane / (farPlane - nearPlane);
	result(2, 3) = -1.0f;
	result(3, 2) = nearPlane * farPlane / (farPlane - nearPlane);
	return result;
}

[[nodiscard]] inline Mat4f
orthographicReverseZ(float left, float right, float bottom, float top, float nearPlane, float farPlane) noexcept {
	Mat4f result = Mat4f::identity();
	result(0, 0) = 2.0f / (right - left);
	result(3, 0) = -(right + left) / (right - left);
	result(1, 1) = 2.0f / (top - bottom);
	result(3, 1) = -(top + bottom) / (top - bottom);
	result(2, 2) = 1.0f / (farPlane - nearPlane);
	result(3, 2) = farPlane / (farPlane - nearPlane);
	return result;
}

[[nodiscard]] inline Vec3f transformPointAffine(const Mat4f& m, const Vec3f& point) noexcept {
	const Vec4f result = m * Vec4f{point, 1.0f};
	return result.xyz();
}

[[nodiscard]] inline Vec3f transformPoint(const Mat4f& m, const Vec3f& point) noexcept {
	const Vec4f result = m * Vec4f{point, 1.0f};
	if (result.w == 0.0f)
		return result.xyz();
	const float inv = 1.0f / result.w;
	return {result.x * inv, result.y * inv, result.z * inv};
}

[[nodiscard]] inline Vec3f transformVector(const Mat4f& m, const Vec3f& vector) noexcept {
	return (m * Vec4f{vector, 0.0f}).xyz();
}

[[nodiscard]] inline Mat3f upperLeft3(const Mat4f& m) noexcept {
	Mat3f result;
	for (size_t column = 0; column < 3; ++column)
		for (size_t row = 0; row < 3; ++row)
			result(column, row) = m(column, row);
	return result;
}

[[nodiscard]] inline Mat3f normalMatrix(const Mat4f& m) noexcept { return transpose(inverse(upperLeft3(m))); }

[[nodiscard]] inline Mat4f normalMatrix4(const Mat4f& m) noexcept {
	const Mat3f normal = normalMatrix(m);
	Mat4f result = Mat4f::identity();
	for (size_t column = 0; column < 3; ++column)
		for (size_t row = 0; row < 3; ++row)
			result(column, row) = normal(column, row);
	return result;
}

static_assert(sizeof(Mat3<float>) == 36); // tightly packed; pad for WGSL mat3x3
static_assert(sizeof(Mat4<float>) == 64);

} // namespace eos::math
