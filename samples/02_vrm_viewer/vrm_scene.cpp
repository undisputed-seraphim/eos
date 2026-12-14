#include "vrm_scene.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace eos::samples {
namespace {

eos::math::Vec3f lightDirection(float yaw, float pitch) noexcept {
	const float cosPitch = std::cos(pitch);
	return {cosPitch * std::sin(yaw), std::sin(pitch), cosPitch * std::cos(yaw)};
}

[[nodiscard]] eos::math::Quat decomposeRotation(const eos::math::Mat4f& matrix) noexcept {
	eos::math::Vec3f x{matrix(0, 0), matrix(0, 1), matrix(0, 2)};
	eos::math::Vec3f y{matrix(1, 0), matrix(1, 1), matrix(1, 2)};
	eos::math::Vec3f z{matrix(2, 0), matrix(2, 1), matrix(2, 2)};
	const float sx = eos::math::length(x);
	const float sy = eos::math::length(y);
	const float sz = eos::math::length(z);
	if (sx > 1.0e-8f)
		x = x / sx;
	if (sy > 1.0e-8f)
		y = y / sy;
	if (sz > 1.0e-8f)
		z = z / sz;
	if (eos::math::dot(eos::math::cross(x, y), z) < 0.0f)
		x = x * -1.0f;
	const float trace = x.x + y.y + z.z;
	eos::math::Quat rotation;
	if (trace > 0.0f) {
		const float s = std::sqrt(trace + 1.0f) * 2.0f;
		rotation = {(y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, 0.25f * s};
	} else if (x.x > y.y && x.x > z.z) {
		const float s = std::sqrt(1.0f + x.x - y.y - z.z) * 2.0f;
		rotation = {0.25f * s, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s};
	} else if (y.y > z.z) {
		const float s = std::sqrt(1.0f + y.y - x.x - z.z) * 2.0f;
		rotation = {(y.x + x.y) / s, 0.25f * s, (z.y + y.z) / s, (z.x - x.z) / s};
	} else {
		const float s = std::sqrt(1.0f + z.z - x.x - y.y) * 2.0f;
		rotation = {(z.x + x.z) / s, (z.y + y.z) / s, 0.25f * s, (x.y - y.x) / s};
	}
	return eos::math::normalize(rotation);
}

void rotateLocal(eos::world::Scene& scene, eos::world::Entity entity, const eos::math::Quat& offset) {
	if (!entity)
		return;
	const eos::math::Mat4f local = scene.transforms().local(entity);
	const eos::math::Vec3f translation{local(3, 0), local(3, 1), local(3, 2)};
	const eos::math::Vec3f scale{
		eos::math::length(eos::math::Vec3f{local(0, 0), local(0, 1), local(0, 2)}),
		eos::math::length(eos::math::Vec3f{local(1, 0), local(1, 1), local(1, 2)}),
		eos::math::length(eos::math::Vec3f{local(2, 0), local(2, 1), local(2, 2)}),
	};
	const eos::math::Quat rotation = eos::math::normalize(decomposeRotation(local) * offset);
	scene.transforms().setLocal(entity, eos::math::compose(translation, rotation, scale));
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
	auto built = eos::asset_runtime::instantiate(result.scene, *result.resources, instantiate);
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
