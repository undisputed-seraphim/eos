#include "bench_scenes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>

#include "eos/assets/gltf.h"
#include "eos/core/jobs.h"
#include "eos/world/light.h"
#include "sample_content.h"

namespace eos::bench {
namespace {

constexpr uint32_t kScaleGridX = 20;
constexpr uint32_t kScaleGridY = 20;
constexpr uint32_t kScaleGridZ = 25;
constexpr float kScaleSpacing = 1.25f;
constexpr float kScaleCube = 0.8f;

eos::Result<BenchScene> buildScaleScene(eos::render::Renderer& renderer, bool inside) {
	BenchScene result;
	result.name = inside ? "scale-inside" : "scale";
	result.cameraInside = inside;

	const eos::samples::MeshData cube = eos::samples::makeCubeMesh();
	auto mesh = eos::samples::addSampleMesh(renderer, cube);
	if (!mesh)
		return eos::makeError(mesh.error().message, mesh.error().code);

	const uint8_t flat[4] = {255, 255, 255, 255};
	const eos::render::TextureLevelView level{flat, 1, 1};
	const eos::render::MaterialTexture texture{
		"albedoTex", std::span<const eos::render::TextureLevelView>(&level, 1), true};
	eos::render::MaterialDesc material;
	material.definition = "lit_pbcel";
	material.baseColor = {1.0f, 0.6f, 0.45f, 1.0f};
	material.textures = std::span<const eos::render::MaterialTexture>(&texture, 1);
	auto materialHandle = renderer.addMaterial(material);
	if (!materialHandle)
		return eos::makeError(materialHandle.error().message, materialHandle.error().code);

	eos::world::Scene& scene = *result.scene;
	if (inside) {
		scene.camera.position = {0.0f, 0.0f, 0.0f};
		scene.camera.target = {0.0f, 0.12f, -1.0f};
	} else {
		scene.camera.position = {27.0f, 18.0f, 31.0f};
		scene.camera.target = {0.0f, 0.0f, 0.0f};
	}
	scene.camera.fovYRadians = eos::math::radians(45.0f);
	scene.camera.ev100 = 14.0f;
	scene.camera.nearPlane = 0.1f;
	scene.camera.shadowDistance = 80.0f;
	scene.lights.keyLight().direction = eos::math::normalize(eos::math::Vec3f{0.6f, 0.8f, 0.5f});
	scene.lights.keyLight().color = {1.0f, 0.96f, 0.9f};
	scene.lights.keyLight().illuminance = 100000.0f;
	scene.lights.setAmbientFraction(0.05f);

	const float halfX = (static_cast<float>(kScaleGridX) - 1.0f) * kScaleSpacing * 0.5f;
	const float halfY = (static_cast<float>(kScaleGridY) - 1.0f) * kScaleSpacing * 0.5f;
	const float halfZ = (static_cast<float>(kScaleGridZ) - 1.0f) * kScaleSpacing * 0.5f;
	const eos::math::Mat4f scale = eos::math::scaleMatrix({kScaleCube, kScaleCube, kScaleCube});
	for (uint32_t z = 0; z < kScaleGridZ; ++z) {
		for (uint32_t y = 0; y < kScaleGridY; ++y) {
			for (uint32_t x = 0; x < kScaleGridX; ++x) {
				const eos::world::Entity entity = scene.create();
				scene.transforms().setLocal(
					entity,
					eos::math::translationMatrix(
						{static_cast<float>(x) * kScaleSpacing - halfX,
						 static_cast<float>(y) * kScaleSpacing - halfY,
						 static_cast<float>(z) * kScaleSpacing - halfZ}) *
						scale);
				scene.renderables().add(entity, {.mesh = *mesh, .material = *materialHandle});
			}
		}
	}
	result.instanceCount = kScaleGridX * kScaleGridY * kScaleGridZ;
	result.view.shadows = true;
	result.view.outputTransform = 1;
	return result;
}

eos::Result<BenchScene> buildCharactersScene(eos::render::Renderer& renderer, std::string_view assetPath) {
	BenchScene result;
	result.name = "characters";
	result.characters = true;

	if (assetPath.empty())
		return eos::makeError("characters bench scene requires an asset path", "eos.bench");
	auto asset = eos::assets::loadGltf(assetPath);
	if (!asset)
		return eos::makeError(asset.error().message, asset.error().code);
	auto uploaded = eos::asset_runtime::upload(renderer, *asset);
	if (!uploaded)
		return eos::makeError(uploaded.error().message, uploaded.error().code);
	result.resources = std::make_shared<eos::asset_runtime::AssetResources>(std::move(*uploaded));

	// Seed-san carries 43 morph targets; bind a couple of synthetic expression
	// definitions so the expression path runs even before VRMC_vrm expression
	// import lands.
	const std::span<const eos::world::MorphTargetBase> morphTargets = result.resources->morphTargets();
	if (!morphTargets.empty()) {
		const auto addExpression = [&](std::string name, size_t begin, size_t count) {
			eos::world::ExpressionDefinition expression;
			expression.name = std::move(name);
			for (size_t index = begin; index < std::min(begin + count, morphTargets.size()); ++index) {
				expression.morphBinds.push_back({morphTargets[index].node, morphTargets[index].target, 1.0f});
			}
			if (!expression.morphBinds.empty())
				result.expressions.push_back(std::move(expression));
		};
		addExpression("benchBlink", 0, 4);
		addExpression("benchSmile", 4, 4);
	}

	const auto findHumanoidNode = [&](std::string_view name) -> uint32_t {
		for (const auto& bone : result.resources->humanoidBones()) {
			if (bone.name == name)
				return bone.node;
		}
		return UINT32_MAX;
	};
	const auto addAnimatedNode = [&](std::string_view name, float yaw, float pitch, float speed) {
		const uint32_t node = findHumanoidNode(name);
		if (node == UINT32_MAX || node >= result.resources->nodes().size())
			return;
		const eos::math::Transform local = eos::math::decomposeTrs(result.resources->nodes()[node].local);
		result.animatedNodes.push_back({node, {local.translation, local.rotation, local.scale}, yaw, pitch, speed});
	};
	addAnimatedNode("head", 0.24f, 0.14f, 0.8f);
	addAnimatedNode("leftUpperArm", 0.0f, 0.0f, 1.1f);
	addAnimatedNode("rightUpperArm", 0.0f, 0.0f, 1.1f);

	eos::render::CharacterDesc characterDesc;
	characterDesc.keyLightNormalization = 0.0f;
	characterDesc.outlineWidthScale = 1.0f;
	eos::asset_runtime::InstanceOptions options;
	options.character = characterDesc;
	options.edges = false;

	constexpr uint32_t kCharacterCount = 4;
	result.instances.reserve(kCharacterCount);
	const std::array<float, kCharacterCount> xPositions{-2.25f, -0.75f, 0.75f, 2.25f};
	for (uint32_t index = 0; index < kCharacterCount; ++index) {
		auto instance = eos::asset_runtime::instantiate(*result.scene, result.resources, options);
		if (!instance)
			return eos::makeError(instance.error().message, instance.error().code);
		eos::world::Entity root = instance->root;
		if (!root && !instance->entities.empty())
			root = instance->entities.front();
		if (root) {
			const eos::math::Mat4f local = result.scene->transforms().local(root);
			result.scene->transforms().setLocal(
				root,
				eos::math::translationMatrix({xPositions[index], 0.0f, (index % 2 == 0) ? 0.0f : -0.35f}) * local);
		}
		if (!result.expressions.empty())
			instance->pose.setExpressions(result.expressions);
		result.instances.push_back(std::move(*instance));
	}
	result.instanceCount = kCharacterCount;

	eos::world::Scene& scene = *result.scene;
	const eos::math::Vec3f cameraTarget{0.0f, 0.85f, 0.0f};
	scene.camera.position = cameraTarget + eos::math::Vec3f{0.0f, 0.15f, 6.6f};
	scene.camera.target = cameraTarget;
	scene.camera.up = {0.0f, 1.0f, 0.0f};
	scene.camera.fovYRadians = eos::math::radians(35.0f);
	scene.camera.nearPlane = 0.05f;
	scene.camera.shadowDistance = 30.0f;
	scene.camera.ev100 = -0.2630344058f;
	scene.lights.keyLight().direction = eos::math::normalize(eos::math::Vec3f{0.35f, 0.8f, 0.55f});
	scene.lights.keyLight().color = {1.0f, 0.96f, 0.9f};
	scene.lights.keyLight().illuminance = 1.0f;
	scene.lights.setAmbientFraction(0.05f);
	result.view.shadows = true;
	result.view.outputTransform = 0;
	return result;
}

} // namespace

bool isValidBenchSceneName(std::string_view name) noexcept {
	return name == "scale" || name == "scale-inside" || name == "characters";
}

eos::Result<BenchScene>
createBenchScene(eos::render::Renderer& renderer, std::string_view sceneName, std::string_view assetPath) {
	if (sceneName == "scale")
		return buildScaleScene(renderer, false);
	if (sceneName == "scale-inside")
		return buildScaleScene(renderer, true);
	if (sceneName == "characters")
		return buildCharactersScene(renderer, assetPath);
	return eos::makeError("unknown bench scene: " + std::string(sceneName), "eos.bench");
}

eos::Result<void> BenchScene::update(double seconds) {
	if (!characters) {
		const float t = static_cast<float>(seconds);
		if (cameraInside) {
			// The scale-inside variant sits in the gap at the grid centre and
			// slowly sweeps its aim so camera culling is exercised heavily.
			scene->camera.position = {0.0f, 0.0f, 0.0f};
			scene->camera.target = {std::sin(t * 0.2f) * 0.3f, 0.12f, -1.0f};
			return {};
		}
		// Fixed deterministic camera path: a slow orbit with a gentle vertical
		// drift so culling/lighting stay exercised without random input.
		const float angle = 0.15f * t;
		const float radius = 36.0f;
		scene->camera.position = {
			std::sin(angle) * radius, 18.0f + std::sin(t * 0.35f) * 2.0f, std::cos(angle) * radius};
		scene->camera.target = {0.0f, 0.0f, 0.0f};
		return {};
	}

	const float t = static_cast<float>(seconds);
	// One job per character on native builds; wasm stays on the inline
	// single-thread fallback (defaultThreadCount() == 0).
	static eos::jobs::System jobs(eos::jobs::defaultThreadCount());
	jobs.parallelFor(instances.size(), 1, [&](size_t begin, size_t end) {
		for (size_t index = begin; index < end; ++index) {
			eos::asset_runtime::Instance& instance = instances[index];
			const float phase = static_cast<float>(index) * 1.7f;
			for (const AnimatedNode& animated : animatedNodes) {
				eos::world::AnimationBasePose pose = animated.base;
				const float yaw = std::sin(t * animated.speed + phase) * animated.yawAmplitude;
				const float pitch = std::sin(t * animated.speed * 0.7f + phase) * animated.pitchAmplitude;
				eos::math::Quat offset{};
				if (animated.yawAmplitude == 0.0f && animated.pitchAmplitude == 0.0f) {
					// Limb swing around the local Z axis.
					offset = eos::math::fromEuler(0.0f, 0.0f, std::sin(t * animated.speed + phase) * 0.28f);
				} else {
					offset = eos::math::fromEuler(yaw, pitch, 0.0f);
				}
				pose.rotation = eos::math::normalize(animated.base.rotation * offset);
				instance.pose.setLocal(eos::world::PoseSource::Procedural, animated.node, pose);
			}
			if (!expressions.empty()) {
				instance.pose.setExpressionWeight("benchBlink", 0.5f + 0.5f * std::sin(t * 1.4f + phase));
				if (expressions.size() > 1)
					instance.pose.setExpressionWeight("benchSmile", 0.5f + 0.5f * std::sin(t * 0.9f + phase));
			}
			(void)instance.applyPose(*scene);
			if (instance.hasSpringBones())
				instance.stepSpringBones(*scene, 1.0f / 60.0f);
		}
	});

	const float orbit = std::sin(t * 0.45f) * 0.45f;
	const float radius = 6.6f;
	const eos::math::Vec3f target{0.0f, 0.85f, 0.0f};
	scene->camera.position =
		target +
		eos::math::Vec3f{radius * std::sin(orbit), 0.15f + std::sin(t * 0.35f) * 0.2f, radius * std::cos(orbit)};
	scene->camera.target = target;
	return {};
}

} // namespace eos::bench
