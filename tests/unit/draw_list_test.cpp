#include <boost/test/unit_test.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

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
	std::vector<eos::world::Entity> entities;
};

std::unique_ptr<SceneData> makeScene(uint32_t objectCount) {
	auto data = std::make_unique<SceneData>();
	data->scene.camera.position = {0.0f, 0.0f, 10.0f};
	data->scene.camera.target = {0.0f, 0.0f, 0.0f};
	for (uint32_t index = 0; index < objectCount; ++index) {
		const eos::world::Entity entity = data->scene.create();
		data->entities.push_back(entity);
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
	// The two dynamic items still occupy the per-frame segment after the
	// static one. Coarse depth buckets mean equal-bucket items may retain their
	// input order.
	const DrawListEntry* dynamicFirstAfter = fixture.find(4);
	const DrawListEntry* dynamicSecondAfter = fixture.find(5);
	BOOST_REQUIRE(dynamicFirstAfter != nullptr);
	BOOST_REQUIRE(dynamicSecondAfter != nullptr);
	BOOST_CHECK_GE(dynamicFirstAfter->instanceIndex, fixture.builder.staticInstanceCount());
	BOOST_CHECK_GE(dynamicSecondAfter->instanceIndex, fixture.builder.staticInstanceCount());
	BOOST_CHECK_LT(dynamicFirstAfter->instanceIndex, fixture.builder.instanceCount());
	BOOST_CHECK_LT(dynamicSecondAfter->instanceIndex, fixture.builder.instanceCount());
	BOOST_CHECK_NE(dynamicFirstAfter->instanceIndex, dynamicSecondAfter->instanceIndex);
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

	// The removed object's static slot is now unmapped and must never be
	// bridged into a draw span (that would paint instance slot 0 in its place).
	uint32_t drawnInstances = 0;
	bool spansRemovedSlot = false;
	for (const eos::render::ForwardDraw& draw : fixture.builder.forwardDraws()) {
		drawnInstances += draw.batch.instanceCount;
		if (draw.batch.firstInstance <= 1u && draw.batch.firstInstance + draw.batch.instanceCount > 1u) {
			spansRemovedSlot = true;
		}
	}
	BOOST_CHECK_EQUAL(drawnInstances, 4u);
	BOOST_CHECK(!spansRemovedSlot);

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

BOOST_AUTO_TEST_CASE(camera_frustum_culling_rejects_behind_far_and_keeps_straddling) {
	DrawListFixture fixture(5);
	// Object 1 stays visible in front of the camera, 2 is behind it, 3 is
	// beyond the requested draw distance, 4 straddles the right frustum plane,
	// and 5 remains visible.
	fixture.sceneData->scene.transforms().setLocal(
		fixture.sceneData->entities[1], eos::math::translationMatrix({0.0f, 0.0f, 12.0f}));
	fixture.sceneData->scene.transforms().setLocal(
		fixture.sceneData->entities[2], eos::math::translationMatrix({0.0f, 0.0f, -100.0f}));
	fixture.sceneData->scene.transforms().setLocal(
		fixture.sceneData->entities[3], eos::math::translationMatrix({5.9f, 0.0f, 0.0f}));
	// Object 5 sits fully outside the right plane but receives an outline pad
	// large enough to reach back into the frustum.
	fixture.sceneData->scene.transforms().setLocal(
		fixture.sceneData->entities[4], eos::math::translationMatrix({7.5f, 0.0f, 0.0f}));

	DrawListResolver hooks = fixture.resolver();
	hooks.cullPadding = [](const DrawListEntry& entry) { return entry.item.objectId == 5 ? 2.0f : 0.0f; };
	BOOST_REQUIRE(fixture.build(hooks));
	BOOST_CHECK_EQUAL(fixture.builder.stats().culledItems, 0u);
	fixture.builder.cull(fixture.sceneData->scene.camera, 1.0f, 50.0f);
	BOOST_CHECK(!fixture.find(2)->inView);
	BOOST_CHECK(!fixture.find(3)->inView);
	BOOST_CHECK(fixture.find(1)->inView);
	BOOST_CHECK(fixture.find(4)->inView);
	BOOST_CHECK(fixture.find(5)->inView);
	BOOST_CHECK_EQUAL(fixture.builder.stats().culledItems, 2u);

	fixture.builder.sort();
	fixture.builder.batch();
	uint32_t instances = 0;
	for (const auto& batch : fixture.builder.forwardDraws())
		instances += batch.batch.instanceCount;
	BOOST_CHECK_GE(instances, 3u);
	BOOST_CHECK_LE(instances, 5u);

	// Removing the draw distance keeps the far object, leaving only the item
	// behind the camera culled.
	fixture.builder.cull(fixture.sceneData->scene.camera, 1.0f, 0.0f);
	BOOST_CHECK(fixture.find(3)->inView);
	BOOST_CHECK(!fixture.find(2)->inView);
	BOOST_CHECK_EQUAL(fixture.builder.stats().culledItems, 1u);
}

BOOST_AUTO_TEST_CASE(shadow_cascade_culling_draws_caster_only_in_matching_cascades) {
	DrawListFixture fixture(1);
	eos::world::Camera& camera = fixture.sceneData->scene.camera;
	camera.position = {0.0f, 0.0f, 10.0f};
	camera.target = {0.0f, 0.0f, 0.0f};
	camera.fovYRadians = eos::math::radians(45.0f);
	camera.nearPlane = 0.1f;
	camera.shadowDistance = 50.0f;
	const eos::world::DirectionalLight light{
		eos::math::normalize(eos::math::Vec3f{0.4f, 0.8f, 0.5f}), {1.0f, 1.0f, 1.0f}, 100000.0f};
	const eos::render::ShadowCascades cascades =
		eos::render::computeShadowCascades(camera, light, 1.0f, eos::render::kShadowCascadeCount, 1024);
	// Place a caster analytically midway between cascade split 1 and split 2
	// along the view axis. Its expected cascade set is written literally rather
	// than discovered through the slice test.
	const auto splits =
		eos::render::cascadeSplitDistances(camera.nearPlane, camera.shadowDistance, eos::render::kShadowCascadeCount);
	// Slightly in front of split 2 so cascade 1's enlarged light-space sphere
	// no longer overlaps the caster, while cascade 2 and the larger cascade 3
	// still do.
	const float distance = splits[2] - 1.0f;
	const eos::math::Vec3f viewForward = eos::math::normalize(camera.target - camera.position);
	const eos::math::Vec3f casterCenter = camera.position + viewForward * distance;
	const eos::math::AABB chosen{
		casterCenter - eos::math::Vec3f{0.2f, 0.2f, 0.2f}, casterCenter + eos::math::Vec3f{0.2f, 0.2f, 0.2f}};
	BOOST_CHECK(!eos::render::casterIntersectsCascadeSlice(chosen, cascades.cascades[0]));
	BOOST_CHECK(!eos::render::casterIntersectsCascadeSlice(chosen, cascades.cascades[1]));
	BOOST_CHECK(eos::render::casterIntersectsCascadeSlice(chosen, cascades.cascades[2]));
	BOOST_CHECK(eos::render::casterIntersectsCascadeSlice(chosen, cascades.cascades[3]));
	fixture.sceneData->scene.transforms().setLocal(
		fixture.sceneData->entities[0], eos::math::translationMatrix(chosen.center()));

	DrawListResolver hooks = fixture.resolver();
	hooks.resolveItem = [](const eos::render::RenderItem&, DrawListEntry& entry) -> eos::Result<bool> {
		entry.transparent = false;
		entry.depthWrite = true;
		auto& forward = entry.pass(PassKind::Forward);
		forward.eligible = true;
		forward.pipeline = PipelineRef{1, 1};
		forward.queue = 2000;
		auto& shadow = entry.pass(PassKind::Shadow);
		shadow.eligible = true;
		shadow.pipeline = PipelineRef{2, 1};
		shadow.queue = 2000;
		return true;
	};
	hooks.worldBounds = [&](const eos::render::RenderItem&, const Mesh*) { return chosen; };
	(void)fixture.sceneData->extractor.extract(fixture.sceneData->scene);
	BOOST_REQUIRE(fixture.builder.resolve(
		fixture.sceneData->extractor.items(),
		fixture.sceneData->extractor.camera(),
		fixture.sceneData->scene.id(),
		hooks));
	fixture.builder.sort();
	fixture.builder.batch();
	eos::render::ShadowCameraCull cameraCull;
	cameraCull.initialize(camera, light, 1.0f, camera.shadowDistance);
	std::vector<uint8_t> extrusionHits;
	extrusionHits.reserve(fixture.builder.entries().size());
	for (const DrawListEntry& entry : fixture.builder.entries())
		extrusionHits.push_back(cameraCull.extrusionHits(entry.bounds) ? 1u : 0u);
	fixture.builder.buildShadowBatches(cascades, extrusionHits, true);
	BOOST_CHECK(fixture.builder.shadowBatches(0).empty());
	BOOST_CHECK(fixture.builder.shadowBatches(1).empty());
	BOOST_CHECK(!fixture.builder.shadowBatches(2).empty());
	BOOST_CHECK(!fixture.builder.shadowBatches(3).empty());
	BOOST_CHECK_EQUAL(fixture.builder.stats().culledCastersPerCascade[0], 1u);
	BOOST_CHECK_EQUAL(fixture.builder.stats().culledCastersPerCascade[1], 1u);
	BOOST_CHECK_EQUAL(fixture.builder.stats().culledCastersPerCascade[2], 0u);
	BOOST_CHECK_EQUAL(fixture.builder.stats().culledCastersPerCascade[3], 0u);
	BOOST_CHECK_EQUAL(fixture.builder.stats().culledCasters, 2u);
}

BOOST_AUTO_TEST_CASE(opaque_depth_buckets_keep_instanced_static_batch_in_slot_order) {
	DrawListFixture fixture(4);
	fixture.sceneData->scene.transforms().setLocal(
		fixture.sceneData->entities[0], eos::math::translationMatrix({0.0f, 0.0f, 0.0f}));
	fixture.sceneData->scene.transforms().setLocal(
		fixture.sceneData->entities[1], eos::math::translationMatrix({0.0f, 0.0f, -30.0f}));
	fixture.sceneData->scene.transforms().setLocal(
		fixture.sceneData->entities[2], eos::math::translationMatrix({0.0f, 0.0f, -1.0f}));
	fixture.sceneData->scene.transforms().setLocal(
		fixture.sceneData->entities[3], eos::math::translationMatrix({0.0f, 0.0f, -10.0f}));
	DrawListResolver hooks = fixture.resolver();
	hooks.isStatic = [](const eos::render::RenderItem&, const Mesh*) { return true; };
	BOOST_REQUIRE(fixture.build(hooks));
	BOOST_REQUIRE_EQUAL(fixture.builder.forwardDraws().size(), 1u);
	const eos::render::ForwardDraw& draw = fixture.builder.forwardDraws().front();
	BOOST_CHECK_EQUAL(draw.batch.firstInstance, 0u);
	BOOST_CHECK_EQUAL(draw.batch.instanceCount, 4u);
	for (uint32_t id = 1; id <= 4; ++id) {
		const DrawListEntry* entry = fixture.find(id);
		BOOST_REQUIRE(entry != nullptr);
		BOOST_CHECK_EQUAL(entry->instanceIndex, id - 1);
	}
}

BOOST_AUTO_TEST_CASE(prepass_batches_can_be_skipped_when_edges_are_inactive) {
	DrawListFixture fixture(3);
	DrawListResolver hooks = fixture.resolver();
	hooks.resolveItem = [](const eos::render::RenderItem&, DrawListEntry& entry) -> eos::Result<bool> {
		auto& forward = entry.pass(PassKind::Forward);
		forward.eligible = true;
		forward.pipeline = PipelineRef{1, 1};
		forward.queue = 2000;
		auto& prepass = entry.pass(PassKind::Prepass);
		prepass.eligible = true;
		prepass.pipeline = PipelineRef{3, 1};
		return true;
	};
	(void)fixture.sceneData->extractor.extract(fixture.sceneData->scene);
	BOOST_REQUIRE(fixture.builder.resolve(
		fixture.sceneData->extractor.items(),
		fixture.sceneData->extractor.camera(),
		fixture.sceneData->scene.id(),
		hooks));
	fixture.builder.sort();
	fixture.builder.batch(false);
	BOOST_CHECK(fixture.builder.prepassBatches().empty());
	fixture.builder.batch(true);
	BOOST_CHECK(!fixture.builder.prepassBatches().empty());
}

BOOST_AUTO_TEST_CASE(screen_space_outline_padding_expands_the_frustum_sides) {
	DrawListFixture fixture(1);
	fixture.sceneData->scene.transforms().setLocal(
		fixture.sceneData->entities[0], eos::math::translationMatrix({7.5f, 0.0f, 0.0f}));
	const auto buildWithPad = [&](float pad) {
		DrawListResolver hooks = fixture.resolver();
		hooks.resolveItem = [pad](const eos::render::RenderItem&, DrawListEntry& entry) -> eos::Result<bool> {
			entry.transparent = false;
			entry.depthWrite = true;
			auto& forward = entry.pass(PassKind::Forward);
			forward.eligible = true;
			forward.featureMask = 0;
			forward.pipeline = PipelineRef{1, 1};
			forward.queue = 2000;
			forward.priority = 0;
			entry.cullNdcPadding = pad;
			return true;
		};
		return fixture.build(hooks);
	};
	// The cube sits outside the right frustum plane at z=0 (NDC x ~1.2).
	BOOST_REQUIRE(buildWithPad(0.1f));
	fixture.builder.cull(fixture.sceneData->scene.camera, 1.0f, 50.0f);
	BOOST_REQUIRE(fixture.find(1) != nullptr);
	BOOST_CHECK(!fixture.find(1)->inView);

	BOOST_REQUIRE(buildWithPad(0.5f));
	fixture.builder.cull(fixture.sceneData->scene.camera, 1.0f, 50.0f);
	BOOST_REQUIRE(fixture.find(1) != nullptr);
	BOOST_CHECK(fixture.find(1)->inView);
}

BOOST_AUTO_TEST_CASE(shadow_bridging_is_limited_by_index_count) {
	DrawListFixture fixture(12);
	Mesh mesh;
	DrawListResolver hooks = fixture.resolver();
	hooks.isStatic = [](const eos::render::RenderItem&, const Mesh*) { return true; };
	hooks.resolveItem = [&mesh](const eos::render::RenderItem&, DrawListEntry& entry) -> eos::Result<bool> {
		entry.mesh = &mesh;
		entry.transparent = false;
		entry.depthWrite = true;
		auto& forward = entry.pass(PassKind::Forward);
		forward.eligible = true;
		forward.pipeline = PipelineRef{1, 1};
		forward.queue = 2000;
		auto& shadow = entry.pass(PassKind::Shadow);
		shadow.eligible = true;
		shadow.pipeline = PipelineRef{2, 1};
		shadow.queue = 2000;
		return true;
	};
	eos::render::ShadowCascades cascades;
	cascades.count = 1;
	cascades.mapSize = 1024;
	cascades.cascades[0].lightViewProjection =
		eos::math::orthographicReverseZ(-100.0f, 100.0f, -100.0f, 100.0f, -100.0f, 100.0f);

	const auto check = [&](uint32_t indexCount, size_t expectedBatches) {
		mesh.indexCount = indexCount;
		BOOST_REQUIRE(fixture.build(hooks));
		BOOST_REQUIRE_EQUAL(fixture.builder.entries().size(), 12u);
		std::vector<uint8_t> hits(fixture.builder.entries().size(), 0);
		for (size_t index = 0; index < fixture.builder.entries().size(); ++index) {
			const uint32_t objectId = fixture.builder.entries()[index].item.objectId;
			hits[index] = (objectId == 1u || objectId == 12u) ? 1u : 0u;
		}
		fixture.builder.buildShadowBatches(cascades, hits, true);
		const auto batches = fixture.builder.shadowBatches(0);
		BOOST_CHECK_EQUAL(batches.size(), expectedBatches);
		uint32_t drawn = 0;
		for (const eos::render::Batch& batch : batches) {
			drawn += batch.instanceCount;
			BOOST_CHECK(batch.firstInstance == 0u || batch.firstInstance == 11u);
		}
		if (expectedBatches == 1u) {
			BOOST_CHECK_EQUAL(batches.front().firstInstance, 0u);
			BOOST_CHECK_EQUAL(batches.front().instanceCount, 12u);
		} else {
			BOOST_CHECK_EQUAL(drawn, 2u);
		}
	};
	// Gap of 10 slots: 10 * 36 = 360 indices <= budget, but 10 * 1000 = 10000
	// exceeds it, so the large mesh keeps two draws instead of overdrawing.
	check(36u, 1u);
	check(1000u, 2u);
}

BOOST_AUTO_TEST_CASE(shadow_static_order_rebuilds_when_pipeline_revision_changes) {
	DrawListFixture fixture(2);
	uint64_t firstPipeline = 2;
	uint64_t secondPipeline = 1;
	DrawListResolver hooks = fixture.resolver();
	hooks.isStatic = [](const eos::render::RenderItem&, const Mesh*) { return true; };
	hooks.resolveItem = [&](const eos::render::RenderItem& item, DrawListEntry& entry) -> eos::Result<bool> {
		entry.transparent = false;
		entry.depthWrite = true;
		auto& forward = entry.pass(PassKind::Forward);
		forward.eligible = true;
		forward.pipeline = PipelineRef{1, 1};
		forward.queue = 2000;
		auto& shadow = entry.pass(PassKind::Shadow);
		shadow.eligible = true;
		shadow.pipeline = PipelineRef{static_cast<uint32_t>(item.objectId == 1u ? firstPipeline : secondPipeline), 1};
		shadow.queue = 2000;
		return true;
	};
	eos::render::ShadowCascades cascades;
	cascades.count = 1;
	cascades.mapSize = 1024;
	cascades.cascades[0].lightViewProjection =
		eos::math::orthographicReverseZ(-100.0f, 100.0f, -100.0f, 100.0f, -100.0f, 100.0f);
	const std::array<uint8_t, 2> hits{1u, 1u};

	hooks.pipelineRevision = 1;
	BOOST_REQUIRE(fixture.build(hooks));
	fixture.builder.buildShadowBatches(cascades, hits, true);
	BOOST_REQUIRE_EQUAL(fixture.builder.shadowBatches(0).size(), 2u);
	BOOST_CHECK_EQUAL(fixture.builder.shadowBatches(0)[0].firstInstance, 1u);
	BOOST_CHECK_EQUAL(fixture.builder.shadowBatches(0)[1].firstInstance, 0u);

	std::swap(firstPipeline, secondPipeline);
	hooks.pipelineRevision = 2;
	BOOST_REQUIRE(fixture.build(hooks));
	fixture.builder.buildShadowBatches(cascades, hits, true);
	BOOST_REQUIRE_EQUAL(fixture.builder.shadowBatches(0).size(), 2u);
	BOOST_CHECK_EQUAL(fixture.builder.shadowBatches(0)[0].firstInstance, 0u);
	BOOST_CHECK_EQUAL(fixture.builder.shadowBatches(0)[1].firstInstance, 1u);
}

BOOST_AUTO_TEST_CASE(batch_snapshots_depth_prepass_readiness) {
	DrawListFixture fixture(1);
	DrawListResolver hooks = fixture.resolver();
	hooks.resolveItem = [](const eos::render::RenderItem&, DrawListEntry& entry) -> eos::Result<bool> {
		entry.transparent = false;
		entry.depthWrite = true;
		auto& forward = entry.pass(PassKind::Forward);
		forward.eligible = true;
		forward.pipeline = PipelineRef{1, 1};
		forward.queue = 2000;
		forward.depthPrepassPipeline = PipelineRef{10, 1};
		forward.depthEqualForwardPipeline = PipelineRef{11, 1};
		return true;
	};
	(void)fixture.sceneData->extractor.extract(fixture.sceneData->scene);
	BOOST_REQUIRE(fixture.builder.resolve(
		fixture.sceneData->extractor.items(),
		fixture.sceneData->extractor.camera(),
		fixture.sceneData->scene.id(),
		hooks));
	fixture.builder.sort();
	bool ready = false;
	uint32_t queries = 0;
	const auto predicate = [&](const PipelineRef&, const PipelineRef&) {
		++queries;
		return ready;
	};
	fixture.builder.batch(false, predicate);
	BOOST_REQUIRE_EQUAL(fixture.builder.forwardDraws().size(), 1u);
	BOOST_CHECK(!fixture.builder.forwardDraws().front().batch.depthPrepassActive);
	ready = true;
	fixture.builder.batch(false, predicate);
	BOOST_CHECK(fixture.builder.forwardDraws().front().batch.depthPrepassActive);
	BOOST_CHECK_GT(queries, 0u);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
