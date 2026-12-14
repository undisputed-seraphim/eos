#include <boost/test/unit_test.hpp>

#include <cstring>
#include <string>
#include <vector>

#include "eos/world/renderable.h"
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

BOOST_AUTO_TEST_CASE(per_pass_masks_keep_specializations_forward_only) {
	using eos::material::Feature;
	using eos::material::featureBit;
	const uint32_t skinning = featureBit(Feature::Skinning);
	const uint32_t alphaMask = featureBit(Feature::AlphaMask);
	const uint32_t shadowReceive = featureBit(Feature::ShadowReceive);

	BOOST_CHECK_EQUAL(eos::render::resolvePassFeatureMask(0, alphaMask, alphaMask), alphaMask);
	BOOST_CHECK_EQUAL(eos::render::resolvePassFeatureMask(0, alphaMask, 0), 0u);
	BOOST_CHECK_EQUAL(eos::render::resolvePassFeatureMask(skinning, alphaMask | shadowReceive, skinning), skinning);
	BOOST_CHECK_EQUAL(
		eos::render::resolvePassFeatureMask(skinning, alphaMask | shadowReceive, skinning | alphaMask | shadowReceive),
		skinning | alphaMask | shadowReceive);
}

BOOST_AUTO_TEST_CASE(joints_and_weights_are_a_pair) {
	BOOST_CHECK(eos::render::validateMeshDeformationAttributes(false, false));
	BOOST_CHECK(eos::render::validateMeshDeformationAttributes(true, true));
	BOOST_CHECK(!eos::render::validateMeshDeformationAttributes(true, false));
	BOOST_CHECK(!eos::render::validateMeshDeformationAttributes(false, true));
}

BOOST_AUTO_TEST_CASE(slot_map_resolves_stale_handles_to_zero) {
	struct Tag {};
	eos::SlotMap<int, Tag> map;
	const auto first = map.emplace(7);
	const auto second = map.emplace(9);
	BOOST_CHECK_EQUAL(map.resolve(first), 1u);
	BOOST_CHECK_EQUAL(map.resolve(second), 2u);
	BOOST_CHECK(map.destroy(first));
	BOOST_CHECK_EQUAL(map.resolve(first), 0u);
	const auto reused = map.emplace(11);
	BOOST_CHECK_EQUAL(reused.index, first.index);
	BOOST_CHECK_NE(reused.generation, first.generation);
	BOOST_CHECK_EQUAL(map.resolve(first), 0u);
	BOOST_CHECK_EQUAL(map.resolve(reused), 1u);
	BOOST_CHECK_EQUAL(*map.get(reused), 11);
	BOOST_CHECK(map.get(first) == nullptr);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
