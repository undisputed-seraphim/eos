#include "vrm_scene.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace eos::samples {

VrmViewerScene::VrmViewerScene(VrmViewerScene&& other) noexcept
	: scene(std::move(other.scene))
	, resources(std::move(other.resources))
	, instance(std::move(other.instance))
	, view(other.view) {
	if (instance.resources() != nullptr)
		instance.rebindScene(scene);
}

VrmViewerScene& VrmViewerScene::operator=(VrmViewerScene&& other) noexcept {
	if (this == &other)
		return *this;
	instance = {};
	scene = std::move(other.scene);
	resources = std::move(other.resources);
	instance = std::move(other.instance);
	view = other.view;
	if (instance.resources() != nullptr)
		instance.rebindScene(scene);
	return *this;
}

namespace {

eos::math::Vec3f lightDirection(float yaw, float pitch) noexcept {
	const float cosPitch = std::cos(pitch);
	return {cosPitch * std::sin(yaw), std::sin(pitch), cosPitch * std::cos(yaw)};
}

void rotateLocal(eos::world::Scene& scene, eos::world::Entity entity, const eos::math::Quat& offset) {
	if (!entity)
		return;
	const eos::math::Transform local = eos::math::decomposeTrs(scene.transforms().local(entity));
	const eos::math::Quat rotation = eos::math::normalize(local.rotation * offset);
	scene.transforms().setLocal(entity, eos::math::compose(local.translation, rotation, local.scale));
}

} // namespace

void applyVrmLight(eos::world::Scene& scene, const VrmViewerOptions& options) {
	scene.lights.keyLight().direction = eos::math::normalize(lightDirection(options.lightYaw, options.lightPitch));
	scene.lights.keyLight().color = {1.0f, 0.96f, 0.9f};
	scene.lights.keyLight().illuminance = options.illuminance;
	scene.lights.setAmbientFraction(options.ambientFraction);
}

eos::Result<VrmViewerScene> buildVrmViewerScene(
	eos::render::Renderer& renderer,
	const eos::assets::GltfAsset& asset,
	const VrmViewerOptions& options) {
	auto uploaded = eos::asset_runtime::upload(renderer, asset);
	if (!uploaded)
		return eos::makeError(uploaded.error().message, uploaded.error().code);

	VrmViewerScene result;
	result.resources = std::make_shared<eos::asset_runtime::AssetResources>(std::move(*uploaded));
	eos::asset_runtime::InstanceOptions instantiate;
	instantiate.edges = options.edges;
	instantiate.edgeGroup = {
		.color = {0.07f, 0.08f, 0.11f, 1.0f},
		.width = 0.0035f,
		.threshold = 2.0f,
		.enabled = true,
	};
	eos::render::CharacterDesc characterDesc;
	characterDesc.keyLightNormalization = 0.0f;
	characterDesc.outlineWidthScale = options.outlines ? 1.0f : 0.0f;
	instantiate.character = characterDesc;
	auto built = eos::asset_runtime::instantiate(result.scene, result.resources, instantiate);
	if (!built)
		return eos::makeError(built.error().message, built.error().code);
	result.instance = std::move(*built);
	eos::world::Scene& scene = result.scene;
	const eos::math::Vec3f cameraTarget{0.0f, 0.85f, 0.0f};
	const eos::math::Vec3f cameraOffset{0.0f, 0.10f, 3.2f};
	const float cameraCos = std::cos(options.cameraYaw);
	const float cameraSin = std::sin(options.cameraYaw);
	scene.camera.position =
		cameraTarget + eos::math::Vec3f{cameraOffset.z * cameraSin, cameraOffset.y, cameraOffset.z * cameraCos};
	scene.camera.target = cameraTarget;
	scene.camera.up = {0.0f, 1.0f, 0.0f};
	scene.camera.fovYRadians = kVrmCameraFovY;
	scene.camera.nearPlane = 0.05f;
	scene.camera.ev100 = options.ev100;
	applyVrmLight(scene, options);
	result.view.outputTransform = options.outputTransform;
	result.view.shadows = options.shadows;

	if (options.animationTime >= 0.0f) {
		if (auto applied = result.instance.applyAnimation(scene, options.animationIndex, options.animationTime);
			!applied) {
			return eos::makeError(applied.error().message, applied.error().code);
		}
	}
	if (options.springSteps > 0) {
		rotateLocal(
			scene,
			result.instance.humanoidBone("head"),
			eos::math::fromEuler(kVrmSpringPoseYaw, kVrmSpringPosePitch, 0.0f));
		scene.transforms().update();
		for (int32_t step = 0; step < options.springSteps; ++step)
			result.instance.stepSpringBones(scene, kVrmSpringStepSeconds);
	}
	return result;
}

} // namespace eos::samples
