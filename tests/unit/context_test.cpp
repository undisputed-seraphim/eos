#include <boost/test/unit_test.hpp>

#include "eos/gpu/context.h"

namespace {

BOOST_AUTO_TEST_SUITE(gpu_context_suite)

// Queues an adapter request and resets before the callback can be delivered.
// The shared callback state must outlive the request and degrade to a no-op
// instead of touching a destroyed/reset Context.
BOOST_AUTO_TEST_CASE(reset_before_wait_is_safe) {
	const wgpu::Instance instance = eos::gpu::Context::createInstance("context lifetime test");
	eos::gpu::Context context;
	context.begin(instance);
	context.reset();

	BOOST_CHECK(context.state() == eos::gpu::ContextState::Idle);
	BOOST_CHECK(!context.error());
	BOOST_CHECK_EQUAL(context.errorCount(), 0u);

	// Pumping again must not re-enter the retired request.
	context.poll();
	BOOST_CHECK(context.state() == eos::gpu::ContextState::Idle);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
