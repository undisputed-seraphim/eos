#include "eos/render/frame_data.h"

#include <algorithm>

namespace eos::render {

ViewParams packViewParams(const Scene& scene, const ShadowCascades& cascades, uint32_t width, uint32_t height) {
	const Camera& camera = scene.camera;
	const DirectionalLight& light = scene.lights.keyLight();
	const eos::math::Vec3f lightDirection = eos::math::normalize(light.direction);
	const float aspect = height != 0 ? static_cast<float>(width) / static_cast<float>(height) : 1.0f;

	ViewParams viewParams{};
	viewParams.viewProj = camera.projection(aspect) * camera.view();
	viewParams.view = camera.view();
	viewParams.lightDirIntensity = {lightDirection, light.illuminance};
	viewParams.lightColor = {light.color, 1.0f};
	viewParams.cameraPosExposure = {camera.position, camera.exposure()};
	viewParams.ambient = {light.color * (light.illuminance * scene.lights.ambientFraction()), 0.0f};

	const uint32_t active = std::clamp(cascades.count, 1u, kShadowCascadeCount);
	for (uint32_t index = 0; index < kShadowCascadeCount; ++index) {
		// Unused cascades repeat the last active entry so the shader's
		// cascadeSplits.w far-distance check stays valid for count < 4.
		const uint32_t source = std::min(index, active - 1);
		viewParams.shadowMatrices[index] = cascades.cascades[source].lightViewProjection;
		viewParams.cascadeSplits[index] = cascades.cascades[source].splitDistance;
		viewParams.cascadeTexelSize[index] = cascades.cascades[source].texelWorldSize;
		viewParams.cascadeDepthScale[index] = cascades.cascades[source].depthScale;
	}
	viewParams.shadowParams = {
		kShadowDepthBiasTexels,
		kShadowNormalOffsetTexels,
		static_cast<float>(cascades.count),
		1.0f / static_cast<float>(cascades.mapSize),
	};
	return viewParams;
}

} // namespace eos::render
