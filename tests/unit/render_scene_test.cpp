#include <boost/test/unit_test.hpp>

#include <array>
#include <cmath>

#include "eos/core/math.h"
#include "eos/render/renderer.h"
#include "eos/render/scene_extractor.h"
#include "eos/world/camera.h"
#include "eos/world/scene.h"

namespace {

using eos::Entity;
using eos::render::ForwardSortKey;
using eos::render::forwardSortLess;
using eos::render::kOpaqueDepthBuckets;
using eos::render::offsetOrderValue;
using eos::render::opaqueDepthBucket;
using eos::render::opaqueLess;
using eos::render::SortKey;
using eos::render::transparentLess;

BOOST_AUTO_TEST_SUITE(render_scene_suite)

BOOST_AUTO_TEST_CASE(entity_generations_reuse_slots) {
	eos::world::EntityManager entities;
	const Entity first = entities.create();
	BOOST_CHECK(entities.valid(first));
	BOOST_CHECK_EQUAL(entities.size(), 1u);

	entities.destroy(first);
	BOOST_CHECK(!entities.valid(first));

	const Entity second = entities.create();
	BOOST_CHECK(entities.valid(second));
	BOOST_CHECK_EQUAL(second.index, first.index);
	BOOST_CHECK_NE(second.generation, first.generation);
	BOOST_CHECK(!entities.valid(first));
}

BOOST_AUTO_TEST_CASE(transform_hierarchy_updates_and_rejects_cycles) {
	eos::world::TransformManager transforms;
	const Entity parent{0, 1};
	const Entity child{1, 1};
	transforms.setLocal(parent, eos::math::translationMatrix({1.0f, 0.0f, 0.0f}));
	transforms.setLocal(child, eos::math::translationMatrix({0.0f, 2.0f, 0.0f}));
	transforms.setParent(child, parent);

	const eos::math::Vec3f first = eos::math::transformPointAffine(transforms.world(child), {0.0f, 0.0f, 0.0f});
	BOOST_CHECK_CLOSE(first.x, 1.0f, 0.01f);
	BOOST_CHECK_CLOSE(first.y, 2.0f, 0.01f);

	// Moving the parent must invalidate the cached child world matrix.
	transforms.setLocal(parent, eos::math::translationMatrix({3.0f, 0.0f, 0.0f}));
	const eos::math::Vec3f second = eos::math::transformPointAffine(transforms.world(child), {0.0f, 0.0f, 0.0f});
	BOOST_CHECK_CLOSE(second.x, 3.0f, 0.01f);
	BOOST_CHECK_CLOSE(second.y, 2.0f, 0.01f);

	// A cycle is rejected, so the hierarchy stays finite and the old parent
	// relationship is preserved.
	transforms.setParent(parent, child);
	BOOST_CHECK(!transforms.parent(parent));
	BOOST_CHECK(transforms.parent(child) == parent);
	const eos::math::Mat4f cyclic = transforms.world(child);
	BOOST_CHECK(std::isfinite(cyclic(3, 0)));
	BOOST_CHECK_CLOSE(cyclic(3, 0), 3.0f, 0.01f);
	BOOST_CHECK_CLOSE(cyclic(3, 1), 2.0f, 0.01f);
}

BOOST_AUTO_TEST_CASE(transform_dirty_flags_recompute_only_affected_nodes) {
	eos::world::TransformManager transforms;
	const Entity parent{0, 1};
	const Entity child{1, 1};
	const Entity other{2, 1};
	transforms.setLocal(parent, eos::math::translationMatrix({1.0f, 0.0f, 0.0f}));
	transforms.setLocal(child, eos::math::translationMatrix({0.0f, 2.0f, 0.0f}));
	transforms.setLocal(other, eos::math::translationMatrix({0.0f, 0.0f, 4.0f}));
	transforms.setParent(child, parent);
	(void)transforms.world(child);

	BOOST_CHECK_EQUAL(transforms.dirtyCount(), 0u);
	const std::size_t initial = transforms.lastUpdatedCount();
	BOOST_CHECK_EQUAL(initial, 3u);

	// Writing the same local matrix is a no-op and does not schedule work.
	transforms.setLocal(child, eos::math::translationMatrix({0.0f, 2.0f, 0.0f}));
	BOOST_CHECK_EQUAL(transforms.dirtyCount(), 0u);
	transforms.update();
	BOOST_CHECK_EQUAL(transforms.lastUpdatedCount(), 0u);

	// A child move recomputes only the child, not its parent or sibling.
	transforms.setLocal(child, eos::math::translationMatrix({0.0f, 3.0f, 0.0f}));
	BOOST_CHECK_EQUAL(transforms.dirtyCount(), 1u);
	transforms.update();
	BOOST_CHECK_EQUAL(transforms.lastUpdatedCount(), 1u);

	// A parent move propagates through the dirty child without touching the
	// unrelated branch.
	transforms.setLocal(parent, eos::math::translationMatrix({5.0f, 0.0f, 0.0f}));
	BOOST_CHECK_EQUAL(transforms.dirtyCount(), 1u);
	transforms.update();
	BOOST_CHECK_EQUAL(transforms.lastUpdatedCount(), 2u);

	const eos::math::Vec3f moved = eos::math::transformPointAffine(transforms.world(child), {0.0f, 0.0f, 0.0f});
	BOOST_CHECK_CLOSE(moved.x, 5.0f, 0.01f);
	BOOST_CHECK_CLOSE(moved.y, 3.0f, 0.01f);
	const eos::math::Vec3f sibling = eos::math::transformPointAffine(transforms.world(other), {0.0f, 0.0f, 0.0f});
	BOOST_CHECK_CLOSE(sibling.z, 4.0f, 0.01f);
}

BOOST_AUTO_TEST_CASE(sort_depth_follows_the_active_camera) {
	const eos::math::AABB bounds{{-1.0f, -1.0f, -1.0f}, {1.0f, 1.0f, 1.0f}};
	const eos::math::Mat4f transform = eos::math::translationMatrix({0.0f, 0.0f, -5.0f});

	BOOST_CHECK_CLOSE(eos::render::sortDepth(bounds, transform, {0.0f, 0.0f, 10.0f}), 15.0f, 0.01f);
	BOOST_CHECK_CLOSE(eos::render::sortDepth(bounds, transform, {0.0f, 0.0f, 20.0f}), 25.0f, 0.01f);

	// A bounds-less mesh falls back to its transformed origin.
	BOOST_CHECK_CLOSE(eos::render::sortDepth(eos::math::AABB::empty(), transform, {0.0f, 0.0f, 10.0f}), 15.0f, 0.01f);
}

BOOST_AUTO_TEST_CASE(scene_owns_camera_and_environment) {
	eos::world::Scene first;
	eos::world::Scene second;
	first.camera.position = {1.0f, 2.0f, 3.0f};
	first.lights.keyLight().direction = {0.0f, 0.0f, 1.0f};
	first.lights.keyLight().color = {0.5f, 0.25f, 0.125f};
	first.lights.keyLight().illuminance = 1234.0f;
	first.lights.setAmbientFraction(0.25f);

	BOOST_CHECK_CLOSE(second.camera.position.z, 5.0f, 0.01f);
	BOOST_CHECK_CLOSE(second.lights.keyLight().illuminance, 100000.0f, 0.01f);
	BOOST_CHECK_CLOSE(second.lights.ambientFraction(), 0.05f, 0.01f);

	first.clear();
	BOOST_CHECK_CLOSE(first.lights.keyLight().illuminance, 1234.0f, 0.01f);
	BOOST_CHECK_CLOSE(first.lights.ambientFraction(), 0.25f, 0.01f);

	first.lights.setAmbientFraction(-2.0f);
	BOOST_CHECK_EQUAL(first.lights.ambientFraction(), 0.0f);
}

BOOST_AUTO_TEST_CASE(renderable_components) {
	eos::world::RenderableManager renderables;
	const Entity entity{0, 1};
	const eos::render::MeshHandle mesh{2, 1};
	const eos::render::MaterialHandle material{3, 1};
	renderables.add(entity, {.mesh = mesh, .material = material, .queue = 4, .priority = 5, .visible = false});

	const eos::world::Renderable* renderable = renderables.get(entity);
	BOOST_REQUIRE(renderable != nullptr);
	BOOST_CHECK(renderable->mesh == mesh);
	BOOST_CHECK(renderable->material == material);
	BOOST_CHECK_EQUAL(renderable->queue, 4u);
	BOOST_CHECK_EQUAL(renderable->priority, 5u);
	BOOST_CHECK(!renderable->visible);
	BOOST_CHECK_EQUAL(renderables.size(), 1u);

	renderables.remove(entity);
	BOOST_CHECK(renderables.get(entity) == nullptr);
	BOOST_CHECK_EQUAL(renderables.size(), 0u);
}

BOOST_AUTO_TEST_CASE(opaque_sort_ordering) {
	const auto key =
		[](uint32_t queue, uint32_t priority, uint64_t pipeline, uint32_t material, uint32_t mesh, float depth) {
			const uint32_t bucket = depth >= 15.0f ? 1u : 0u;
			return SortKey{queue, priority, pipeline, material, mesh, bucket, depth};
		};
	// Queue dominates; a material queue above 255 is representable.
	BOOST_CHECK(opaqueLess(key(0, 0, 0, 0, 0, 100.0f), key(1, 0, 0, 0, 0, 0.0f)));
	BOOST_CHECK(opaqueLess(key(2000, 0, 0, 0, 0, 0.0f), key(2001, 0, 0, 0, 0, 0.0f)));
	// Higher priorities sort first.
	BOOST_CHECK(opaqueLess(key(0, 5, 0, 0, 0, 0.0f), key(0, 1, 0, 0, 0, 0.0f)));
	// Pipeline grouping.
	BOOST_CHECK(opaqueLess(key(0, 0, 1, 0, 0, 0.0f), key(0, 0, 2, 0, 0, 0.0f)));
	// Material and mesh grouping.
	BOOST_CHECK(opaqueLess(key(0, 0, 0, 1, 0, 0.0f), key(0, 0, 0, 2, 0, 0.0f)));
	BOOST_CHECK(opaqueLess(key(0, 0, 0, 1, 1, 0.0f), key(0, 0, 0, 1, 2, 0.0f)));
	// Mesh grouping precedes the coarse depth bucket.
	BOOST_CHECK(opaqueLess(key(0, 0, 0, 0, 1, 20.0f), key(0, 0, 0, 0, 2, 10.0f)));
	// Coarse front-to-back depth bucket within one mesh.
	BOOST_CHECK(opaqueLess(key(0, 0, 0, 0, 0, 10.0f), key(0, 0, 0, 0, 0, 20.0f)));
	BOOST_CHECK_EQUAL(opaqueDepthBucket(0.05f, 0.1f, 100.0f), 0u);
	BOOST_CHECK_EQUAL(opaqueDepthBucket(1000.0f, 0.1f, 100.0f), kOpaqueDepthBuckets - 1u);
	uint32_t previous = 0;
	for (float depth : {0.2f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f, 25.0f, 80.0f}) {
		const uint32_t bucket = opaqueDepthBucket(depth, 0.1f, 100.0f);
		BOOST_CHECK_GE(bucket, previous);
		BOOST_CHECK_LT(bucket, kOpaqueDepthBuckets);
		previous = bucket;
	}
}

BOOST_AUTO_TEST_CASE(transparent_sort_ordering) {
	const auto key =
		[](uint32_t queue, uint32_t priority, uint32_t pipeline, float depth, uint32_t material, uint32_t mesh) {
			return SortKey{queue, priority, pipeline, material, mesh, 0, depth};
		};
	// Queue and priority dominate.
	BOOST_CHECK(transparentLess(key(0, 0, 0, 100.0f, 0, 0), key(1, 0, 0, 0.0f, 0, 0)));
	BOOST_CHECK(transparentLess(key(0, 5, 0, 0.0f, 0, 0), key(0, 1, 0, 0.0f, 0, 0)));
	// Back-to-front: the farther object sorts first.
	BOOST_CHECK(transparentLess(key(0, 0, 0, 100.0f, 0, 0), key(0, 0, 0, 50.0f, 0, 0)));
	// Depth dominates pipeline, material and mesh.
	BOOST_CHECK(transparentLess(key(0, 0, 9, 100.0f, 5, 5), key(0, 0, 0, 50.0f, 0, 0)));
	// Pipeline, material and mesh are tie-breakers at equal depth.
	BOOST_CHECK(transparentLess(key(0, 0, 1, 100.0f, 0, 0), key(0, 0, 2, 100.0f, 0, 0)));
	BOOST_CHECK(transparentLess(key(0, 0, 0, 100.0f, 1, 0), key(0, 0, 0, 100.0f, 2, 0)));
	BOOST_CHECK(transparentLess(key(0, 0, 0, 100.0f, 1, 1), key(0, 0, 0, 100.0f, 1, 2)));
}

BOOST_AUTO_TEST_CASE(forward_sort_keeps_item_queues_and_interleaves_outlines) {
	const auto key =
		[](uint32_t queue, uint32_t priority, float depth, uint32_t item, uint32_t pass, bool transparent) {
			return ForwardSortKey{queue, priority, depth, item, pass, transparent};
		};

	// Authored transparent queue offsets are not flattened to 3000.
	BOOST_CHECK(forwardSortLess(key(2990, 0, 10.0f, 1, 0, true), key(3000, 0, 10.0f, 2, 0, true)));
	BOOST_CHECK(forwardSortLess(key(3000, 0, 10.0f, 2, 0, true), key(3100, 0, 10.0f, 3, 0, true)));

	// Per-renderable overrides move a draw across queues.
	BOOST_CHECK(forwardSortLess(key(2100, 0, 10.0f, 1, 0, false), key(2000, 0, 10.0f, 2, 0, false)) == false);
	BOOST_CHECK(forwardSortLess(key(2000, 0, 10.0f, 2, 0, false), key(2100, 0, 10.0f, 1, 0, false)));

	// Transparent order is back-to-front, then item, then pass. An object's
	// outline follows its own surface.
	BOOST_CHECK(forwardSortLess(key(3000, 0, 20.0f, 1, 0, true), key(3000, 0, 10.0f, 2, 0, true)));
	BOOST_CHECK(forwardSortLess(key(3000, 0, 10.0f, 1, 0, true), key(3000, 0, 10.0f, 1, 1, true)));
	BOOST_CHECK(forwardSortLess(key(3000, 0, 10.0f, 1, 1, true), key(3000, 0, 10.0f, 2, 0, true)));

	// Opaque stays ahead of transparent at the same queue.
	BOOST_CHECK(forwardSortLess(key(3000, 0, 10.0f, 1, 0, false), key(3000, 0, 20.0f, 2, 0, true)));
}

BOOST_AUTO_TEST_CASE(pass_offsets_survive_renderable_queue_overrides) {
	const auto key = [](uint32_t queue, uint32_t priority, uint32_t item, uint32_t pass, bool transparent) {
		return ForwardSortKey{queue, priority, 10.0f, item, pass, transparent};
	};

	// Override 2000 on both objects. The eyebrow pass keeps its +500 offset, so
	// it still draws after the overridden hair forward pass at 2100.
	const uint32_t hair = offsetOrderValue(2100, 2000, 2000);
	const uint32_t eyebrow = offsetOrderValue(2000, 2500, 2000);
	BOOST_CHECK_EQUAL(hair, 2100u);
	BOOST_CHECK_EQUAL(eyebrow, 2500u);
	BOOST_CHECK(offsetOrderValue(2000, 2450, 2000) == 2450u);
	BOOST_CHECK(forwardSortLess(key(hair, 0, 1, 0, true), key(eyebrow, 0, 2, 1, false)));

	// Priority overrides shift by the same per-pass delta.
	BOOST_CHECK_EQUAL(offsetOrderValue(5, 7, 2), 10u);
	BOOST_CHECK_EQUAL(offsetOrderValue(0, 0, 5), 0u);

	// Queue order is global; blend mode only breaks ties.
	BOOST_CHECK(forwardSortLess(key(2000, 0, 1, 0, false), key(3000, 0, 2, 0, true)));
}

BOOST_AUTO_TEST_CASE(scene_builds_visible_items) {
	eos::world::Scene scene;
	scene.camera.position = {0.0f, 0.0f, 10.0f};

	const Entity nearEntity = scene.create();
	const Entity farEntity = scene.create();
	const Entity hiddenEntity = scene.create();
	scene.transforms().setLocal(nearEntity, eos::math::translationMatrix({0.0f, 0.0f, 9.0f}));
	scene.transforms().setLocal(farEntity, eos::math::translationMatrix({0.0f, 0.0f, -10.0f}));
	scene.transforms().setLocal(hiddenEntity, eos::math::translationMatrix({0.0f, 0.0f, 0.0f}));
	const eos::render::MeshHandle mesh{0, 1};
	const eos::render::MaterialHandle material{0, 1};
	scene.renderables().add(nearEntity, {.mesh = mesh, .material = material, .stencilReference = 7});
	scene.renderables().add(farEntity, {.mesh = mesh, .material = material});
	scene.renderables().add(hiddenEntity, {.mesh = mesh, .material = material, .visible = false});

	eos::render::SceneExtractor extractor;
	const std::span<const eos::render::RenderItem> items = extractor.extract(scene);
	BOOST_REQUIRE_EQUAL(items.size(), 2u);
	BOOST_CHECK_EQUAL(items[0].objectId, nearEntity.index + 1);
	BOOST_CHECK_EQUAL(items[1].objectId, farEntity.index + 1);
	// Scene no longer sorts or measures depth; the renderer does both.
	BOOST_CHECK_EQUAL(items[0].queue, UINT32_MAX);
	BOOST_CHECK_EQUAL(items[0].priority, UINT32_MAX);
	BOOST_CHECK_EQUAL(items[0].stencilReference, 7u);

	scene.destroy(nearEntity);
	BOOST_CHECK(scene.renderables().get(nearEntity) == nullptr);
	BOOST_CHECK(!scene.entities().valid(nearEntity));
	BOOST_CHECK_EQUAL(extractor.extract(scene).size(), 1u);
}

BOOST_AUTO_TEST_CASE(skinned_bounds_cache_keys_by_skin_and_mesh) {
	eos::render::SkinnedBoundsCache cache;
	const std::array<eos::math::Mat4f, 1> palette = {eos::math::translationMatrix({10.0f, 0.0f, 0.0f})};
	const eos::math::AABB small{{0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}};
	const eos::math::AABB large{{0.0f, 0.0f, 0.0f}, {2.0f, 2.0f, 2.0f}};
	cache.advanceFrame();
	const eos::math::AABB first = cache.query(1, 11, small, palette);
	const eos::math::AABB second = cache.query(1, 12, large, palette);
	BOOST_CHECK_CLOSE(first.center().x, 10.5f, 0.001f);
	BOOST_CHECK_CLOSE(second.center().x, 11.0f, 0.001f);
	BOOST_CHECK_CLOSE(second.extents().x, 1.0f, 0.001f);

	const std::array<eos::math::Mat4f, 1> moved = {eos::math::translationMatrix({20.0f, 0.0f, 0.0f})};
	cache.advanceFrame();
	const eos::math::AABB refreshed = cache.query(1, 11, small, moved);
	BOOST_CHECK_CLOSE(refreshed.center().x, 20.5f, 0.001f);
}

BOOST_AUTO_TEST_CASE(vertex_clip_position_invariant_detection) {
	BOOST_CHECK(
		eos::render::hasInvariantClipPosition("struct Out { @invariant @builtin(position) position : vec4<f32>, };\n"));
	BOOST_CHECK(
		eos::render::hasInvariantClipPosition(
			"struct Out { @invariant\n@builtin( position ) position : vec4<f32>, };\n"));
	BOOST_CHECK(
		eos::render::hasInvariantClipPosition("struct Out { @builtin(position) @invariant position : vec4<f32>, };\n"));
	BOOST_CHECK(!eos::render::hasInvariantClipPosition("struct Out { @builtin(position) position : vec4<f32>, };\n"));
	BOOST_CHECK(!eos::render::hasInvariantClipPosition(
		"struct Out { @invariant @builtin(position) position : vec4<f32>, @builtin(position) other : vec4<f32>, };\n"));
	BOOST_CHECK(!eos::render::hasInvariantClipPosition("fn vsMain() -> vec4<f32> { return vec4<f32>(); }\n"));
}

BOOST_AUTO_TEST_CASE(frustum_side_padding_accepts_ndc_offsets_beyond_the_planes) {
	eos::world::Camera camera;
	camera.position = {0.0f, 0.0f, 10.0f};
	camera.target = {0.0f, 0.0f, 0.0f};
	const eos::math::Mat4f viewProj = camera.viewProjection(1.0f);
	const eos::math::AABB box{{7.0f, -0.5f, -0.5f}, {8.0f, 0.5f, 0.5f}};
	const eos::math::Frustum base = eos::math::Frustum::fromViewProj(viewProj);
	BOOST_CHECK(!base.intersects(box));
	const eos::math::Frustum expanded = eos::math::Frustum::fromViewProjExpanded(viewProj, 0.5f, 0.5f);
	BOOST_CHECK(expanded.intersects(box));
	// Near/far planes are unchanged by lateral expansion.
	const eos::math::AABB behind{{-0.5f, -0.5f, 12.0f}, {0.5f, 0.5f, 13.0f}};
	BOOST_CHECK(!expanded.intersects(behind));
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
