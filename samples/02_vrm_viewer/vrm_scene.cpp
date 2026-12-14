#include "vrm_scene.h"

#include <algorithm>
#include <cmath>

namespace eos::samples {
namespace {

eos::math::Vec3f lightDirection(float yaw, float pitch) noexcept {
	const float cosPitch = std::cos(pitch);
	return {cosPitch * std::sin(yaw), std::sin(pitch), cosPitch * std::cos(yaw)};
}

} // namespace

void applyVrmLight(eos::render::Scene& scene, const VrmViewerOptions& options) {
	scene.lights.keyLight().direction = eos::math::normalize(lightDirection(options.lightYaw, options.lightPitch));
	scene.lights.keyLight().color = {1.0f, 0.96f, 0.9f};
	scene.lights.keyLight().illuminance = options.illuminance;
	scene.lights.setAmbientFraction(options.ambientFraction);
}

eos::Result<VrmViewerScene> buildVrmViewerScene(
	eos::render::Renderer& renderer,
	const eos::assets::GltfAsset& asset,
	const VrmViewerOptions& options) {
	eos::scene::GltfInstantiateOptions instantiate;
	instantiate.ev100 = options.ev100;
	instantiate.edges = options.edges;
	instantiate.edgeGroup = {
		.color = {0.07f, 0.08f, 0.11f, 1.0f},
		.width = 0.0035f,
		.threshold = 2.0f,
		.enabled = true,
	};
	auto built = eos::scene::instantiateGltf(renderer, asset, instantiate);
	if (!built)
		return eos::makeError(built.error().message, built.error().code);

	VrmViewerScene result;
	result.gltf = std::move(*built);
	eos::render::Scene& scene = result.gltf.scene;
	scene.camera.position = {0.0f, 0.95f, 3.2f};
	scene.camera.target = {0.0f, 0.85f, 0.0f};
	scene.camera.up = {0.0f, 1.0f, 0.0f};
	scene.camera.fovYRadians = kVrmCameraFovY;
	scene.camera.nearPlane = 0.05f;
	scene.camera.ev100 = options.ev100;
	applyVrmLight(scene, options);
	result.gltf.view.outputTransform = options.outputTransform;
	result.gltf.view.shadows = options.shadows;

	auto character = renderer.createCharacter();
	if (!character)
		return eos::makeError(character.error().message, character.error().code);
	result.character = *character;
	eos::render::CharacterDesc characterDesc;
	characterDesc.keyLightNormalization = 0.0f;
	characterDesc.outlineWidthScale = options.outlines ? 1.0f : 0.0f;
	if (auto configured = renderer.configureCharacter(result.character, characterDesc); !configured)
		return eos::makeError(configured.error().message, configured.error().code);
	scene.renderables().forEach(
		[&](eos::render::Entity, eos::render::Renderable& renderable) { renderable.character = result.character; });

	if (options.animationTime >= 0.0f) {
		if (auto applied = result.gltf.applyAnimation(options.animationIndex, options.animationTime); !applied)
			return eos::makeError(applied.error().message, applied.error().code);
	}
	return result;
}

} // namespace eos::samples
