#include <boost/test/unit_test.hpp>

#include <array>
#include <cstdint>

#include "eos/core/math.h"
#include "eos/render/draw_list.h"
#include "eos/world/scene.h"

namespace {

using eos::material::PassKind;
using eos::render::DrawListBuilder;
using eos::render::DrawListEntry;
using eos::render::DrawListResolver;
using eos::render::PipelineRef;

struct DrawListFixture {
	DrawListBuilder builder;
	eos::world::Scene scene;
	uint32_t boundsCalls = 0;

	DrawListFixture() {
		scene.camera.position = {0.0f, 0.0f, 10.0f};
		scene.camera.target = {0.0f, 0.0f, 0.0f};
		for (int index = 0; index < 5; ++index) {
			const eos::world::Entity entity = scene.create();
			const float z = index < 3 ? 0.0f : (index == 3 ? 0.0f : -2.0f);
			scene.transforms().setLocal(entity, eos::math::translationMatrix({0.0f, 0.0f, z}));
			scene.renderables().add(entity, {});
		}
	}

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
		hooks.worldBounds = [this](const eos::render::RenderItem& item) {
			++boundsCalls;
			const eos::math::AABB cube{{-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f}};
			return eos::math::transformed(cube, item.transform);
		};
		hooks.stencilReference = [](const eos::render::RenderItem&) { return 7u; };
		hooks.isStatic = [](const eos::render::RenderItem& item) { return item.objectId <= 3; };
		return hooks;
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
	const DrawListResolver hooks = fixture.resolver();
	auto extracted = fixture.builder.extract(fixture.scene);
	BOOST_REQUIRE(extracted);
	BOOST_REQUIRE(fixture.builder.resolve(hooks));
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
	const DrawListResolver hooks = fixture.resolver();
	BOOST_REQUIRE(fixture.builder.build(fixture.scene, hooks));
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

	fixture.scene.camera.position = {0.0f, 0.0f, -10.0f};
	BOOST_REQUIRE(fixture.builder.build(fixture.scene, hooks));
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

BOOST_AUTO_TEST_SUITE_END()

} // namespace
