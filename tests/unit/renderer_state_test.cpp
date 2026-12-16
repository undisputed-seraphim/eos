#include <boost/test/unit_test.hpp>

#include <cstring>
#include <string>
#include <vector>

#include "eos/material/package.h"
#include "eos/render/material_registry.h"
#include "eos/render/pipeline_desc.h"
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

BOOST_AUTO_TEST_CASE(depth_stencil_path_names_match_selection) {
	Capabilities caps;
	caps.depth32FloatStencil8 = true;
	BOOST_CHECK_EQUAL(eos::render::forwardDepthStencilPathName(caps), "depth32float-stencil8");

	caps.backend = wgpu::BackendType::D3D12;
	caps.adapterVendorID = 0x4D4F4351;
	BOOST_CHECK_EQUAL(eos::render::forwardDepthStencilPathName(caps), "qualcomm-d3d12");

	caps.backend = wgpu::BackendType::WebGPU;
	caps.adapterVendorID = 0;
	caps.adapterVendor = "Qualcomm Technologies Inc.";
	BOOST_CHECK_EQUAL(eos::render::forwardDepthStencilPathName(caps), "qualcomm-web");

	caps.adapterVendor.clear();
	caps.depth32FloatStencil8 = false;
	BOOST_CHECK_EQUAL(eos::render::forwardDepthStencilPathName(caps), "depth24plus-stencil8-fallback");
}

BOOST_AUTO_TEST_CASE(bloom_level_count_scales_with_target_size) {
	BOOST_CHECK_EQUAL(eos::render::bloomLevelCount(256, 256), 5u);
	BOOST_CHECK_EQUAL(eos::render::bloomLevelCount(512, 512), 6u);
	BOOST_CHECK_EQUAL(eos::render::bloomLevelCount(1024, 1024), 7u);
	BOOST_CHECK_EQUAL(eos::render::bloomLevelCount(4096, 4096), 8u);
	BOOST_CHECK_EQUAL(eos::render::bloomLevelCount(128, 128), 4u);
	BOOST_CHECK_EQUAL(eos::render::bloomLevelCount(64, 64), 3u);
	BOOST_CHECK_EQUAL(eos::render::bloomLevelCount(8, 8), 1u);
	BOOST_CHECK_EQUAL(eos::render::bloomLevelCount(2, 2), 1u);
	BOOST_CHECK_EQUAL(eos::render::bloomLevelCount(1, 1), 0u);
	BOOST_CHECK_EQUAL(eos::render::bloomLevelCount(256, 1), 0u);
	BOOST_CHECK_EQUAL(eos::render::bloomLevelCount(256, 8), 1u);
	BOOST_CHECK_EQUAL(eos::render::bloomLevelCount(1920, 1080), 7u);
	BOOST_CHECK_EQUAL(eos::render::bloomLevelCount(1024, 640), 6u);
}

BOOST_AUTO_TEST_CASE(depth_stencil_selection_and_path_share_one_decision) {
	Capabilities caps;
	caps.depth32FloatStencil8 = true;
	auto selection = eos::render::selectForwardDepthStencilPath(caps);
	BOOST_CHECK(selection.format == wgpu::TextureFormat::Depth32FloatStencil8);
	BOOST_CHECK_EQUAL(std::string(selection.path), "depth32float-stencil8");
	BOOST_CHECK(selection.format == Renderer::selectForwardDepthStencil(caps));
	BOOST_CHECK_EQUAL(std::string(eos::render::forwardDepthStencilPathName(caps)), selection.path);

	caps.backend = wgpu::BackendType::D3D12;
	caps.adapterVendorID = 0x4D4F4351;
	selection = eos::render::selectForwardDepthStencilPath(caps);
	BOOST_CHECK(selection.format == wgpu::TextureFormat::Depth24PlusStencil8);
	BOOST_CHECK_EQUAL(std::string(selection.path), "qualcomm-d3d12");
	BOOST_CHECK(selection.format == Renderer::selectForwardDepthStencil(caps));
	BOOST_CHECK_EQUAL(std::string(eos::render::forwardDepthStencilPathName(caps)), selection.path);

	caps.backend = wgpu::BackendType::WebGPU;
	caps.adapterVendorID = 0;
	caps.adapterVendor = "Qualcomm Technologies Inc.";
	selection = eos::render::selectForwardDepthStencilPath(caps);
	BOOST_CHECK(selection.format == wgpu::TextureFormat::Depth24PlusStencil8);
	BOOST_CHECK_EQUAL(std::string(selection.path), "qualcomm-web");
	BOOST_CHECK(selection.format == Renderer::selectForwardDepthStencil(caps));
	BOOST_CHECK_EQUAL(std::string(eos::render::forwardDepthStencilPathName(caps)), selection.path);

	caps.adapterVendor.clear();
	caps.depth32FloatStencil8 = false;
	selection = eos::render::selectForwardDepthStencilPath(caps);
	BOOST_CHECK(selection.format == wgpu::TextureFormat::Depth24PlusStencil8);
	BOOST_CHECK_EQUAL(std::string(selection.path), "depth24plus-stencil8-fallback");
	BOOST_CHECK(selection.format == Renderer::selectForwardDepthStencil(caps));
	BOOST_CHECK_EQUAL(std::string(eos::render::forwardDepthStencilPathName(caps)), selection.path);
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

BOOST_AUTO_TEST_CASE(resolve_material_instance_state_assigns_passes_and_strips_depth_stencil) {
	using eos::material::BlendMode;
	using eos::material::PassDesc;
	using eos::material::PassKind;
	using eos::material::RenderState;

	eos::material::MaterialDesc description;
	description.name = "state_test";
	auto addPass = [&](const char* name, PassKind kind, RenderState state) {
		PassDesc pass;
		pass.name = name;
		pass.kind = kind;
		pass.renderState = state;
		description.passes.push_back(pass);
	};

	RenderState forward;
	forward.queue = 2100;
	forward.priority = 4;
	forward.cull = wgpu::CullMode::Back;
	forward.depthTest = true;
	forward.depthWrite = true;
	forward.blend = BlendMode::Opaque;
	forward.stencil.writeMask = 0x0F;
	forward.stencil.reference = 5;
	forward.stencil.front.compare = wgpu::CompareFunction::Equal;
	forward.stencil.front.passOp = wgpu::StencilOperation::Replace;
	addPass("main", PassKind::Forward, forward);

	RenderState prepass;
	prepass.queue = 2050;
	prepass.cull = wgpu::CullMode::None;
	prepass.depthWrite = false;
	prepass.stencil.writeMask = 0x01;
	prepass.stencil.reference = 7;
	prepass.stencil.front.compare = wgpu::CompareFunction::Equal;
	prepass.stencil.front.passOp = wgpu::StencilOperation::Replace;
	addPass("prepass", PassKind::Prepass, prepass);

	RenderState shadow;
	shadow.queue = 2051;
	shadow.cull = wgpu::CullMode::Front;
	shadow.stencil.reference = 9;
	shadow.stencil.front.compare = wgpu::CompareFunction::Equal;
	addPass("shadow", PassKind::Shadow, shadow);

	RenderState outline;
	outline.queue = 2450;
	outline.cull = wgpu::CullMode::Front;
	outline.depthWrite = false;
	outline.stencil.reference = 11;
	addPass("outline", PassKind::Outline, outline);

	RenderState overlay;
	overlay.queue = 2500;
	overlay.cull = wgpu::CullMode::None;
	overlay.blend = BlendMode::Premultiplied;
	addPass("overlay", PassKind::Overlay, overlay);

	RenderState eyebrow;
	eyebrow.queue = 2501;
	eyebrow.cull = wgpu::CullMode::None;
	addPass("eyebrow", PassKind::Eyebrow, eyebrow);

	eos::render::MaterialDefinition definition;
	definition.name = description.name;
	definition.desc = &description;
	const eos::material::StencilState defaultStencil{};

	eos::render::MaterialInstance instance;
	instance.doubleSided = false;
	const eos::render::MaterialInstance resolved =
		eos::render::resolveMaterialInstanceState(definition, instance);

	BOOST_CHECK_EQUAL(resolved.renderState.queue, 2100u);
	BOOST_CHECK_EQUAL(resolved.renderState.priority, 4u);
	BOOST_CHECK(resolved.renderState.cull == wgpu::CullMode::Back);
	BOOST_CHECK(resolved.renderState.stencil == forward.stencil);
	BOOST_CHECK_EQUAL(resolved.prepassState.queue, 2050u);
	BOOST_CHECK(resolved.prepassState.cull == wgpu::CullMode::None);
	BOOST_CHECK(!resolved.prepassState.depthWrite);
	BOOST_CHECK(resolved.prepassState.stencil == defaultStencil);
	BOOST_CHECK_EQUAL(resolved.shadowState.queue, 2051u);
	BOOST_CHECK(resolved.shadowState.cull == wgpu::CullMode::Front);
	BOOST_CHECK(resolved.shadowState.stencil == defaultStencil);
	BOOST_CHECK_EQUAL(resolved.outlineState.queue, 2450u);
	BOOST_CHECK(resolved.outlineState.cull == wgpu::CullMode::Front);
	BOOST_CHECK(!resolved.outlineState.depthWrite);
	BOOST_CHECK_EQUAL(resolved.overlayState.queue, 2500u);
	BOOST_CHECK(resolved.overlayState.blend == BlendMode::Premultiplied);
	BOOST_CHECK_EQUAL(resolved.eyebrowState.queue, 2501u);

	// Without an explicit shadow pass the prepass state is the shadow fallback,
	// still without stencil.
	description.passes.erase(description.passes.begin() + 2);
	const eos::render::MaterialInstance fallback =
		eos::render::resolveMaterialInstanceState(definition, instance);
	BOOST_CHECK_EQUAL(fallback.shadowState.queue, prepass.queue);
	BOOST_CHECK(fallback.shadowState.cull == prepass.cull);
	BOOST_CHECK(fallback.shadowState.stencil == defaultStencil);
}

BOOST_AUTO_TEST_CASE(resolve_material_instance_state_double_sided_preserves_outline_cull) {
	using eos::material::PassDesc;
	using eos::material::PassKind;
	using eos::material::RenderState;

	eos::material::MaterialDesc description;
	auto addPass = [&](const char* name, PassKind kind, wgpu::CullMode cull) {
		PassDesc pass;
		pass.name = name;
		pass.kind = kind;
		pass.renderState.cull = cull;
		description.passes.push_back(pass);
	};
	addPass("main", PassKind::Forward, wgpu::CullMode::Back);
	addPass("prepass", PassKind::Prepass, wgpu::CullMode::Back);
	addPass("shadow", PassKind::Shadow, wgpu::CullMode::Back);
	addPass("outline", PassKind::Outline, wgpu::CullMode::Front);
	addPass("overlay", PassKind::Overlay, wgpu::CullMode::Back);
	addPass("eyebrow", PassKind::Eyebrow, wgpu::CullMode::Back);

	eos::render::MaterialDefinition definition;
	definition.desc = &description;
	eos::render::MaterialInstance instance;
	instance.doubleSided = true;
	const eos::render::MaterialInstance resolved =
		eos::render::resolveMaterialInstanceState(definition, instance);

	BOOST_CHECK(resolved.renderState.cull == wgpu::CullMode::None);
	BOOST_CHECK(resolved.prepassState.cull == wgpu::CullMode::None);
	BOOST_CHECK(resolved.shadowState.cull == wgpu::CullMode::None);
	BOOST_CHECK(resolved.outlineState.cull == wgpu::CullMode::Front);
	BOOST_CHECK(resolved.overlayState.cull == wgpu::CullMode::None);
	BOOST_CHECK(resolved.eyebrowState.cull == wgpu::CullMode::None);
}

BOOST_AUTO_TEST_CASE(resolve_material_instance_state_override_blend_depth_policy) {
	using eos::material::BlendMode;
	using eos::material::PassDesc;
	using eos::material::PassKind;
	using eos::material::RenderState;

	eos::material::MaterialDesc description;
	auto addPass = [&](const char* name, PassKind kind) {
		PassDesc pass;
		pass.name = name;
		pass.kind = kind;
		RenderState state;
		state.queue = kind == PassKind::Outline ? 2450u : 2000u;
		state.cull = kind == PassKind::Outline ? wgpu::CullMode::Front : wgpu::CullMode::Back;
		state.depthTest = true;
		state.depthWrite = true;
		state.blend = BlendMode::Opaque;
		pass.renderState = state;
		description.passes.push_back(pass);
	};
	addPass("main", PassKind::Forward);
	addPass("prepass", PassKind::Prepass);
	addPass("outline", PassKind::Outline);

	eos::render::MaterialDefinition definition;
	definition.desc = &description;
	eos::render::MaterialInstance instance;
	instance.overrideBlend = true;
	instance.blend = BlendMode::Alpha;
	instance.transparentWithZWrite = false;
	const eos::render::MaterialInstance alpha =
		eos::render::resolveMaterialInstanceState(definition, instance);
	BOOST_CHECK(alpha.renderState.blend == BlendMode::Alpha);
	BOOST_CHECK(alpha.renderState.depthTest);
	BOOST_CHECK(!alpha.renderState.depthWrite);
	BOOST_CHECK(alpha.prepassState.blend == BlendMode::Alpha);
	BOOST_CHECK(!alpha.prepassState.depthWrite);
	BOOST_CHECK(alpha.outlineState.blend == BlendMode::Alpha);
	BOOST_CHECK(!alpha.outlineState.depthWrite);
	BOOST_CHECK(alpha.outlineState.cull == wgpu::CullMode::Front);

	instance.transparentWithZWrite = true;
	const eos::render::MaterialInstance zWrite =
		eos::render::resolveMaterialInstanceState(definition, instance);
	BOOST_CHECK(zWrite.renderState.depthWrite);
	BOOST_CHECK(zWrite.prepassState.depthWrite);
	BOOST_CHECK(zWrite.outlineState.depthWrite);
}

BOOST_AUTO_TEST_CASE(material_definition_helpers_find_passes_and_variant_masks) {
	using eos::material::PassDesc;
	using eos::material::PassKind;

	eos::material::MaterialDesc description;
	description.declaredFeatureMask = 0x3;
	PassDesc forward;
	forward.kind = PassKind::Forward;
	forward.variantMask = 0x3;
	description.passes.push_back(forward);
	PassDesc prepass;
	prepass.kind = PassKind::Prepass;
	prepass.variantMask = 0x1;
	description.passes.push_back(prepass);

	eos::render::MaterialDefinition definition;
	definition.desc = &description;
	definition.passes.resize(2);
	definition.passes[0].desc = &description.passes[0];
	definition.passes[1].desc = &description.passes[1];

	BOOST_CHECK(eos::render::materialForwardPass(definition) == &description.passes[0]);
	BOOST_CHECK(eos::render::materialPrepassPass(definition) == &description.passes[1]);
	BOOST_CHECK_EQUAL(eos::render::materialPassIndex(definition, PassKind::Forward), 0u);
	BOOST_CHECK_EQUAL(eos::render::materialPassIndex(definition, PassKind::Prepass), 1u);
	BOOST_CHECK_EQUAL(eos::render::materialPassIndex(definition, PassKind::Shadow), UINT32_MAX);
	BOOST_CHECK_EQUAL(eos::render::materialVariantMaskFor(definition, PassKind::Forward), 0x3u);
	BOOST_CHECK_EQUAL(eos::render::materialVariantMaskFor(definition, PassKind::Prepass), 0x1u);
	BOOST_CHECK_EQUAL(
		eos::render::materialVariantMaskFor(definition, PassKind::Shadow),
		eos::material::kDeformationFeatureMask);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
