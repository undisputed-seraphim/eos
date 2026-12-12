#pragma once

#include <cstddef>

#include <boost/container/small_vector.hpp>
#include <boost/container/static_vector.hpp>
#include <boost/container_hash/hash.hpp>
#include <boost/describe.hpp>
#include <boost/mp11.hpp>
#include <boost/unordered/unordered_flat_map.hpp>
#include <boost/unordered/unordered_flat_set.hpp>

namespace eos {

template <class Key, class Value>
using FlatMap = boost::unordered_flat_map<Key, Value>;

template <class Key>
using FlatSet = boost::unordered_flat_set<Key>;

template <class T, size_t N>
using SmallVector = boost::container::small_vector<T, N>;

template <class T, size_t N>
using StaticVector = boost::container::static_vector<T, N>;

inline void hashCombine(size_t& seed, size_t value) noexcept { boost::hash_combine(seed, value); }

// Hashes a Boost.Describe-described value member by member. Using the member
// list instead of raw bytes keeps the hash in lock-step with the struct fields
// and avoids padding drift.
template <class T>
[[nodiscard]] size_t hashDescribe(const T& value) noexcept {
	size_t seed = 0;
	boost::mp11::mp_for_each<boost::describe::describe_members<T, boost::describe::mod_any_access>>(
		[&](auto member) { hashCombine(seed, boost::hash_value(value.*member.pointer)); });
	return seed;
}

} // namespace eos
