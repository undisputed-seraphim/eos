#include <boost/test/unit_test.hpp>

#include <cstdint>

#include "eos/render/pipeline_desc.h"

namespace {

using eos::material::BlendMode;
using eos::material::PassKind;
using eos::render::PipelineDesc;
using eos::render::PipelineOwner;
using eos::render::PipelineRegistry;
using eos::render::PipelineVertexAttribute;
using eos::render::PipelineVertexLayout;
using eos::render::RenderPassType;

[[nodiscard]] PipelineDesc baseDesc() {
	PipelineDesc desc;
	desc.definition = 3;
	desc.passKind = PassKind::Forward;
	desc.featureMask = 1;
	desc.renderPass = RenderPassType::Forward;
	desc.colorFormat = wgpu::TextureFormat::RGBA16Float;
	desc.depthFormat = wgpu::TextureFormat::Depth32FloatStencil8;
	desc.sampleCount = 4;
	desc.vertexLayout.count = 2;
	desc.vertexLayout.attributes[0] = {0, 0, 0, wgpu::VertexFormat::Float32x3};
	desc.vertexLayout.attributes[1] = {1, 1, 0, wgpu::VertexFormat::Float32x3};
	desc.cull = wgpu::CullMode::Back;
	desc.blend = BlendMode::Opaque;
	return desc;
}

BOOST_AUTO_TEST_SUITE(pipeline_desc_suite)

BOOST_AUTO_TEST_CASE(identical_descriptors_share_hash_and_identity) {
	const PipelineDesc a = baseDesc();
	const PipelineDesc b = baseDesc();
	BOOST_CHECK(a == b);
	BOOST_CHECK_EQUAL(eos::render::hash_value(a), eos::render::hash_value(b));
}

BOOST_AUTO_TEST_CASE(field_changes_change_identity) {
	const PipelineDesc base = baseDesc();
	const auto differs = [&](const PipelineDesc& changed) {
		BOOST_CHECK(!(base == changed));
		BOOST_CHECK_NE(eos::render::hash_value(base), eos::render::hash_value(changed));
	};

	PipelineDesc changed = base;
	changed.featureMask = 2;
	differs(changed);

	changed = base;
	changed.passKind = PassKind::Outline;
	differs(changed);

	changed = base;
	changed.owner = eos::render::PipelineOwner::Output;
	differs(changed);

	changed = base;
	changed.shader = 0x1234;
	differs(changed);

	changed = base;
	changed.renderPass = RenderPassType::Prepass;
	differs(changed);

	changed = base;
	changed.owner = PipelineOwner::BloomDown;
	differs(changed);

	changed = base;
	changed.renderPass = RenderPassType::Bloom;
	differs(changed);

	changed = base;
	changed.colorFormat = wgpu::TextureFormat::BGRA8Unorm;
	differs(changed);

	changed = base;
	changed.depthFormat = wgpu::TextureFormat::Depth24PlusStencil8;
	differs(changed);

	changed = base;
	changed.sampleCount = 1;
	differs(changed);

	changed = base;
	changed.cull = wgpu::CullMode::Front;
	differs(changed);

	changed = base;
	changed.depthWrite = false;
	differs(changed);

	changed = base;
	changed.depthCompareEqual = true;
	differs(changed);

	changed = base;
	changed.renderPass = RenderPassType::DepthPrepass;
	differs(changed);

	changed = base;
	changed.blend = BlendMode::Alpha;
	differs(changed);

	changed = base;
	changed.colorWriteMask = 0x7;
	differs(changed);

	changed = base;
	changed.overrideRevision = 1;
	differs(changed);

	changed = base;
	changed.vertexLayout.attributes[1].offset = 4;
	differs(changed);
}

BOOST_AUTO_TEST_CASE(undefined_enums_are_normalized) {
	PipelineDesc undefined = baseDesc();
	undefined.cull = wgpu::CullMode::Undefined;
	undefined.stencil.front.compare = wgpu::CompareFunction::Undefined;
	undefined.stencil.back.passOp = wgpu::StencilOperation::Undefined;

	PipelineDesc normalized = baseDesc();
	normalized.cull = wgpu::CullMode::Back;
	normalized.stencil.front.compare = wgpu::CompareFunction::Always;
	normalized.stencil.back.passOp = wgpu::StencilOperation::Keep;

	eos::render::normalize(undefined);
	BOOST_CHECK(undefined == normalized);
}

BOOST_AUTO_TEST_CASE(stencil_reference_is_dynamic_state) {
	PipelineDesc first = baseDesc();
	first.stencil.reference = 1;
	PipelineDesc second = baseDesc();
	second.stencil.reference = 2;

	PipelineRegistry registry;
	const auto firstEntry = registry.intern(first);
	const auto secondEntry = registry.intern(second);
	BOOST_CHECK_EQUAL(firstEntry.id, secondEntry.id);
	BOOST_CHECK_EQUAL(registry.size(), 1u);
}

BOOST_AUTO_TEST_CASE(registry_reuses_ids_only_after_generation_bump) {
	PipelineRegistry registry;
	const PipelineDesc desc = baseDesc();
	const auto first = registry.intern(desc);
	BOOST_REQUIRE(first);
	BOOST_CHECK_EQUAL(registry.size(), 1u);

	const auto same = registry.intern(desc);
	BOOST_CHECK_EQUAL(same.id, first.id);
	BOOST_CHECK_EQUAL(same.generation, first.generation);

	PipelineDesc changed = desc;
	changed.cull = wgpu::CullMode::None;
	const auto second = registry.intern(changed);
	BOOST_CHECK(second);
	BOOST_CHECK_NE(second.id, first.id);

	const auto erased = registry.erase(desc);
	BOOST_REQUIRE(erased.has_value());
	BOOST_CHECK_EQUAL(*erased, first.id);

	const auto reinserted = registry.intern(desc);
	BOOST_CHECK_EQUAL(reinserted.id, *erased);
	BOOST_CHECK_GT(reinserted.generation, first.generation);
}

BOOST_AUTO_TEST_CASE(counts_variants_and_state_permutations_separately) {
	PipelineRegistry registry;
	PipelineDesc first = baseDesc();
	first.definition = 1;
	PipelineDesc sameVariant = first;
	sameVariant.cull = wgpu::CullMode::None;
	PipelineDesc secondVariant = first;
	secondVariant.featureMask = 2;
	PipelineDesc other = baseDesc();
	other.definition = 2;
	(void)registry.intern(first);
	(void)registry.intern(sameVariant);
	(void)registry.intern(secondVariant);
	(void)registry.intern(other);
	const auto one = registry.countForDefinition(1);
	BOOST_CHECK_EQUAL(one.variants, 2u);
	BOOST_CHECK_EQUAL(one.statePermutations, 3u);
	const auto two = registry.countForDefinition(2);
	BOOST_CHECK_EQUAL(two.variants, 1u);
	BOOST_CHECK_EQUAL(two.statePermutations, 1u);
	const auto missing = registry.countForDefinition(3);
	BOOST_CHECK_EQUAL(missing.variants, 0u);
	BOOST_CHECK_EQUAL(missing.statePermutations, 0u);
	const auto engine = registry.countForDefinition(UINT32_MAX);
	BOOST_CHECK_EQUAL(engine.variants, 0u);
	BOOST_CHECK_EQUAL(engine.statePermutations, 0u);
}

BOOST_AUTO_TEST_CASE(shader_identity_distinguishes_post_passes_with_equal_state) {
	const uint64_t down = eos::render::shaderContentHash("vs", "vertex", "fs", "down");
	const uint64_t up = eos::render::shaderContentHash("vs", "vertex", "fs", "up");
	BOOST_CHECK_NE(down, up);
	BOOST_CHECK_EQUAL(down, eos::render::shaderContentHash("vs", "vertex", "fs", "down"));
	BOOST_CHECK_NE(down, eos::render::shaderContentHash("vs2", "vertex", "fs", "down"));

	PipelineRegistry registry;
	PipelineDesc bloom = baseDesc();
	bloom.definition = UINT32_MAX;
	bloom.owner = PipelineOwner::BloomDown;
	bloom.passKind = PassKind::Custom;
	bloom.renderPass = RenderPassType::Bloom;
	bloom.shader = down;
	PipelineDesc sameState = bloom;
	sameState.shader = up;
	const auto downEntry = registry.intern(bloom);
	const auto upEntry = registry.intern(sameState);
	BOOST_CHECK_NE(downEntry.id, upEntry.id);
	BOOST_CHECK_EQUAL(registry.size(), 2u);
}

BOOST_AUTO_TEST_CASE(take_owner_drops_only_that_owner) {
	PipelineRegistry registry;
	PipelineDesc output = baseDesc();
	output.definition = UINT32_MAX;
	output.owner = PipelineOwner::Output;
	PipelineDesc bloom = output;
	bloom.owner = PipelineOwner::BloomDown;
	const auto outputEntry = registry.intern(output);
	const auto bloomEntry = registry.intern(bloom);
	const auto dropped = registry.takeOwner(PipelineOwner::BloomDown);
	BOOST_REQUIRE_EQUAL(dropped.size(), 1u);
	BOOST_CHECK_EQUAL(dropped.front(), bloomEntry.id);
	BOOST_CHECK(!registry.find(bloom));
	BOOST_CHECK(registry.find(output));
	BOOST_CHECK_EQUAL(registry.size(), 1u);
	(void)outputEntry;
}

BOOST_AUTO_TEST_CASE(post_owners_are_independent_siblings) {
	PipelineRegistry registry;
	auto make = [](PipelineOwner owner) {
		PipelineDesc desc = baseDesc();
		desc.definition = UINT32_MAX;
		desc.owner = owner;
		desc.passKind = PassKind::Custom;
		desc.renderPass = RenderPassType::Edges;
		return desc;
	};
	const PipelineDesc edge = make(PipelineOwner::Edge);
	const PipelineDesc edgeMask = make(PipelineOwner::EdgeMask);
	const PipelineDesc bloomDown = make(PipelineOwner::BloomDown);
	const PipelineDesc bloomUp = make(PipelineOwner::BloomUp);
	const auto edgeEntry = registry.intern(edge);
	const auto edgeMaskEntry = registry.intern(edgeMask);
	const auto bloomDownEntry = registry.intern(bloomDown);
	const auto bloomUpEntry = registry.intern(bloomUp);
	BOOST_CHECK(edgeEntry && edgeMaskEntry && bloomDownEntry && bloomUpEntry);

	const auto droppedEdge = registry.takeOwner(PipelineOwner::Edge);
	BOOST_REQUIRE_EQUAL(droppedEdge.size(), 1u);
	BOOST_CHECK(registry.find(edgeMask));
	BOOST_CHECK(registry.find(bloomDown));
	BOOST_CHECK(registry.find(bloomUp));

	const auto droppedBloomUp = registry.takeOwner(PipelineOwner::BloomUp);
	BOOST_REQUIRE_EQUAL(droppedBloomUp.size(), 1u);
	BOOST_CHECK(registry.find(edgeMask));
	BOOST_CHECK(registry.find(bloomDown));
}

BOOST_AUTO_TEST_CASE(take_definition_drops_only_that_definition) {
	PipelineRegistry registry;
	PipelineDesc first = baseDesc();
	first.definition = 1;
	PipelineDesc second = baseDesc();
	second.definition = 2;
	const auto firstEntry = registry.intern(first);
	const auto secondEntry = registry.intern(second);

	const auto dropped = registry.takeDefinition(1);
	BOOST_REQUIRE_EQUAL(dropped.size(), 1u);
	BOOST_CHECK_EQUAL(dropped.front(), firstEntry.id);

	BOOST_CHECK(!registry.find(first));
	BOOST_CHECK(registry.find(second));
	BOOST_CHECK_EQUAL(registry.size(), 1u);
	(void)secondEntry;
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
