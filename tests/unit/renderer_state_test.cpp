#include <boost/test/unit_test.hpp>

#include "eos/render/renderer.h"

namespace {

using eos::gpu::Capabilities;
using eos::material::PassKind;
using eos::render::Renderer;

BOOST_AUTO_TEST_SUITE(renderer_state_suite)

BOOST_AUTO_TEST_CASE(double_sided_keeps_outline_cull) {
	BOOST_CHECK(eos::render::resolvePassCull(true, PassKind::Forward, wgpu::CullMode::Back) == wgpu::CullMode::None);
	BOOST_CHECK(eos::render::resolvePassCull(true, PassKind::Prepass, wgpu::CullMode::Back) == wgpu::CullMode::None);
	BOOST_CHECK(eos::render::resolvePassCull(true, PassKind::Shadow, wgpu::CullMode::Back) == wgpu::CullMode::None);
	// The inverted hull must keep its authored front-face cull.
	BOOST_CHECK(eos::render::resolvePassCull(true, PassKind::Outline, wgpu::CullMode::Front) == wgpu::CullMode::Front);
	BOOST_CHECK(eos::render::resolvePassCull(false, PassKind::Forward, wgpu::CullMode::Back) == wgpu::CullMode::Back);
}

BOOST_AUTO_TEST_CASE(depth_stencil_selection_prefers_32_bit_except_qualcomm) {
	Capabilities caps;
	caps.depth32FloatStencil8 = true;
	BOOST_CHECK(Renderer::selectForwardDepthStencil(caps) == wgpu::TextureFormat::Depth32FloatStencil8);

	caps.depth32FloatStencil8 = false;
	BOOST_CHECK(Renderer::selectForwardDepthStencil(caps) == wgpu::TextureFormat::Depth24PlusStencil8);

	caps.depth32FloatStencil8 = true;
	caps.backend = wgpu::BackendType::D3D12;
	caps.adapterVendor = "Qualcomm";
	caps.adapterVendorID = 0x4D4F4351;
	BOOST_CHECK(Renderer::selectForwardDepthStencil(caps) == wgpu::TextureFormat::Depth24PlusStencil8);

	// Android Vulkan reports the Adreno PCI id but must keep the 32-bit path.
	caps.backend = wgpu::BackendType::Vulkan;
	caps.adapterVendorID = 0x5143;
	BOOST_CHECK(Renderer::selectForwardDepthStencil(caps) == wgpu::TextureFormat::Depth32FloatStencil8);

	// The web backend is not reliable, so the vendor string is authoritative.
	caps.backend = wgpu::BackendType::Undefined;
	caps.adapterVendorID = 0;
	BOOST_CHECK(Renderer::selectForwardDepthStencil(caps) == wgpu::TextureFormat::Depth24PlusStencil8);
	caps.backend = wgpu::BackendType::WebGPU;
	BOOST_CHECK(Renderer::selectForwardDepthStencil(caps) == wgpu::TextureFormat::Depth24PlusStencil8);

	caps.adapterVendor.clear();
	BOOST_CHECK(Renderer::selectForwardDepthStencil(caps) == wgpu::TextureFormat::Depth32FloatStencil8);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
