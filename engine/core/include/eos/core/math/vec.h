#pragma once

#include <cmath>
#include <cstddef>

namespace eos::math {

// Small column-vector math types. Vec3 is 12 bytes; use alignas(16) structs in
// uniform layouts, and the WGSL layout helpers in mat.h for padded blocks.
template <class T, size_t N>
struct Vec;

template <class T>
struct Vec<T, 2> {
	T x{};
	T y{};

	constexpr Vec() = default;
	constexpr Vec(T xValue, T yValue)
		: x(xValue)
		, y(yValue) {}

	[[nodiscard]] constexpr T& operator[](size_t index) noexcept { return index == 0 ? x : y; }
	[[nodiscard]] constexpr const T& operator[](size_t index) const noexcept { return index == 0 ? x : y; }

	[[nodiscard]] constexpr Vec& operator+=(const Vec& other) noexcept {
		x += other.x;
		y += other.y;
		return *this;
	}
	[[nodiscard]] constexpr Vec& operator-=(const Vec& other) noexcept {
		x -= other.x;
		y -= other.y;
		return *this;
	}
	[[nodiscard]] constexpr Vec& operator*=(T scalar) noexcept {
		x *= scalar;
		y *= scalar;
		return *this;
	}
	[[nodiscard]] constexpr Vec& operator/=(T scalar) noexcept {
		x /= scalar;
		y /= scalar;
		return *this;
	}
};

template <class T>
struct Vec<T, 3> {
	T x{};
	T y{};
	T z{};

	constexpr Vec() = default;
	constexpr Vec(T xValue, T yValue, T zValue)
		: x(xValue)
		, y(yValue)
		, z(zValue) {}

	[[nodiscard]] constexpr T& operator[](size_t index) noexcept { return index == 0 ? x : (index == 1 ? y : z); }
	[[nodiscard]] constexpr const T& operator[](size_t index) const noexcept {
		return index == 0 ? x : (index == 1 ? y : z);
	}

	[[nodiscard]] constexpr Vec& operator+=(const Vec& other) noexcept {
		x += other.x;
		y += other.y;
		z += other.z;
		return *this;
	}
	[[nodiscard]] constexpr Vec& operator-=(const Vec& other) noexcept {
		x -= other.x;
		y -= other.y;
		z -= other.z;
		return *this;
	}
	[[nodiscard]] constexpr Vec& operator*=(T scalar) noexcept {
		x *= scalar;
		y *= scalar;
		z *= scalar;
		return *this;
	}
	[[nodiscard]] constexpr Vec& operator/=(T scalar) noexcept {
		x /= scalar;
		y /= scalar;
		z /= scalar;
		return *this;
	}
};

template <class T>
struct Vec<T, 4> {
	T x{};
	T y{};
	T z{};
	T w{};

	constexpr Vec() = default;
	constexpr Vec(T xValue, T yValue, T zValue, T wValue)
		: x(xValue)
		, y(yValue)
		, z(zValue)
		, w(wValue) {}
	constexpr Vec(const Vec<T, 3>& xyz, T wValue)
		: x(xyz.x)
		, y(xyz.y)
		, z(xyz.z)
		, w(wValue) {}

	[[nodiscard]] constexpr T& operator[](size_t index) noexcept {
		return index == 0 ? x : (index == 1 ? y : (index == 2 ? z : w));
	}
	[[nodiscard]] constexpr const T& operator[](size_t index) const noexcept {
		return index == 0 ? x : (index == 1 ? y : (index == 2 ? z : w));
	}

	[[nodiscard]] constexpr Vec<T, 3> xyz() const noexcept { return {x, y, z}; }

	[[nodiscard]] constexpr Vec& operator+=(const Vec& other) noexcept {
		x += other.x;
		y += other.y;
		z += other.z;
		w += other.w;
		return *this;
	}
	[[nodiscard]] constexpr Vec& operator-=(const Vec& other) noexcept {
		x -= other.x;
		y -= other.y;
		z -= other.z;
		w -= other.w;
		return *this;
	}
	[[nodiscard]] constexpr Vec& operator*=(T scalar) noexcept {
		x *= scalar;
		y *= scalar;
		z *= scalar;
		w *= scalar;
		return *this;
	}
	[[nodiscard]] constexpr Vec& operator/=(T scalar) noexcept {
		x /= scalar;
		y /= scalar;
		z /= scalar;
		w /= scalar;
		return *this;
	}
};

template <class T>
using Vec2 = Vec<T, 2>;
template <class T>
using Vec3 = Vec<T, 3>;
template <class T>
using Vec4 = Vec<T, 4>;

using Vec2f = Vec2<float>;
using Vec3f = Vec3<float>;
using Vec4f = Vec4<float>;
using Vec2i = Vec2<int>;
using Vec3i = Vec3<int>;

template <class T, size_t N>
[[nodiscard]] constexpr Vec<T, N> operator+(Vec<T, N> a, const Vec<T, N>& b) noexcept {
	return a += b;
}
template <class T, size_t N>
[[nodiscard]] constexpr Vec<T, N> operator-(Vec<T, N> a, const Vec<T, N>& b) noexcept {
	return a -= b;
}
template <class T, size_t N>
[[nodiscard]] constexpr Vec<T, N> operator-(const Vec<T, N>& v) noexcept {
	Vec<T, N> result;
	for (size_t i = 0; i < N; ++i)
		result[i] = -v[i];
	return result;
}
template <class T, size_t N>
[[nodiscard]] constexpr Vec<T, N> operator*(Vec<T, N> v, T scalar) noexcept {
	return v *= scalar;
}
template <class T, size_t N>
[[nodiscard]] constexpr Vec<T, N> operator*(T scalar, Vec<T, N> v) noexcept {
	return v *= scalar;
}
template <class T, size_t N>
[[nodiscard]] constexpr Vec<T, N> operator/(Vec<T, N> v, T scalar) noexcept {
	return v /= scalar;
}
template <class T, size_t N>
[[nodiscard]] constexpr Vec<T, N> operator*(const Vec<T, N>& a, const Vec<T, N>& b) noexcept {
	Vec<T, N> result;
	for (size_t i = 0; i < N; ++i)
		result[i] = a[i] * b[i];
	return result;
}
template <class T, size_t N>
[[nodiscard]] constexpr Vec<T, N> operator/(const Vec<T, N>& a, const Vec<T, N>& b) noexcept {
	Vec<T, N> result;
	for (size_t i = 0; i < N; ++i)
		result[i] = a[i] / b[i];
	return result;
}
template <class T, size_t N>
[[nodiscard]] constexpr bool operator==(const Vec<T, N>& a, const Vec<T, N>& b) noexcept {
	for (size_t i = 0; i < N; ++i) {
		if (a[i] != b[i])
			return false;
	}
	return true;
}
template <class T, size_t N>
[[nodiscard]] constexpr bool operator!=(const Vec<T, N>& a, const Vec<T, N>& b) noexcept {
	return !(a == b);
}

template <class T, size_t N>
[[nodiscard]] constexpr T dot(const Vec<T, N>& a, const Vec<T, N>& b) noexcept {
	T result = T{};
	for (size_t i = 0; i < N; ++i)
		result += a[i] * b[i];
	return result;
}

template <class T>
[[nodiscard]] constexpr Vec<T, 3> cross(const Vec<T, 3>& a, const Vec<T, 3>& b) noexcept {
	return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

template <class T, size_t N>
[[nodiscard]] constexpr T lengthSquared(const Vec<T, N>& v) noexcept {
	return dot(v, v);
}

template <class T, size_t N>
[[nodiscard]] inline T length(const Vec<T, N>& v) noexcept {
	return std::sqrt(lengthSquared(v));
}

template <class T, size_t N>
[[nodiscard]] inline Vec<T, N> normalize(const Vec<T, N>& v) noexcept {
	const T len = length(v);
	return len > T{} ? v / len : Vec<T, N>{};
}

template <class T, size_t N>
[[nodiscard]] constexpr Vec<T, N> min(const Vec<T, N>& a, const Vec<T, N>& b) noexcept {
	Vec<T, N> result;
	for (size_t i = 0; i < N; ++i)
		result[i] = a[i] < b[i] ? a[i] : b[i];
	return result;
}

template <class T, size_t N>
[[nodiscard]] constexpr Vec<T, N> max(const Vec<T, N>& a, const Vec<T, N>& b) noexcept {
	Vec<T, N> result;
	for (size_t i = 0; i < N; ++i)
		result[i] = a[i] > b[i] ? a[i] : b[i];
	return result;
}

template <class T, size_t N>
[[nodiscard]] constexpr Vec<T, N> abs(const Vec<T, N>& v) noexcept {
	Vec<T, N> result;
	for (size_t i = 0; i < N; ++i)
		result[i] = v[i] < T{} ? -v[i] : v[i];
	return result;
}

template <class T, size_t N>
[[nodiscard]] constexpr Vec<T, N> lerp(const Vec<T, N>& a, const Vec<T, N>& b, T t) noexcept {
	Vec<T, N> result;
	for (size_t i = 0; i < N; ++i)
		result[i] = a[i] + (b[i] - a[i]) * t;
	return result;
}

template <class T, size_t N>
[[nodiscard]] inline bool nearlyEqual(const Vec<T, N>& a, const Vec<T, N>& b, T tolerance) noexcept {
	for (size_t i = 0; i < N; ++i) {
		if (std::abs(a[i] - b[i]) > tolerance)
			return false;
	}
	return true;
}

static_assert(sizeof(Vec2<float>) == 8);
static_assert(sizeof(Vec3<float>) == 12);
static_assert(sizeof(Vec4<float>) == 16);

} // namespace eos::math
