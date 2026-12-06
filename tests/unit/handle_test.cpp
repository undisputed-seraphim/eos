#include <boost/test/unit_test.hpp>

#include "eos/core/handle.h"

namespace {

BOOST_AUTO_TEST_SUITE(handle_suite)

BOOST_AUTO_TEST_CASE(pool_generations) {
	eos::HandlePool<eos::EntityTag, int> pool;
	const auto first = pool.create(10);
	const auto second = pool.create(20);
	BOOST_CHECK(pool.valid(first));
	BOOST_CHECK(pool.valid(second));
	BOOST_REQUIRE(pool.get(first) != nullptr);
	BOOST_CHECK_EQUAL(*pool.get(first), 10);

	pool.destroy(first);
	BOOST_CHECK(!pool.valid(first));

	const auto reused = pool.create(30);
	BOOST_CHECK_EQUAL(reused.index, first.index);
	BOOST_CHECK_NE(reused.generation, first.generation);
	BOOST_CHECK(!pool.valid(first));
	BOOST_CHECK(pool.valid(reused));
	BOOST_REQUIRE(pool.get(reused) != nullptr);
	BOOST_CHECK_EQUAL(*pool.get(reused), 30);
}

BOOST_AUTO_TEST_CASE(pool_iteration) {
	eos::HandlePool<eos::EntityTag, int> pool;
	pool.create(1);
	pool.create(2);
	pool.create(3);
	int sum = 0;
	pool.forEach([&](eos::Entity, int value) { sum += value; });
	BOOST_CHECK_EQUAL(sum, 6);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
