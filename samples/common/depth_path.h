#pragma once

#include <cstdio>

#include "eos/gpu/context.h"
#include "eos/render/renderer.h"

namespace eos::samples {

// Native headless runners use the same capability-derived depth selection as the
// renderer. Fail if the renderer stopped honouring it, and in particular if a
// device that advertises the 32-bit feature no longer takes that path.
[[nodiscard]] inline bool verifyDepthPath(const eos::gpu::Context& context, const eos::render::Renderer& renderer) {
	const eos::gpu::Capabilities& capabilities = context.capabilities();
	const wgpu::TextureFormat expected = eos::render::Renderer::selectForwardDepthStencil(capabilities);
	if (renderer.depthStencilFormat() != expected) {
		std::fprintf(
			stderr,
			"depth-stencil mismatch: selected=%u expected=%u\n",
			static_cast<unsigned>(renderer.depthStencilFormat()),
			static_cast<unsigned>(expected));
		return false;
	}
	if (capabilities.depth32FloatStencil8 && expected == wgpu::TextureFormat::Depth32FloatStencil8 &&
		!renderer.uses32BitDepth()) {
		std::fprintf(stderr, "depth-stencil expected the 32-bit float path\n");
		return false;
	}
	return true;
}

} // namespace eos::samples
