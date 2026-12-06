#pragma once

#include <cmath>

namespace eos::math {

inline constexpr float pi = 3.14159265358979323846f;
inline constexpr float twoPi = 2.0f * pi;
inline constexpr float halfPi = 0.5f * pi;
inline constexpr float epsilon = 1.0e-6f;

template <class T>
[[nodiscard]] constexpr T radians(T degrees) noexcept {
	return degrees * (static_cast<T>(pi) / static_cast<T>(180));
}

template <class T>
[[nodiscard]] constexpr T degrees(T radians) noexcept {
	return radians * (static_cast<T>(180) / static_cast<T>(pi));
}

template <class T>
[[nodiscard]] constexpr T clamp(T value, T low, T high) noexcept {
	return value < low ? low : (value > high ? high : value);
}

template <class T>
[[nodiscard]] constexpr T saturate(T value) noexcept {
	return clamp(value, static_cast<T>(0), static_cast<T>(1));
}

template <class T>
[[nodiscard]] constexpr T lerp(T a, T b, T t) noexcept {
	return a + (b - a) * t;
}

[[nodiscard]] inline bool nearlyEqual(float a, float b, float tolerance = epsilon) noexcept {
	return std::abs(a - b) <= tolerance;
}

} // namespace eos::math
