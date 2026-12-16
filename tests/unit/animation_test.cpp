#include <boost/test/unit_test.hpp>

#include <array>
#include <vector>

#include "eos/world/animation.h"
#include "eos/world/pose.h"
#include "eos/world/scene.h"

namespace {

BOOST_AUTO_TEST_SUITE(animation_suite)

BOOST_AUTO_TEST_CASE(samples_linear_translation) {
	eos::world::AnimationClip clip;
	eos::world::AnimationSampler sampler;
	sampler.times = {0.0f, 1.0f};
	sampler.values = {0.0f, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f};
	sampler.components = 3;
	clip.samplers.push_back(std::move(sampler));
	clip.channels.push_back({5, 0, eos::world::AnimationPath::Translation});
	clip.duration = 1.0f;

	eos::world::AnimationPlayer player;
	player.setClip(std::move(clip));
	player.setTime(0.5f);
	const auto samples = player.sample();
	BOOST_REQUIRE_EQUAL(samples.size(), 1u);
	BOOST_CHECK_EQUAL(samples[0].node, 5u);
	BOOST_CHECK(samples[0].path == eos::world::AnimationPath::Translation);
	BOOST_CHECK_CLOSE(samples[0].value.x, 5.0f, 0.001f);
}

BOOST_AUTO_TEST_CASE(samples_step_and_loops_time) {
	eos::world::AnimationClip clip;
	eos::world::AnimationSampler sampler;
	sampler.times = {0.0f, 1.0f};
	sampler.values = {0.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.0f};
	sampler.components = 3;
	sampler.interpolation = eos::world::AnimationInterpolation::Step;
	clip.samplers.push_back(std::move(sampler));
	clip.channels.push_back({0, 0, eos::world::AnimationPath::Translation});
	clip.duration = 1.0f;

	eos::world::AnimationPlayer player;
	player.setClip(std::move(clip));
	player.setTime(1.5f);
	BOOST_CHECK_CLOSE(player.time(), 0.5f, 0.001f);
	const auto samples = player.sample();
	BOOST_REQUIRE_EQUAL(samples.size(), 1u);
	BOOST_CHECK_CLOSE(samples[0].value.x, 0.0f, 0.001f);
}

BOOST_AUTO_TEST_CASE(samples_morph_weights_per_target) {
	eos::world::AnimationClip clip;
	eos::world::AnimationSampler sampler;
	sampler.times = {0.0f, 1.0f};
	sampler.values = {0.0f, 1.0f, 1.0f, 0.0f};
	sampler.components = 1;
	sampler.weightCount = 2;
	clip.samplers.push_back(std::move(sampler));
	clip.channels.push_back({3, 0, eos::world::AnimationPath::Weights});
	clip.duration = 1.0f;

	eos::world::AnimationPlayer player;
	player.setClip(std::move(clip));
	player.setTime(0.5f);
	const auto samples = player.sample();
	BOOST_REQUIRE_EQUAL(samples.size(), 1u);
	BOOST_CHECK_EQUAL(samples[0].weightCount, 2u);
	const auto weights = player.weights();
	BOOST_REQUIRE_EQUAL(weights.size(), 2u);
	BOOST_CHECK_CLOSE(weights[0], 0.5f, 0.001f);
	BOOST_CHECK_CLOSE(weights[1], 0.5f, 0.001f);
}

BOOST_AUTO_TEST_CASE(rotation_only_tracks_preserve_translation_and_scale) {
	eos::world::Scene scene;
	const eos::world::Entity node = scene.create();
	const eos::math::Mat4f authored =
		eos::math::compose({1.0f, 2.0f, 3.0f}, eos::math::Quat::identity(), {2.0f, 2.0f, 2.0f});
	scene.transforms().setLocal(node, authored);

	eos::world::AnimationClip clip;
	eos::world::AnimationSampler sampler;
	sampler.times = {0.0f, 1.0f};
	const eos::math::Quat turn = eos::math::fromAxisAngle({0.0f, 0.0f, 1.0f}, eos::math::radians(90.0f));
	sampler.values = {0.0f, 0.0f, 0.0f, 1.0f, turn.x, turn.y, turn.z, turn.w};
	sampler.components = 4;
	sampler.interpolation = eos::world::AnimationInterpolation::Step;
	clip.samplers.push_back(std::move(sampler));
	clip.channels.push_back({0, 0, eos::world::AnimationPath::Rotation});
	clip.duration = 1.0f;

	eos::world::AnimationPlayer player;
	player.setClip(std::move(clip));
	const std::array<eos::world::Entity, 1> nodes = {node};
	eos::world::InstancePose pose;
	pose.bind(scene, nodes);
	player.setTime(0.5f);
	pose.setClipSamples(player.sample(), player.weights());
	BOOST_REQUIRE(pose.apply(scene));
	const eos::math::Mat4f animated = scene.transforms().local(node);
	BOOST_CHECK_CLOSE(animated(3, 0), 1.0f, 0.001f);
	BOOST_CHECK_CLOSE(animated(3, 1), 2.0f, 0.001f);
	BOOST_CHECK_CLOSE(animated(3, 2), 3.0f, 0.001f);
	BOOST_CHECK_CLOSE(
		eos::math::length(eos::math::Vec3f{animated(0, 0), animated(0, 1), animated(0, 2)}), 2.0f, 0.001f);
	BOOST_CHECK_CLOSE(
		eos::math::length(eos::math::Vec3f{animated(1, 0), animated(1, 1), animated(1, 2)}), 2.0f, 0.001f);
}

BOOST_AUTO_TEST_CASE(weights_only_tracks_do_not_touch_node_transforms) {
	eos::world::Scene scene;
	const eos::world::Entity node = scene.create();
	scene.transforms().setLocal(node, eos::math::translationMatrix({4.0f, 5.0f, 6.0f}));
	const eos::world::Entity other = scene.create();
	scene.renderables().add(
		other, {.mesh = {1, 1}, .material = {1, 1}, .morphWeights = std::array<float, 2>{0.25f, 0.75f}});
	scene.transforms().update();

	eos::world::AnimationClip clip;
	eos::world::AnimationSampler sampler;
	sampler.times = {0.0f, 1.0f};
	sampler.values = {0.0f, 1.0f};
	sampler.components = 1;
	sampler.weightCount = 1;
	clip.samplers.push_back(std::move(sampler));
	clip.channels.push_back({0, 0, eos::world::AnimationPath::Weights});
	clip.duration = 1.0f;

	eos::world::AnimationPlayer player;
	player.setClip(std::move(clip));
	const std::array<eos::world::Entity, 1> nodes = {node};
	const std::array<eos::world::MorphTargetBase, 1> targets = {{{0, 0, 0.0f}}};
	const std::vector<std::vector<eos::world::Entity>> renderables = {{}};
	eos::world::InstancePose pose;
	pose.bind(scene, nodes, renderables, targets);
	const uint64_t revision = scene.transforms().revision();
	player.setTime(0.5f);
	pose.setClipSamples(player.sample(), player.weights());
	BOOST_REQUIRE(pose.apply(scene));
	BOOST_CHECK_EQUAL(scene.transforms().revision(), revision);
	BOOST_CHECK_EQUAL(scene.transforms().local(node).data[3 * 4 + 1], 5.0f);
	BOOST_CHECK_EQUAL(player.sample().size(), 1u);
	BOOST_REQUIRE_EQUAL(player.weights().size(), 1u);
	BOOST_CHECK_CLOSE(player.weights()[0], 0.5f, 0.001f);
	const eos::world::Renderable* untouched = scene.renderables().get(other);
	BOOST_REQUIRE(untouched != nullptr);
	BOOST_REQUIRE_EQUAL(untouched->morphWeights.size(), 2u);
	BOOST_CHECK_CLOSE(untouched->morphWeights[0], 0.25f, 0.001f);
	BOOST_CHECK_CLOSE(untouched->morphWeights[1], 0.75f, 0.001f);
}

BOOST_AUTO_TEST_CASE(animation_triggers_skeleton_dirty_updates) {
	eos::world::Scene scene;
	const eos::world::Entity joint = scene.create();
	const std::array<eos::world::SkinJoint, 1> joints = {{
		{joint, eos::math::Mat4f::identity()},
	}};
	const eos::world::Entity owner = scene.create();
	scene.skeletons().add(owner, eos::world::SkinHandle{1, 1}, joints);

	eos::world::AnimationClip clip;
	eos::world::AnimationSampler sampler;
	sampler.times = {0.0f, 1.0f};
	sampler.values = {0.0f, 0.0f, 0.0f, 5.0f, 0.0f, 0.0f};
	sampler.components = 3;
	clip.samplers.push_back(std::move(sampler));
	clip.channels.push_back({0, 0, eos::world::AnimationPath::Translation});
	clip.duration = 1.0f;

	eos::world::AnimationPlayer player;
	player.setClip(std::move(clip));
	player.setTime(0.5f);
	const std::array<eos::world::Entity, 1> nodes = {joint};
	eos::world::InstancePose pose;
	pose.bind(scene, nodes);
	pose.setClipSamples(player.sample(), player.weights());
	BOOST_REQUIRE(pose.apply(scene));
	const auto updates = scene.skeletons().update(scene.transforms());
	BOOST_REQUIRE_EQUAL(updates.size(), 1u);
	BOOST_CHECK_CLOSE(updates[0].palette[0](3, 0), 2.5f, 0.001f);
}

BOOST_AUTO_TEST_CASE(truncated_samplers_do_not_read_past_the_buffer) {
	eos::world::AnimationClip clip;
	eos::world::AnimationSampler vector;
	vector.times = {0.0f, 1.0f};
	vector.values = {0.0f, 1.0f};
	vector.components = 2;
	clip.samplers.push_back(std::move(vector));
	clip.channels.push_back({0, 0, eos::world::AnimationPath::Translation});
	eos::world::AnimationSampler weights;
	weights.times = {0.0f, 1.0f};
	weights.values = {0.5f};
	weights.components = 1;
	weights.weightCount = 2;
	clip.samplers.push_back(std::move(weights));
	clip.channels.push_back({1, 1, eos::world::AnimationPath::Weights});
	clip.duration = 1.0f;

	eos::world::AnimationPlayer player;
	player.setClip(std::move(clip));
	player.setTime(0.5f);
	BOOST_CHECK(player.sample().empty());
	BOOST_CHECK(player.weights().empty());
}

BOOST_AUTO_TEST_CASE(switching_clips_resets_previously_animated_nodes) {
	eos::world::Scene scene;
	const eos::world::Entity first = scene.create();
	const eos::world::Entity second = scene.create();
	scene.transforms().setLocal(first, eos::math::translationMatrix({1.0f, 0.0f, 0.0f}));
	scene.transforms().setLocal(second, eos::math::translationMatrix({0.0f, 2.0f, 0.0f}));

	eos::world::AnimationClip clipA;
	eos::world::AnimationSampler samplerA;
	samplerA.times = {0.0f, 1.0f};
	samplerA.values = {10.0f, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f};
	samplerA.components = 3;
	clipA.samplers.push_back(std::move(samplerA));
	clipA.channels.push_back({0, 0, eos::world::AnimationPath::Translation});
	clipA.duration = 1.0f;

	eos::world::AnimationClip clipB;
	eos::world::AnimationSampler samplerB;
	samplerB.times = {0.0f, 1.0f};
	samplerB.values = {0.0f, 20.0f, 0.0f, 0.0f, 20.0f, 0.0f};
	samplerB.components = 3;
	clipB.samplers.push_back(std::move(samplerB));
	clipB.channels.push_back({1, 0, eos::world::AnimationPath::Translation});
	clipB.duration = 1.0f;

	eos::world::AnimationPlayer player;
	const std::array<eos::world::Entity, 2> nodes = {first, second};
	eos::world::InstancePose pose;
	pose.bind(scene, nodes);
	player.setClip(clipA);
	player.setTime(0.5f);
	pose.setClipSamples(player.sample(), player.weights());
	BOOST_REQUIRE(pose.apply(scene));
	BOOST_CHECK_CLOSE(scene.transforms().local(first)(3, 0), 10.0f, 0.01f);
	BOOST_CHECK_EQUAL(player.lastSamples().size(), 1u);
	scene.transforms().update();
	const uint64_t sampledRevision = scene.transforms().revision();

	player.setClip(clipB);
	player.setTime(0.5f);
	pose.setClipSamples(player.sample(), player.weights());
	BOOST_REQUIRE(pose.apply(scene));
	BOOST_CHECK_CLOSE(scene.transforms().local(first)(3, 0), 1.0f, 0.01f);
	BOOST_CHECK_CLOSE(scene.transforms().local(first)(3, 1), 0.0f, 0.01f);
	BOOST_CHECK_CLOSE(scene.transforms().local(second)(3, 1), 20.0f, 0.01f);
	scene.transforms().update();
	BOOST_CHECK_GT(scene.transforms().revision(), sampledRevision);
	BOOST_CHECK_EQUAL(player.lastSamples().size(), 1u);
	BOOST_CHECK_EQUAL(player.lastSamples()[0].node, 1u);
}

BOOST_AUTO_TEST_CASE(pose_writes_only_touched_renderables) {
	eos::world::Scene scene;
	const eos::world::Entity node = scene.create();
	const eos::world::Entity renderableEntity = scene.create();
	const eos::world::Entity otherEntity = scene.create();
	scene.renderables().add(
		renderableEntity, {.mesh = {1, 1}, .material = {1, 1}, .morphWeights = std::array<float, 1>{0.25f}});
	scene.renderables().add(
		otherEntity, {.mesh = {1, 1}, .material = {1, 1}, .morphWeights = std::array<float, 1>{0.75f}});
	const std::array<eos::world::Entity, 1> nodes = {node};
	const std::vector<std::vector<eos::world::Entity>> renderables = {{renderableEntity}};
	const std::array<eos::world::MorphTargetBase, 1> targets = {{{0, 0, 0.25f}}};
	eos::world::InstancePose pose;
	pose.bind(scene, nodes, renderables, targets);
	pose.setMorph(eos::world::PoseSource::Procedural, 0, 0, 0.5f, true);
	BOOST_REQUIRE(pose.apply(scene));
	const eos::world::Renderable* touched = scene.renderables().get(renderableEntity);
	const eos::world::Renderable* untouched = scene.renderables().get(otherEntity);
	BOOST_REQUIRE(touched != nullptr);
	BOOST_REQUIRE(untouched != nullptr);
	BOOST_REQUIRE_EQUAL(touched->morphWeights.size(), 1u);
	BOOST_CHECK_CLOSE(touched->morphWeights[0], 0.75f, 0.001f);
	BOOST_REQUIRE_EQUAL(untouched->morphWeights.size(), 1u);
	BOOST_CHECK_CLOSE(untouched->morphWeights[0], 0.75f, 0.001f);
}

BOOST_AUTO_TEST_CASE(expressions_apply_binary_and_override_rules) {
	eos::world::Scene scene;
	const eos::world::Entity node = scene.create();
	const eos::world::Entity renderableEntity = scene.create();
	scene.renderables().add(renderableEntity, {.mesh = {1, 1}, .material = {1, 1}});
	const std::array<eos::world::Entity, 1> nodes = {node};
	const std::vector<std::vector<eos::world::Entity>> renderables = {{renderableEntity}};
	const std::array<eos::world::MorphTargetBase, 3> targets = {{{0, 0, 0.0f}, {0, 1, 0.0f}, {0, 2, 0.0f}}};

	eos::world::ExpressionDefinition blink;
	blink.name = "blink";
	blink.preset = true;
	blink.morphBinds.push_back({0, 0, 1.0f});

	eos::world::ExpressionDefinition happy;
	happy.name = "happy";
	happy.preset = true;
	happy.binary = true;
	happy.overrideBlink = eos::world::ExpressionOverride::Blend;
	happy.morphBinds.push_back({0, 1, 1.0f});

	eos::world::ExpressionDefinition relaxed;
	relaxed.name = "relaxed";
	relaxed.preset = true;
	relaxed.overrideLookAt = eos::world::ExpressionOverride::Block;
	relaxed.morphBinds.push_back({0, 2, 1.0f});

	eos::world::ExpressionDefinition lookLeft;
	lookLeft.name = "lookLeft";
	lookLeft.preset = true;
	lookLeft.morphBinds.push_back({0, 0, 0.5f});

	const std::array<eos::world::ExpressionDefinition, 4> definitions = {blink, happy, relaxed, lookLeft};
	eos::world::InstancePose pose;
	pose.bind(scene, nodes, renderables, targets);
	pose.setExpressions(definitions);
	pose.setExpressionWeight("blink", 1.0f);
	pose.setExpressionWeight("happy", 0.4f);
	pose.setExpressionWeight("lookLeft", 0.8f);
	BOOST_REQUIRE(pose.apply(scene));
	BOOST_REQUIRE_EQUAL(pose.resolvedExpressionWeights().size(), 4u);
	// Binary happy snaps 0.4 to 0 and does not blend blink.
	BOOST_CHECK_CLOSE(pose.resolvedExpressionWeights()[0], 1.0f, 0.001f);
	BOOST_CHECK_SMALL(pose.resolvedExpressionWeights()[1], 0.0001f);
	BOOST_CHECK_CLOSE(pose.resolvedExpressionWeights()[3], 0.8f, 0.001f);
	const eos::world::Renderable* renderable = scene.renderables().get(renderableEntity);
	BOOST_REQUIRE(renderable != nullptr);
	BOOST_REQUIRE_EQUAL(renderable->morphWeights.size(), 3u);
	BOOST_CHECK_CLOSE(renderable->morphWeights[0], 1.0f + 0.8f * 0.5f, 0.001f);
	BOOST_CHECK_SMALL(renderable->morphWeights[1], 0.0001f);

	pose.setExpressionWeight("happy", 0.75f);
	pose.setExpressionWeight("relaxed", 0.5f);
	BOOST_REQUIRE(pose.apply(scene));
	// happy blends blink to zero; relaxed blocks lookLeft; both override
	// targets are resolved before morph binds accumulate.
	BOOST_CHECK_SMALL(pose.resolvedExpressionWeights()[0], 0.0001f);
	BOOST_CHECK_CLOSE(pose.resolvedExpressionWeights()[1], 1.0f, 0.001f);
	BOOST_CHECK_CLOSE(pose.resolvedExpressionWeights()[2], 0.5f, 0.001f);
	BOOST_CHECK_SMALL(pose.resolvedExpressionWeights()[3], 0.0001f);
	renderable = scene.renderables().get(renderableEntity);
	BOOST_REQUIRE(renderable != nullptr);
	BOOST_CHECK_SMALL(renderable->morphWeights[0], 0.0001f);
	BOOST_CHECK_CLOSE(renderable->morphWeights[1], 1.0f, 0.001f);
	BOOST_CHECK_CLOSE(renderable->morphWeights[2], 0.5f, 0.001f);
}

class CaptureBinder final : public eos::world::ExpressionMaterialBinder {
public:
	std::vector<eos::world::ResolvedMaterialColorBinding> colors;
	std::vector<eos::world::ResolvedMaterialTextureTransformBinding> transforms;

	eos::Result<void> applyMaterialColor(const eos::world::ResolvedMaterialColorBinding& binding) override {
		colors.push_back(binding);
		return {};
	}
	eos::Result<void>
	applyMaterialTextureTransform(const eos::world::ResolvedMaterialTextureTransformBinding& binding) override {
		transforms.push_back(binding);
		return {};
	}
};

BOOST_AUTO_TEST_CASE(expressions_resolve_material_bindings_for_clones) {
	eos::world::Scene scene;
	const eos::world::Entity node = scene.create();
	const std::array<eos::world::Entity, 1> nodes = {node};
	eos::world::ExpressionDefinition happy;
	happy.name = "happy";
	happy.preset = true;
	happy.binary = true;
	happy.materialColorBinds.push_back({3, "baseColor", {1.0f, 0.5f, 0.25f, 1.0f}, 1.0f});
	happy.materialColorBinds.push_back({3, "shadeColor", {0.25f, 0.5f, 0.75f, 1.0f}, 1.0f});
	happy.textureTransformBinds.push_back(
		{4, "albedoUv", "albedoUvRotSet", {0.25f, 0.0f}, {1.0f, 1.0f}, 0.0f, 2.0f, 1.0f});
	const std::array<eos::world::ExpressionDefinition, 1> definitions = {happy};
	eos::world::InstancePose pose;
	pose.bind(scene, nodes);
	pose.setExpressions(definitions);
	pose.setExpressionWeight("happy", 1.0f);
	CaptureBinder binder;
	BOOST_REQUIRE(pose.apply(scene, &binder));
	BOOST_REQUIRE_EQUAL(binder.colors.size(), 2u);
	BOOST_CHECK_EQUAL(binder.colors[0].material, 3u);
	BOOST_CHECK_EQUAL(binder.colors[0].parameter, "baseColor");
	BOOST_CHECK_CLOSE(binder.colors[0].weight, 1.0f, 0.001f);
	BOOST_CHECK_CLOSE(binder.colors[0].color.y, 0.5f, 0.001f);
	BOOST_REQUIRE_EQUAL(binder.transforms.size(), 1u);
	BOOST_CHECK_EQUAL(binder.transforms[0].material, 4u);
	BOOST_CHECK_EQUAL(binder.transforms[0].uvParameter, "albedoUv");
	BOOST_CHECK_CLOSE(binder.transforms[0].offset.x, 0.25f, 0.001f);
	BOOST_CHECK_CLOSE(binder.transforms[0].scale.x, 1.0f, 0.001f);
	BOOST_CHECK_CLOSE(binder.transforms[0].scale.y, 1.0f, 0.001f);
	BOOST_CHECK_CLOSE(binder.transforms[0].weight, 1.0f, 0.001f);
}

BOOST_AUTO_TEST_CASE(expressions_texture_transform_binds_average_and_step_texcoord) {
	eos::world::Scene scene;
	const eos::world::Entity node = scene.create();
	const std::array<eos::world::Entity, 1> nodes = {node};
	eos::world::ExpressionDefinition uv;
	uv.name = "uv";
	uv.textureTransformBinds.push_back(
		{4, "albedoUv", "albedoUvRotSet", {0.2f, 0.0f}, {2.0f, 2.0f}, 0.4f, 2.0f, 0.25f});
	uv.textureTransformBinds.push_back(
		{4, "albedoUv", "albedoUvRotSet", {0.4f, 0.0f}, {3.0f, 3.0f}, 0.8f, 1.0f, 0.25f});
	const std::array<eos::world::ExpressionDefinition, 1> definitions = {uv};
	eos::world::InstancePose pose;
	pose.bind(scene, nodes);
	pose.setExpressions(definitions);
	pose.setExpressionWeight("uv", 1.0f);
	CaptureBinder binder;
	BOOST_REQUIRE(pose.apply(scene, &binder));
	BOOST_REQUIRE_EQUAL(binder.transforms.size(), 1u);
	const auto& transform = binder.transforms[0];
	BOOST_CHECK_SMALL(transform.weight - 0.5f, 0.0001f);
	BOOST_CHECK_SMALL(transform.offset.x - 0.3f, 0.0001f);
	BOOST_CHECK_SMALL(transform.offset.y, 0.0001f);
	BOOST_CHECK_SMALL(transform.scale.x - 2.5f, 0.0001f);
	BOOST_CHECK_SMALL(transform.scale.y - 2.5f, 0.0001f);
	BOOST_CHECK_SMALL(transform.rotation - 0.6f, 0.0001f);
	BOOST_CHECK_SMALL(transform.texCoord - 1.0f, 0.0001f);
}

BOOST_AUTO_TEST_CASE(bind_preserves_expression_definitions_and_weights) {
	eos::world::Scene scene;
	const eos::world::Entity node = scene.create();
	const std::array<eos::world::Entity, 1> nodes = {node};
	eos::world::ExpressionDefinition def;
	def.name = "prebind";
	def.binary = true;
	const std::array<eos::world::ExpressionDefinition, 1> definitions = {def};
	eos::world::InstancePose pose;
	pose.setExpressions(definitions);
	pose.setExpressionWeight("prebind", 0.75f);
	pose.bind(scene, nodes);
	BOOST_CHECK_EQUAL(pose.expressions().size(), 1u);
	BOOST_CHECK_CLOSE(pose.expressionWeight("prebind"), 0.75f, 0.001f);
	BOOST_REQUIRE(pose.apply(scene));
	BOOST_REQUIRE_EQUAL(pose.resolvedExpressionWeights().size(), 1u);
	BOOST_CHECK_CLOSE(pose.resolvedExpressionWeights()[0], 1.0f, 0.001f);
}

BOOST_AUTO_TEST_CASE(expression_blend_overrides_sum_before_clamping) {
	eos::world::Scene scene;
	const eos::world::Entity node = scene.create();
	const std::array<eos::world::Entity, 1> nodes = {node};
	eos::world::ExpressionDefinition blink;
	blink.name = "blink";
	blink.preset = true;
	eos::world::ExpressionDefinition happy;
	happy.name = "happy";
	happy.preset = true;
	happy.overrideBlink = eos::world::ExpressionOverride::Blend;
	eos::world::ExpressionDefinition sad;
	sad.name = "sad";
	sad.preset = true;
	sad.overrideBlink = eos::world::ExpressionOverride::Blend;
	const std::array<eos::world::ExpressionDefinition, 3> definitions = {blink, happy, sad};
	eos::world::InstancePose pose;
	pose.bind(scene, nodes);
	pose.setExpressions(definitions);
	pose.setExpressionWeight("blink", 1.0f);
	pose.setExpressionWeight("happy", 0.3f);
	pose.setExpressionWeight("sad", 0.4f);
	BOOST_REQUIRE(pose.apply(scene));
	// three-vrm computes max(0, 1 - sum(override amounts)), not a product.
	BOOST_CHECK_CLOSE(pose.resolvedExpressionWeights()[0], 0.3f, 0.001f);
	pose.setExpressionWeight("sad", 0.9f);
	BOOST_REQUIRE(pose.apply(scene));
	BOOST_CHECK_SMALL(pose.resolvedExpressionWeights()[0], 0.0001f);
}

BOOST_AUTO_TEST_CASE(expression_morph_binds_zero_base_and_clip_weights) {
	eos::world::Scene scene;
	const eos::world::Entity node = scene.create();
	const eos::world::Entity renderableEntity = scene.create();
	scene.renderables().add(renderableEntity, {.mesh = {1, 1}, .material = {1, 1}});
	const std::array<eos::world::Entity, 1> nodes = {node};
	const std::vector<std::vector<eos::world::Entity>> renderables = {{renderableEntity}};
	const std::array<eos::world::MorphTargetBase, 1> targets = {{{0, 0, 0.4f}}};
	eos::world::ExpressionDefinition morph;
	morph.name = "morph";
	morph.morphBinds.push_back({0, 0, 1.0f});
	const std::array<eos::world::ExpressionDefinition, 1> definitions = {morph};
	eos::world::InstancePose pose;
	pose.bind(scene, nodes, renderables, targets);
	pose.setMorph(eos::world::PoseSource::Clip, 0, 0, 0.6f);
	pose.setExpressions(definitions);
	pose.setExpressionWeight("morph", 0.5f);
	BOOST_REQUIRE(pose.apply(scene));
	const eos::world::Renderable* renderable = scene.renderables().get(renderableEntity);
	BOOST_REQUIRE(renderable != nullptr);
	BOOST_REQUIRE_EQUAL(renderable->morphWeights.size(), 1u);
	BOOST_CHECK_CLOSE(renderable->morphWeights[0], 0.5f, 0.001f);
	pose.setExpressionWeight("morph", 0.0f);
	BOOST_REQUIRE(pose.apply(scene));
	renderable = scene.renderables().get(renderableEntity);
	BOOST_REQUIRE(renderable != nullptr);
	BOOST_REQUIRE_EQUAL(renderable->morphWeights.size(), 1u);
	BOOST_CHECK_SMALL(renderable->morphWeights[0], 0.0001f);
}

BOOST_AUTO_TEST_CASE(idle_pose_apply_is_a_noop) {
	eos::world::Scene scene;
	const eos::world::Entity node = scene.create();
	const eos::world::Entity renderableEntity = scene.create();
	scene.renderables().add(renderableEntity, {.mesh = {1, 1}, .material = {1, 1}});
	const std::array<eos::world::Entity, 1> nodes = {node};
	const std::vector<std::vector<eos::world::Entity>> renderables = {{renderableEntity}};
	const std::array<eos::world::MorphTargetBase, 1> targets = {{{0, 0, 0.25f}}};
	eos::world::ExpressionDefinition face;
	face.name = "face";
	face.morphBinds.push_back({0, 0, 1.0f});
	const std::array<eos::world::ExpressionDefinition, 1> definitions = {face};
	eos::world::InstancePose pose;
	pose.bind(scene, nodes, renderables, targets);
	pose.setExpressions(definitions);
	pose.setExpressionWeight("face", 0.5f);
	BOOST_REQUIRE(pose.apply(scene));
	scene.transforms().update();
	const uint64_t revision = scene.transforms().revision();
	const float morphBefore = scene.renderables().get(renderableEntity)->morphWeights[0];
	// Unchanged state must return without re-evaluating weights or transforms.
	BOOST_REQUIRE(pose.apply(scene));
	scene.transforms().update();
	BOOST_CHECK_EQUAL(scene.transforms().revision(), revision);
	BOOST_CHECK_CLOSE(scene.renderables().get(renderableEntity)->morphWeights[0], morphBefore, 0.0001f);
	// Setting the same weight is also a no-op.
	pose.setExpressionWeight("face", 0.5f);
	BOOST_REQUIRE(pose.apply(scene));
	scene.transforms().update();
	BOOST_CHECK_EQUAL(scene.transforms().revision(), revision);
}

BOOST_AUTO_TEST_CASE(unsorted_morph_targets_are_indexed_per_node) {
	eos::world::Scene scene;
	const eos::world::Entity node = scene.create();
	const eos::world::Entity renderableEntity = scene.create();
	scene.renderables().add(renderableEntity, {.mesh = {1, 1}, .material = {1, 1}});
	const std::array<eos::world::Entity, 1> nodes = {node};
	const std::vector<std::vector<eos::world::Entity>> renderables = {{renderableEntity}};
	const std::array<eos::world::MorphTargetBase, 3> targets = {{{0, 2, 0.1f}, {0, 0, 0.2f}, {0, 1, 0.3f}}};
	eos::world::ExpressionDefinition expression;
	expression.name = "pick";
	expression.morphBinds.push_back({0, 1, 1.0f});
	const std::array<eos::world::ExpressionDefinition, 1> definitions = {expression};
	eos::world::InstancePose pose;
	pose.bind(scene, nodes, renderables, targets);
	pose.setExpressions(definitions);
	pose.setExpressionWeight("pick", 0.5f);
	BOOST_REQUIRE(pose.apply(scene));
	const eos::world::Renderable* renderable = scene.renderables().get(renderableEntity);
	BOOST_REQUIRE(renderable != nullptr);
	BOOST_REQUIRE_EQUAL(renderable->morphWeights.size(), 3u);
	BOOST_CHECK_CLOSE(renderable->morphWeights[0], 0.2f, 0.001f);
	BOOST_CHECK_CLOSE(renderable->morphWeights[1], 0.5f, 0.001f);
	BOOST_CHECK_CLOSE(renderable->morphWeights[2], 0.1f, 0.001f);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
