#include <boost/test/unit_test.hpp>

#include "eos/material/package.h"
#include "eos/render/pipeline_key.h"

namespace {

using eos::material::BlendMode;
using eos::render::PipelineState;
using eos::render::pipelineStateKey;

[[nodiscard]] PipelineState state(
	wgpu::CullMode cull = wgpu::CullMode::Back,
	bool depthTest = true,
	bool depthWrite = true,
	BlendMode blend = BlendMode::Opaque,
	bool stencil = false) {
	return PipelineState{cull, depthTest, depthWrite, blend, stencil};
}

BOOST_AUTO_TEST_SUITE(pipeline_key_suite)

BOOST_AUTO_TEST_CASE(cull_modes_are_distinct) {
	const uint64_t back = pipelineStateKey(state(wgpu::CullMode::Back));
	const uint64_t front = pipelineStateKey(state(wgpu::CullMode::Front));
	const uint64_t none = pipelineStateKey(state(wgpu::CullMode::None));
	BOOST_CHECK_NE(back, front);
	BOOST_CHECK_NE(back, none);
	BOOST_CHECK_NE(front, none);

	// The old implementation collapsed these because the depth flags and the
	// cull index shared bits. Transparent state (write off) exposed the same
	// problem for Back versus None.
	const uint64_t backNoWrite = pipelineStateKey(state(wgpu::CullMode::Back, true, false));
	const uint64_t noneNoWrite = pipelineStateKey(state(wgpu::CullMode::None, true, false));
	BOOST_CHECK_NE(backNoWrite, noneNoWrite);
}

BOOST_AUTO_TEST_CASE(depth_and_blend_are_distinct) {
	const uint64_t base = pipelineStateKey(state());
	BOOST_CHECK_NE(base, pipelineStateKey(state(wgpu::CullMode::Back, false, true)));
	BOOST_CHECK_NE(base, pipelineStateKey(state(wgpu::CullMode::Back, true, false)));
	BOOST_CHECK_NE(base, pipelineStateKey(state(wgpu::CullMode::Back, true, true, BlendMode::Alpha)));
	BOOST_CHECK_NE(
		pipelineStateKey(state(wgpu::CullMode::Back, true, true, BlendMode::Alpha)),
		pipelineStateKey(state(wgpu::CullMode::Back, true, true, BlendMode::Additive)));
	BOOST_CHECK_NE(base, pipelineStateKey(state(wgpu::CullMode::Back, true, true, BlendMode::Opaque, true)));
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
