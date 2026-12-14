#include <boost/test/unit_test.hpp>

#include <array>
#include <vector>

#include "eos/render/animation.h"
#include "eos/render/scene.h"

namespace {

BOOST_AUTO_TEST_SUITE(animation_suite)

BOOST_AUTO_TEST_CASE(samples_linear_translation) {
	eos::render::AnimationClip clip;
	eos::render::AnimationSampler sampler;
	sampler.times = {0.0f, 1.0f};
	sampler.values = {0.0f, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f};
	sampler.components = 3;
	clip.samplers.push_back(std::move(sampler));
	clip.channels.push_back({5, 0, eos::render::AnimationPath::Translation});
	clip.duration = 1.0f;

	eos::render::AnimationPlayer player;
	player.setClip(std::move(clip));
	player.setTime(0.5f);
	const auto samples = player.sample();
	BOOST_REQUIRE_EQUAL(samples.size(), 1u);
	BOOST_CHECK_EQUAL(samples[0].node, 5u);
	BOOST_CHECK(samples[0].path == eos::render::AnimationPath::Translation);
	BOOST_CHECK_CLOSE(samples[0].value.x, 5.0f, 0.001f);
}

BOOST_AUTO_TEST_CASE(samples_step_and_loops_time) {
	eos::render::AnimationClip clip;
	eos::render::AnimationSampler sampler;
	sampler.times = {0.0f, 1.0f};
	sampler.values = {0.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.0f};
	sampler.components = 3;
	sampler.interpolation = eos::render::AnimationInterpolation::Step;
	clip.samplers.push_back(std::move(sampler));
	clip.channels.push_back({0, 0, eos::render::AnimationPath::Translation});
	clip.duration = 1.0f;

	eos::render::AnimationPlayer player;
	player.setClip(std::move(clip));
	player.setTime(1.5f);
	BOOST_CHECK_CLOSE(player.time(), 0.5f, 0.001f);
	const auto samples = player.sample();
	BOOST_REQUIRE_EQUAL(samples.size(), 1u);
	BOOST_CHECK_CLOSE(samples[0].value.x, 0.0f, 0.001f);
}

BOOST_AUTO_TEST_CASE(samples_morph_weights_per_target) {
	eos::render::AnimationClip clip;
	eos::render::AnimationSampler sampler;
	sampler.times = {0.0f, 1.0f};
	sampler.values = {0.0f, 1.0f, 1.0f, 0.0f};
	sampler.components = 1;
	sampler.weightCount = 2;
	clip.samplers.push_back(std::move(sampler));
	clip.channels.push_back({3, 0, eos::render::AnimationPath::Weights});
	clip.duration = 1.0f;

	eos::render::AnimationPlayer player;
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
	eos::render::Scene scene;
	const eos::render::Entity node = scene.create();
	const eos::math::Mat4f authored =
		eos::math::compose({1.0f, 2.0f, 3.0f}, eos::math::Quat::identity(), {2.0f, 2.0f, 2.0f});
	scene.transforms().setLocal(node, authored);

	eos::render::AnimationClip clip;
	eos::render::AnimationSampler sampler;
	sampler.times = {0.0f, 1.0f};
	const eos::math::Quat turn = eos::math::fromAxisAngle({0.0f, 0.0f, 1.0f}, eos::math::radians(90.0f));
	sampler.values = {0.0f, 0.0f, 0.0f, 1.0f, turn.x, turn.y, turn.z, turn.w};
	sampler.components = 4;
	sampler.interpolation = eos::render::AnimationInterpolation::Step;
	clip.samplers.push_back(std::move(sampler));
	clip.channels.push_back({0, 0, eos::render::AnimationPath::Rotation});
	clip.duration = 1.0f;

	eos::render::AnimationPlayer player;
	player.setClip(std::move(clip));
	const std::array<eos::render::Entity, 1> nodes = {node};
	player.bind(scene, nodes);
	player.setTime(0.5f);
	player.apply(scene, nodes);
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
	eos::render::Scene scene;
	const eos::render::Entity node = scene.create();
	scene.transforms().setLocal(node, eos::math::translationMatrix({4.0f, 5.0f, 6.0f}));

	eos::render::AnimationClip clip;
	eos::render::AnimationSampler sampler;
	sampler.times = {0.0f, 1.0f};
	sampler.values = {0.0f, 1.0f};
	sampler.components = 1;
	sampler.weightCount = 1;
	clip.samplers.push_back(std::move(sampler));
	clip.channels.push_back({0, 0, eos::render::AnimationPath::Weights});
	clip.duration = 1.0f;

	eos::render::AnimationPlayer player;
	player.setClip(std::move(clip));
	const std::array<eos::render::Entity, 1> nodes = {node};
	player.bind(scene, nodes);
	const uint64_t revision = scene.transforms().revision();
	player.setTime(0.5f);
	player.apply(scene, nodes);
	BOOST_CHECK_EQUAL(scene.transforms().revision(), revision);
	BOOST_CHECK_EQUAL(scene.transforms().local(node).data[3 * 4 + 1], 5.0f);
	BOOST_REQUIRE_EQUAL(player.weights().size(), 1u);
	BOOST_CHECK_CLOSE(player.weights()[0], 0.5f, 0.001f);
}

BOOST_AUTO_TEST_CASE(animation_triggers_skeleton_dirty_updates) {
	eos::render::Scene scene;
	const eos::render::Entity joint = scene.create();
	const std::array<eos::render::SkinJoint, 1> joints = {{
		{joint, eos::math::Mat4f::identity()},
	}};
	const eos::render::Entity owner = scene.create();
	scene.skeletons().add(owner, eos::render::SkinHandle{1, 1}, joints);

	eos::render::AnimationClip clip;
	eos::render::AnimationSampler sampler;
	sampler.times = {0.0f, 1.0f};
	sampler.values = {0.0f, 0.0f, 0.0f, 5.0f, 0.0f, 0.0f};
	sampler.components = 3;
	clip.samplers.push_back(std::move(sampler));
	clip.channels.push_back({0, 0, eos::render::AnimationPath::Translation});
	clip.duration = 1.0f;

	eos::render::AnimationPlayer player;
	player.setClip(std::move(clip));
	player.setTime(0.5f);
	const std::array<eos::render::Entity, 1> nodes = {joint};
	player.apply(scene, nodes);
	const auto updates = scene.skeletons().update(scene.transforms());
	BOOST_REQUIRE_EQUAL(updates.size(), 1u);
	BOOST_CHECK_CLOSE(updates[0].palette[0](3, 0), 2.5f, 0.001f);
}

BOOST_AUTO_TEST_CASE(truncated_samplers_do_not_read_past_the_buffer) {
	eos::render::AnimationClip clip;
	eos::render::AnimationSampler vector;
	vector.times = {0.0f, 1.0f};
	vector.values = {0.0f, 1.0f};
	vector.components = 2;
	clip.samplers.push_back(std::move(vector));
	clip.channels.push_back({0, 0, eos::render::AnimationPath::Translation});
	eos::render::AnimationSampler weights;
	weights.times = {0.0f, 1.0f};
	weights.values = {0.5f};
	weights.components = 1;
	weights.weightCount = 2;
	clip.samplers.push_back(std::move(weights));
	clip.channels.push_back({1, 1, eos::render::AnimationPath::Weights});
	clip.duration = 1.0f;

	eos::render::AnimationPlayer player;
	player.setClip(std::move(clip));
	player.setTime(0.5f);
	BOOST_CHECK(player.sample().empty());
	BOOST_CHECK(player.weights().empty());
}

BOOST_AUTO_TEST_CASE(switching_clips_resets_previously_animated_nodes) {
	eos::render::Scene scene;
	const eos::render::Entity first = scene.create();
	const eos::render::Entity second = scene.create();
	scene.transforms().setLocal(first, eos::math::translationMatrix({1.0f, 0.0f, 0.0f}));
	scene.transforms().setLocal(second, eos::math::translationMatrix({0.0f, 2.0f, 0.0f}));

	eos::render::AnimationClip clipA;
	eos::render::AnimationSampler samplerA;
	samplerA.times = {0.0f, 1.0f};
	samplerA.values = {10.0f, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f};
	samplerA.components = 3;
	clipA.samplers.push_back(std::move(samplerA));
	clipA.channels.push_back({0, 0, eos::render::AnimationPath::Translation});
	clipA.duration = 1.0f;

	eos::render::AnimationClip clipB;
	eos::render::AnimationSampler samplerB;
	samplerB.times = {0.0f, 1.0f};
	samplerB.values = {0.0f, 20.0f, 0.0f, 0.0f, 20.0f, 0.0f};
	samplerB.components = 3;
	clipB.samplers.push_back(std::move(samplerB));
	clipB.channels.push_back({1, 0, eos::render::AnimationPath::Translation});
	clipB.duration = 1.0f;

	eos::render::AnimationPlayer player;
	const std::array<eos::render::Entity, 2> nodes = {first, second};
	player.bind(scene, nodes);
	player.setClip(clipA);
	player.setTime(0.5f);
	player.apply(scene, nodes);
	BOOST_CHECK_CLOSE(scene.transforms().local(first)(3, 0), 10.0f, 0.01f);
	BOOST_CHECK_EQUAL(player.lastSamples().size(), 1u);
	scene.transforms().update();
	const uint64_t sampledRevision = scene.transforms().revision();

	player.setClip(clipB);
	player.setTime(0.5f);
	player.apply(scene, nodes);
	BOOST_CHECK_CLOSE(scene.transforms().local(first)(3, 0), 1.0f, 0.01f);
	BOOST_CHECK_CLOSE(scene.transforms().local(first)(3, 1), 0.0f, 0.01f);
	BOOST_CHECK_CLOSE(scene.transforms().local(second)(3, 1), 20.0f, 0.01f);
	scene.transforms().update();
	BOOST_CHECK_GT(scene.transforms().revision(), sampledRevision);
	BOOST_CHECK_EQUAL(player.lastSamples().size(), 1u);
	BOOST_CHECK_EQUAL(player.lastSamples()[0].node, 1u);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace
