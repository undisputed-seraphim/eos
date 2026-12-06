#include <boost/test/unit_test.hpp>

#include <atomic>

#include "eos/core/jobs.h"

namespace {

BOOST_AUTO_TEST_SUITE(jobs_suite)

BOOST_AUTO_TEST_CASE(parallel_sum) {
	eos::jobs::System system(2);
	std::atomic<int> sum{0};
	system.parallelFor(1000, 10, [&](size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i)
			sum.fetch_add(static_cast<int>(i), std::memory_order_relaxed);
	});
	BOOST_CHECK_EQUAL(sum.load(), 499500);
}

BOOST_AUTO_TEST_CASE(single_thread_fallback) {
	eos::jobs::System system(0);
	std::atomic<int> sum{0};
	system.parallelFor(100, [&](size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i)
			sum.fetch_add(static_cast<int>(i), std::memory_order_relaxed);
	});
	BOOST_CHECK_EQUAL(sum.load(), 4950);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
