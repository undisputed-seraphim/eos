#pragma once

#include <cstdint>

#include <webgpu/webgpu_cpp.h>

#include "eos/material/package.h"

namespace eos::render {

// Pipeline state that affects the created pipeline. Keep each field in its own
// bits; the key is used by the async pipeline cache, so aliasing fields would
// silently reuse the wrong pipeline.
struct PipelineState {
	wgpu::CullMode cull = wgpu::CullMode::Back;
	bool depthTest = true;
	bool depthWrite = true;
	eos::material::BlendMode blend = eos::material::BlendMode::Opaque;
	bool stencil = false;
};

[[nodiscard]] constexpr uint64_t pipelineStateKey(const PipelineState& state) noexcept {
	uint64_t cull = 0;
	switch (state.cull) {
	case wgpu::CullMode::Front:
		cull = 1;
		break;
	case wgpu::CullMode::None:
		cull = 2;
		break;
	case wgpu::CullMode::Back:
	case wgpu::CullMode::Undefined:
		break;
	}
	uint64_t key = cull;
	key |= state.depthTest ? 4u : 0u;
	key |= state.depthWrite ? 8u : 0u;
	key |= static_cast<uint64_t>(state.blend) << 4;
	key |= state.stencil ? 64u : 0u;
	return key;
}

} // namespace eos::render
