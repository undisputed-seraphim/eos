#include <boost/test/unit_test.hpp>

#include <array>
#include <cstdint>
#include <memory>

#include "eos/core/math.h"
#include "eos/render/draw_list.h"
#include "eos/render/scene_extractor.h"
#include "eos/world/scene.h"

namespace {

using eos::material::PassKind;
using eos::render::DrawListBuilder;
using eos::render::DrawListEntry;
using eos::render::DrawListResolver;
using eos::render::Mesh;
using eos::render::PipelineRef;
using eos::render::SceneExtractor;

struct SceneData {
	eos::world::Scene scene;
	SceneExtractor extractor;
};

std::unique_ptr<SceneData> makeScene(uint32_t objectCount) {
	auto data = std::make_unique<SceneData>();
	data->scene.camera.position = {0.0f, 0.0f, 10.0f};
	data->scene.camera.target = {0.0f, 0.0f, 0.0f};
	for (uint32_t index = 0; index < objectCount; ++index) {
		const eos::world::Entity entity = data->scene.create();
		const float z = index < 3 ? 0.0f : (index == 3 ? 0.0f : -2.0f);
		data->scene.transforms().setLocal(entity, eos::math::translationMatrix({0.0f, 0.0f, z}));
		data->scene.renderables().add(entity, {});
	}
	return data;
}

struct DrawListFixture {
	DrawListBuilder builder;
	std::unique_ptr<SceneData> sceneData;
	uint32_t boundsCalls = 0;
	uint32_t culledObjectId = 0;

	explicit DrawListFixture(uint32_t objectCount = 5)
		: sceneData(makeScene(objectCount)) {}

	DrawListResolver resolver() {
		DrawListResolver hooks;
		hooks.resolveItem = [](const eos::render::RenderItem&, DrawListEntry& entry) -> eos::Result<bool> {
			entry.transparent = false;
			entry.depthWrite = true;
			auto& forward = entry.pass(PassKind::Forward);
			forward.eligible = true;
			forward.featureMask = 0;
			forward.pipeline = PipelineRef{1, 1};
			forward.queue = 2000;
			forward.priority = 0;
			return true;
		};
		hooks.worldBounds = [this](const eos::render::RenderItem& item, const Mesh*) {
			++boundsCalls;
			const eos::math::AABB cube{{-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f}};
			return eos::math::transformed(cube, item.transform);
		};
		hooks.stencilReference = [](const eos::render::RenderItem&) { return 7u; };
		hooks.isStatic = [](const eos::render::RenderItem& item, const Mesh*) { return item.objectId <= 3; };
		if (culledObjectId != 0) {
			hooks.cull = [this](const DrawListEntry& entry) { return entry.item.objectId != culledObjectId; };
		}
		return hooks;
	}

	eos::Result<void> build(const DrawListResolver& hooks = {}) {
		(void)sceneData->extractor.extract(sceneData->scene);
		const DrawListResolver resolved = hooks.resolveItem ? hooks : resolver();
		return builder.build(
			sceneData->extractor.items(), sceneData->extractor.camera(), sceneData->scene.id(), resolved);
	}

	eos::Result<void> buildScene(SceneData& target) {
		(void)target.extractor.extract(target.scene);
		return builder.build(target.extractor.items(), target.extractor.camera(), target.scene.id(), resolver());
	}

	const DrawListEntry* find(uint32_t objectId) const {
		for (const DrawListEntry& entry : builder.entries())
			if (entry.item.objectId == objectId)
				return &entry;
		return nullptr;
	}
};

BOOST_AUTO_TEST_SUITE(draw_list_suite)

BOOST_AUTO_TEST_CASE(resolve_computes_bounds_and_depth_once) {
	DrawListFixture fixture;
	DrawListResolver hooks = fixture.resolver();
	(void)fixture.sceneData->extractor.extract(fixture.sceneData->scene);
	auto result = fixture.builder.resolve(
		fixture.sceneData->extractor.items(),
		fixture.sceneData->extractor.camera(),
		fixture.sceneData->scene.id(),
		hooks);
	BOOST_REQUIRE(result);
	fixture.builder.sort();
	fixture.builder.batch();
	const eos::render::DrawListStats stats = fixture.builder.stats();
	BOOST_CHECK_EQUAL(stats.extractedItems, 5u);
	BOOST_CHECK_EQUAL(stats.resolvedItems, 5u);
	BOOST_CHECK_EQUAL(stats.boundsQueries, 5u);
	BOOST_CHECK_EQUAL(stats.depthQueries, 5u);
	BOOST_CHECK_EQUAL(fixture.boundsCalls, 5u);
	BOOST_CHECK_EQUAL(fixture.builder.entries().size(), 5u);

	// Sort and batch reuse the resolved values.
	fixture.builder.sort();
	fixture.builder.batch();
	BOOST_CHECK_EQUAL(fixture.builder.stats().boundsQueries, 5u);
	BOOST_CHECK_EQUAL(fixture.builder.stats().depthQueries, 5u);
	BOOST_CHECK_EQUAL(fixture.boundsCalls, 5u);
}

BOOST_AUTO_TEST_CASE(static_instance_indices_survive_resort_and_dynamic_follow) {
	DrawListFixture fixture;
	(void)fixture.sceneData->extractor.extract(fixture.sceneData->scene);
	BOOST_REQUIRE(fixture.build());
	BOOST_CHECK_EQUAL(fixture.builder.staticInstanceCount(), 3u);
	BOOST_CHECK_EQUAL(fixture.builder.dynamicInstanceStart(), 3u);
	BOOST_CHECK_EQUAL(fixture.builder.instanceCount(), 5u);

	std::array<uint32_t, 3> staticBefore{};
	for (uint32_t id = 1; id <= 3; ++id) {
		const DrawListEntry* entry = fixture.find(id);
		BOOST_REQUIRE(entry != nullptr);
		staticBefore[id - 1] = entry->instanceIndex;
		BOOST_CHECK_LT(entry->instanceIndex, fixture.builder.staticInstanceCount());
	}
	const DrawListEntry* dynamicFirstBefore = fixture.find(4);
	const DrawListEntry* dynamicSecondBefore = fixture.find(5);
	BOOST_REQUIRE(dynamicFirstBefore != nullptr);
	BOOST_REQUIRE(dynamicSecondBefore != nullptr);
	BOOST_CHECK_EQUAL(dynamicFirstBefore->instanceIndex, 3u);
	BOOST_CHECK_EQUAL(dynamicSecondBefore->instanceIndex, 4u);

	fixture.sceneData->scene.camera.position = {0.0f, 0.0f, -10.0f};
	(void)fixture.sceneData->extractor.extract(fixture.sceneData->scene);
	BOOST_REQUIRE(fixture.build());
	BOOST_CHECK_EQUAL(fixture.builder.staticInstanceCount(), 3u);
	BOOST_CHECK_EQUAL(fixture.builder.instanceCount(), 5u);
	for (uint32_t id = 1; id <= 3; ++id) {
		const DrawListEntry* entry = fixture.find(id);
		BOOST_REQUIRE(entry != nullptr);
		BOOST_CHECK_EQUAL(entry->instanceIndex, staticBefore[id - 1]);
	}
	// The two dynamic items swap front-to-back order and move within the
	// per-frame segment.
	const DrawListEntry* dynamicFirstAfter = fixture.find(4);
	const DrawListEntry* dynamicSecondAfter = fixture.find(5);
	BOOST_REQUIRE(dynamicFirstAfter != nullptr);
	BOOST_REQUIRE(dynamicSecondAfter != nullptr);
	BOOST_CHECK_EQUAL(dynamicFirstAfter->instanceIndex, 4u);
	BOOST_CHECK_EQUAL(dynamicSecondAfter->instanceIndex, 3u);
}

BOOST_AUTO_TEST_CASE(cull_toggling_keeps_static_indices_stable) {
	DrawListFixture fixture;
	BOOST_REQUIRE(fixture.build());
	std::array<uint32_t, 3> staticBefore{};
	for (uint32_t id = 1; id <= 3; ++id) {
		const DrawListEntry* entry = fixture.find(id);
		BOOST_REQUIRE(entry != nullptr);
		staticBefore[id - 1] = entry->instanceIndex;
	}

	fixture.culledObjectId = 2;
	BOOST_REQUIRE(fixture.build());
	BOOST_CHECK(fixture.find(2) == nullptr);
	BOOST_CHECK_EQUAL(fixture.builder.staticInstanceCount(), 3u);
	for (const uint32_t id : {1u, 3u}) {
		const DrawListEntry* entry = fixture.find(id);
		BOOST_REQUIRE(entry != nullptr);
		BOOST_CHECK_EQUAL(entry->instanceIndex, staticBefore[id - 1]);
	}
	BOOST_CHECK_EQUAL(fixture.builder.stats().culledItems, 1u);

	// Dynamic draws still occupy the per-frame segment after the static one.
	const DrawListEntry* dynamic = fixture.find(4);
	BOOST_REQUIRE(dynamic != nullptr);
	BOOST_CHECK_EQUAL(dynamic->instanceIndex, fixture.builder.staticInstanceCount());
}

BOOST_AUTO_TEST_CASE(alternating_scenes_keep_independent_static_segments) {
	auto sceneB = makeScene(4);
	DrawListFixture sceneA(5);
	BOOST_REQUIRE(sceneA.build());
	auto staticA = std::array<const DrawListEntry*, 3>{sceneA.find(1), sceneA.find(2), sceneA.find(3)};
	std::array<uint32_t, 3> indicesA{};
	for (size_t index = 0; index < staticA.size(); ++index) {
		BOOST_REQUIRE(staticA[index] != nullptr);
		indicesA[index] = staticA[index]->instanceIndex;
	}

	BOOST_REQUIRE(sceneA.buildScene(*sceneB));
	BOOST_CHECK_EQUAL(sceneA.builder.staticInstanceCount(), 3u);
	auto staticB = std::array<const DrawListEntry*, 3>{sceneA.find(1), sceneA.find(2), sceneA.find(3)};
	for (size_t index = 0; index < staticB.size(); ++index) {
		BOOST_REQUIRE(staticB[index] != nullptr);
		BOOST_CHECK_LT(staticB[index]->instanceIndex, 3u);
	}

	BOOST_REQUIRE(sceneA.build());
	BOOST_CHECK_EQUAL(sceneA.builder.staticInstanceCount(), 3u);
	for (size_t index = 0; index < staticA.size(); ++index) {
		const DrawListEntry* entry = sceneA.find(static_cast<uint32_t>(index + 1));
		BOOST_REQUIRE(entry != nullptr);
		BOOST_CHECK_EQUAL(entry->instanceIndex, indicesA[index]);
	}
}

BOOST_AUTO_TEST_CASE(unused_static_segments_are_pruned) {
	DrawListFixture fixture(3);
	auto other = makeScene(3);
	BOOST_REQUIRE(fixture.buildScene(*other));
	BOOST_REQUIRE(fixture.build());
	BOOST_CHECK_EQUAL(fixture.builder.staticSegmentCount(), 2u);
	for (int frame = 0; frame < 121; ++frame)
		BOOST_REQUIRE(fixture.build());
	BOOST_CHECK_EQUAL(fixture.builder.staticSegmentCount(), 1u);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
