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

BOOST_AUTO_TEST_SUITE_END()

} // namespace
