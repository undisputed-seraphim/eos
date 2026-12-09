#include <boost/test/unit_test.hpp>

#include <cmath>

#include "eos/core/math.h"
#include "eos/render/scene.h"

namespace {

using eos::Entity;
using eos::render::opaqueLess;
using eos::render::SortKey;
using eos::render::transparentLess;

BOOST_AUTO_TEST_SUITE(render_scene_suite)

BOOST_AUTO_TEST_CASE(entity_generations_reuse_slots) {
	eos::render::EntityManager entities;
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

BOOST_AUTO_TEST_CASE(transform_hierarchy_and_revision_invalidation) {
	eos::render::TransformManager transforms;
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

	// A cycle is cut off by the depth guard instead of recursing forever.
	transforms.setParent(parent, child);
	const eos::math::Mat4f cyclic = transforms.world(child);
	BOOST_CHECK(std::isfinite(cyclic(3, 0)));
}

BOOST_AUTO_TEST_CASE(renderable_components) {
	eos::render::RenderableManager renderables;
	const Entity entity{0, 1};
	renderables.add(entity, {.mesh = 2, .material = 3, .queue = 4, .priority = 5, .visible = false});

	const eos::render::Renderable* renderable = renderables.get(entity);
	BOOST_REQUIRE(renderable != nullptr);
	BOOST_CHECK_EQUAL(renderable->mesh, 2u);
	BOOST_CHECK_EQUAL(renderable->material, 3u);
	BOOST_CHECK_EQUAL(renderable->queue, 4u);
	BOOST_CHECK_EQUAL(renderable->priority, 5u);
	BOOST_CHECK(!renderable->visible);
	BOOST_CHECK_EQUAL(renderables.size(), 1u);

	renderables.remove(entity);
	BOOST_CHECK(renderables.get(entity) == nullptr);
	BOOST_CHECK_EQUAL(renderables.size(), 0u);
}

BOOST_AUTO_TEST_CASE(opaque_sort_ordering) {
	const auto key = [](uint32_t queue, uint32_t priority, uint32_t pipeline, uint32_t material, uint32_t depth) {
		return SortKey{queue, priority, pipeline, material, depth};
	};
	// Queue dominates; a material queue above 255 is representable.
	BOOST_CHECK(opaqueLess(key(0, 0, 0, 0, 100), key(1, 0, 0, 0, 0)));
	BOOST_CHECK(opaqueLess(key(2000, 0, 0, 0, 0), key(2001, 0, 0, 0, 0)));
	// Higher priorities sort first.
	BOOST_CHECK(opaqueLess(key(0, 5, 0, 0, 0), key(0, 1, 0, 0, 0)));
	// Pipeline grouping.
	BOOST_CHECK(opaqueLess(key(0, 0, 1, 0, 0), key(0, 0, 2, 0, 0)));
	// Material grouping.
	BOOST_CHECK(opaqueLess(key(0, 0, 0, 1, 0), key(0, 0, 0, 2, 0)));
	// Front-to-back depth.
	BOOST_CHECK(opaqueLess(key(0, 0, 0, 0, 10), key(0, 0, 0, 0, 20)));
}

BOOST_AUTO_TEST_CASE(transparent_sort_ordering) {
	const auto key = [](uint32_t queue, uint32_t priority, uint32_t pipeline, uint32_t depth, uint32_t material) {
		return SortKey{queue, priority, pipeline, material, depth};
	};
	// Queue, priority and pipeline still dominate.
	BOOST_CHECK(transparentLess(key(0, 0, 0, 100, 0), key(1, 0, 0, 0, 0)));
	BOOST_CHECK(transparentLess(key(0, 5, 0, 0, 0), key(0, 1, 0, 0, 0)));
	BOOST_CHECK(transparentLess(key(0, 0, 1, 0, 0), key(0, 0, 2, 0, 0)));
	// Back-to-front: the farther object sorts first.
	BOOST_CHECK(transparentLess(key(0, 0, 0, 100, 0), key(0, 0, 0, 50, 0)));
	// Depth dominates material within the same pipeline.
	BOOST_CHECK(transparentLess(key(0, 0, 0, 100, 5), key(0, 0, 0, 50, 0)));
}

BOOST_AUTO_TEST_CASE(scene_builds_visible_items_with_depth) {
	eos::render::Scene scene;
	scene.camera.position = {0.0f, 0.0f, 10.0f};

	const Entity nearEntity = scene.create();
	const Entity farEntity = scene.create();
	const Entity hiddenEntity = scene.create();
	scene.transforms().setLocal(nearEntity, eos::math::translationMatrix({0.0f, 0.0f, 9.0f}));
	scene.transforms().setLocal(farEntity, eos::math::translationMatrix({0.0f, 0.0f, -10.0f}));
	scene.transforms().setLocal(hiddenEntity, eos::math::translationMatrix({0.0f, 0.0f, 0.0f}));
	scene.renderables().add(nearEntity, {.mesh = 0, .material = 0});
	scene.renderables().add(farEntity, {.mesh = 0, .material = 0});
	scene.renderables().add(hiddenEntity, {.mesh = 0, .material = 0, .visible = false});

	const std::span<const eos::render::RenderItem> items = scene.buildRenderItems();
	BOOST_REQUIRE_EQUAL(items.size(), 2u);
	BOOST_CHECK_EQUAL(items[0].objectId, nearEntity.index + 1);
	BOOST_CHECK_EQUAL(items[1].objectId, farEntity.index + 1);
	// Scene no longer sorts; it records depth and leaves ordering to the renderer.
	BOOST_CHECK_GT(items[0].depth, 0u);
	BOOST_CHECK_LT(items[0].depth, items[1].depth);
	BOOST_CHECK_EQUAL(items[0].queue, UINT32_MAX);
	BOOST_CHECK_EQUAL(items[0].priority, UINT32_MAX);

	scene.destroy(nearEntity);
	BOOST_CHECK(scene.renderables().get(nearEntity) == nullptr);
	BOOST_CHECK(!scene.entities().valid(nearEntity));
	BOOST_CHECK_EQUAL(scene.buildRenderItems().size(), 1u);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
