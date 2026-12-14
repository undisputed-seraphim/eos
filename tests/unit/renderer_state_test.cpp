#include <boost/test/unit_test.hpp>

#include <cstring>
#include <string>
#include <vector>

#include "eos/render/renderable.h"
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

BOOST_AUTO_TEST_CASE(stale_edge_group_handles_resolve_to_no_edges) {
	const std::vector<uint32_t> generations = {3, 1, 1};
	const eos::render::EdgeGroupHandle stale{1, 1};
	const eos::render::EdgeGroupHandle live{1, 3};
	const eos::render::EdgeGroupHandle destroyed{2, 2};
	const eos::render::EdgeGroupHandle none{};
	const eos::render::EdgeGroupHandle outOfRange{4, 1};
	BOOST_CHECK_EQUAL(eos::render::edgeGroupIndex(stale, generations), 0u);
	BOOST_CHECK_EQUAL(eos::render::edgeGroupIndex(live, generations), 1u);
	BOOST_CHECK_EQUAL(eos::render::edgeGroupIndex(destroyed, generations), 0u);
	BOOST_CHECK_EQUAL(eos::render::edgeGroupIndex(none, generations), 0u);
	BOOST_CHECK_EQUAL(eos::render::edgeGroupIndex(outOfRange, generations), 0u);
}

BOOST_AUTO_TEST_CASE(stale_skin_handles_resolve_to_the_identity_palette) {
	const std::vector<uint32_t> generations = {2, 4};
	const eos::render::SkinHandle stale{1, 1};
	const eos::render::SkinHandle live{2, 4};
	const eos::render::SkinHandle none{};
	const eos::render::SkinHandle outOfRange{3, 1};
	BOOST_CHECK_EQUAL(eos::render::skinIndex(stale, generations), 0u);
	BOOST_CHECK_EQUAL(eos::render::skinIndex(live, generations), 2u);
	BOOST_CHECK_EQUAL(eos::render::skinIndex(none, generations), 0u);
	BOOST_CHECK_EQUAL(eos::render::skinIndex(outOfRange, generations), 0u);
}

BOOST_AUTO_TEST_CASE(queue_offsets_shift_material_base_and_clamp) {
	BOOST_CHECK_EQUAL(eos::render::applyQueueOffset(2000, 0), 2000u);
	BOOST_CHECK_EQUAL(eos::render::applyQueueOffset(2000, 7), 2007u);
	BOOST_CHECK_EQUAL(eos::render::applyQueueOffset(3000, -4), 2996u);
	BOOST_CHECK_EQUAL(eos::render::applyQueueOffset(2, -5), 0u);
	BOOST_CHECK_EQUAL(eos::render::applyQueueOffset(UINT32_MAX, 5), UINT32_MAX);
	// Authored pass offsets remain relative to the shifted base.
	const uint32_t outlineOffset = eos::render::offsetOrderValue(2005, 2450, 2000);
	BOOST_CHECK_EQUAL(outlineOffset, 2455u);
}

BOOST_AUTO_TEST_CASE(material_specializations_follow_the_resolved_parameter_block) {
	eos::material::MaterialDesc description;
	eos::material::ParameterDesc alphaCutoff;
	alphaCutoff.name = "alphaCutoff";
	alphaCutoff.offset = 0;
	alphaCutoff.size = 4;
	alphaCutoff.type = eos::material::ParameterType::Float;
	eos::material::ParameterDesc receiveShadow;
	receiveShadow.name = "receiveShadow";
	receiveShadow.offset = 4;
	receiveShadow.size = 4;
	receiveShadow.type = eos::material::ParameterType::Float;
	description.parameters = {alphaCutoff, receiveShadow};

	std::vector<std::byte> bytes(8, std::byte{0});
	const auto set = [&](uint32_t offset, float value) { std::memcpy(bytes.data() + offset, &value, sizeof(value)); };
	set(0, 0.5f);
	set(4, 0.0f);
	const uint32_t alpha = eos::material::featureBit(eos::material::Feature::AlphaMask);
	const uint32_t shadow = eos::material::featureBit(eos::material::Feature::ShadowReceive);
	BOOST_CHECK_EQUAL(eos::render::resolveMaterialSpecializations(bytes, description, false), alpha);
	set(4, 1.0f);
	BOOST_CHECK_EQUAL(eos::render::resolveMaterialSpecializations(bytes, description, false), alpha | shadow);
	set(0, 0.0f);
	BOOST_CHECK_EQUAL(eos::render::resolveMaterialSpecializations(bytes, description, false), shadow);

	// Missing parameters fall back to the instance shadow flag, not a cached
	// alpha-cutoff duplicate.
	eos::material::MaterialDesc empty;
	BOOST_CHECK_EQUAL(eos::render::resolveMaterialSpecializations({}, empty, true), shadow);
	BOOST_CHECK_EQUAL(eos::render::resolveMaterialSpecializations({}, empty, false), 0u);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
