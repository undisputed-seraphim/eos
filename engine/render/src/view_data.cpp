#include "eos/render/view_data.h"

#include <algorithm>

#include "eos/gpu/upload_ring.h"

namespace eos::render {

ViewParams packViewParams(
	const world::Camera& camera,
	const world::DirectionalLight& light,
	float ambientFraction,
	const ShadowCascades& cascades,
	uint32_t width,
	uint32_t height) {
	const eos::math::Vec3f lightDirection = eos::math::normalize(light.direction);
	const float aspect = height != 0 ? static_cast<float>(width) / static_cast<float>(height) : 1.0f;

	ViewParams viewParams{};
	viewParams.viewProj = camera.projection(aspect) * camera.view();
	viewParams.view = camera.view();
	viewParams.lightDirIntensity = {lightDirection, light.illuminance};
	viewParams.lightColor = {light.color, 1.0f};
	viewParams.cameraPosExposure = {camera.position, camera.exposure()};
	viewParams.ambient = {light.color * (light.illuminance * ambientFraction), 0.0f};

	const uint32_t active = std::clamp(cascades.count, 1u, kShadowCascadeCount);
	for (uint32_t index = 0; index < kShadowCascadeCount; ++index) {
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

Result<void> ViewDataBuilder::update(
	eos::gpu::UploadRing& upload,
	wgpu::Buffer viewBuffer,
	wgpu::Buffer passParamsBuffer,
	std::span<const uint32_t> passParamsOffsets,
	const eos::world::Camera& camera,
	const eos::world::DirectionalLight& light,
	float ambientFraction,
	const ShadowCascades& cascades,
	uint32_t width,
	uint32_t height,
	bool shadows) const {
	const float aspect = static_cast<float>(width) / static_cast<float>(height);
	ViewParams params = packViewParams(camera, light, ambientFraction, cascades, width, height);
	if (!shadows)
		params.shadowParams.z = 0.0f;
	if (auto result = upload.write(viewBuffer, 0, &params, sizeof(params)); !result)
		return result;

	const float proj11 = camera.projection(aspect)(1, 1);
	for (uint32_t slot = 0; slot < 4; ++slot) {
		if (slot >= passParamsOffsets.size())
			return makeError("view pass parameter slots are incomplete", "eos.render");
		PassParams passParams{};
		passParams.passViewProj = params.viewProj;
		passParams.viewport = {
			static_cast<float>(width),
			static_cast<float>(height),
			1.0f / static_cast<float>(width),
			1.0f / static_cast<float>(height)};
		passParams.outline = {proj11, 1.0f, 0.0f, 0.0f};
		passParams.cascadeIndex = 0;
		if (auto result = upload.write(passParamsBuffer, passParamsOffsets[slot], &passParams, sizeof(passParams));
			!result) {
			return result;
		}
	}
	return {};
}

} // namespace eos::render
