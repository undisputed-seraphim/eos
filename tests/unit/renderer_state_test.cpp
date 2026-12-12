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

BOOST_AUTO_TEST_CASE(feature_mask_resolution_keeps_required_bits) {
	using eos::material::Feature;
	using eos::material::featureBit;
	const uint32_t skinning = featureBit(Feature::Skinning);
	const uint32_t morph = featureBit(Feature::Morph);
	const uint32_t alphaMask = featureBit(Feature::AlphaMask);
	const uint32_t shadowReceive = featureBit(Feature::ShadowReceive);

	BOOST_CHECK_EQUAL(eos::render::resolveFeatureMask(skinning, skinning | morph, alphaMask), skinning);
	BOOST_CHECK_EQUAL(eos::render::resolveFeatureMask(skinning | morph, skinning | morph, alphaMask), skinning | morph);
	BOOST_CHECK_EQUAL(
		eos::render::resolveFeatureMask(0, alphaMask | shadowReceive, alphaMask | shadowReceive),
		alphaMask | shadowReceive);
	BOOST_CHECK_EQUAL(eos::render::resolveFeatureMask(skinning, 0, 0), skinning);
	BOOST_CHECK_EQUAL(eos::render::featureMaskLabel(skinning | morph), "skinning | morph");
}

BOOST_AUTO_TEST_CASE(joints_and_weights_are_a_pair) {
	BOOST_CHECK(eos::render::validateMeshDeformationAttributes(false, false));
	BOOST_CHECK(eos::render::validateMeshDeformationAttributes(true, true));
	BOOST_CHECK(!eos::render::validateMeshDeformationAttributes(true, false));
	BOOST_CHECK(!eos::render::validateMeshDeformationAttributes(false, true));
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
