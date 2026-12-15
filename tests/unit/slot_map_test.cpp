#include <boost/test/unit_test.hpp>

#include "eos/core/slot_map.h"

namespace {

BOOST_AUTO_TEST_SUITE(slot_map_suite)

BOOST_AUTO_TEST_CASE(slot_map_generations) {
	eos::SlotMap<int, eos::EntityTag> slots;
	const auto first = slots.emplace(10);
	const auto second = slots.emplace(20);
	BOOST_CHECK(slots.valid(first));
	BOOST_CHECK(slots.valid(second));
	BOOST_REQUIRE(slots.get(first) != nullptr);
	BOOST_CHECK_EQUAL(*slots.get(first), 10);
	BOOST_CHECK_EQUAL(slots.size(), 2u);

	BOOST_CHECK(slots.destroy(first));
	BOOST_CHECK(!slots.valid(first));
	BOOST_CHECK(slots.get(first) == nullptr);

	const auto reused = slots.emplace(30);
	BOOST_CHECK_EQUAL(reused.index, first.index);
	BOOST_CHECK_NE(reused.generation, first.generation);
	BOOST_CHECK(!slots.valid(first));
	BOOST_CHECK(slots.valid(reused));
	BOOST_REQUIRE(slots.get(reused) != nullptr);
	BOOST_CHECK_EQUAL(*slots.get(reused), 30);
}

BOOST_AUTO_TEST_CASE(slot_map_iteration) {
	eos::SlotMap<int, eos::EntityTag> slots;
	slots.emplace(1);
	slots.emplace(2);
	slots.emplace(3);
	int sum = 0;
	slots.forEach([&](eos::Entity, int value) { sum += value; });
	BOOST_CHECK_EQUAL(sum, 6);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
