#include "eos/render/shadow_system.h"

#include <algorithm>
#include <cmath>

#include "eos/gpu/upload_ring.h"
#include "eos/render/draw_list.h"
#include "eos/render/draw_submit.h"
#include "eos/render/render_passes.h"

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

Result<void> ShadowSystem::initialize(wgpu::Device device, wgpu::BindGroupLayout viewLayout, wgpu::Buffer viewBuffer) {
	device_ = std::move(device);
	wgpu::TextureDescriptor descriptor{};
	descriptor.label = "shadow cascades";
	descriptor.size = {kShadowMapSize, kShadowMapSize, kShadowCascadeCount};
	descriptor.format = wgpu::TextureFormat::Depth32Float;
	descriptor.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
	descriptor.dimension = wgpu::TextureDimension::e2D;
	descriptor.mipLevelCount = 1;
	descriptor.sampleCount = 1;
	shadowTexture_ = device_.CreateTexture(&descriptor);
	if (!shadowTexture_)
		return makeError("failed to create the shadow map", "eos.render");

	wgpu::TextureViewDescriptor arrayView{};
	arrayView.label = "shadow array view";
	arrayView.format = wgpu::TextureFormat::Depth32Float;
	arrayView.dimension = wgpu::TextureViewDimension::e2DArray;
	arrayView.baseMipLevel = 0;
	arrayView.mipLevelCount = 1;
	arrayView.baseArrayLayer = 0;
	arrayView.arrayLayerCount = kShadowCascadeCount;
	shadowArrayView_ = shadowTexture_.CreateView(&arrayView);
	for (uint32_t cascade = 0; cascade < kShadowCascadeCount; ++cascade) {
		wgpu::TextureViewDescriptor layerView{};
		layerView.label = "shadow cascade view";
		layerView.format = wgpu::TextureFormat::Depth32Float;
		layerView.dimension = wgpu::TextureViewDimension::e2D;
		layerView.baseMipLevel = 0;
		layerView.mipLevelCount = 1;
		layerView.baseArrayLayer = cascade;
		layerView.arrayLayerCount = 1;
		shadowCascadeViews_[cascade] = shadowTexture_.CreateView(&layerView);
	}

	wgpu::SamplerDescriptor sampler{};
	sampler.label = "shadow comparison sampler";
	sampler.addressModeU = wgpu::AddressMode::ClampToEdge;
	sampler.addressModeV = wgpu::AddressMode::ClampToEdge;
	sampler.addressModeW = wgpu::AddressMode::ClampToEdge;
	sampler.magFilter = wgpu::FilterMode::Linear;
	sampler.minFilter = wgpu::FilterMode::Linear;
	sampler.mipmapFilter = wgpu::MipmapFilterMode::Linear;
	sampler.compare = wgpu::CompareFunction::Greater;
	shadowSampler_ = device_.CreateSampler(&sampler);
	if (!shadowArrayView_ || !shadowSampler_)
		return makeError("failed to create shadow resources", "eos.render");

	wgpu::TextureDescriptor placeholderDescriptor{};
	placeholderDescriptor.label = "shadow casting placeholder";
	placeholderDescriptor.size = {1, 1, 1};
	placeholderDescriptor.format = wgpu::TextureFormat::Depth32Float;
	placeholderDescriptor.usage = wgpu::TextureUsage::TextureBinding;
	placeholderDescriptor.dimension = wgpu::TextureDimension::e2D;
	placeholderDescriptor.mipLevelCount = 1;
	placeholderDescriptor.sampleCount = 1;
	shadowPlaceholderTexture_ = device_.CreateTexture(&placeholderDescriptor);
	if (!shadowPlaceholderTexture_)
		return makeError("failed to create the shadow-casting placeholder", "eos.render");
	wgpu::TextureViewDescriptor placeholderView{};
	placeholderView.label = "shadow casting placeholder view";
	placeholderView.format = wgpu::TextureFormat::Depth32Float;
	placeholderView.dimension = wgpu::TextureViewDimension::e2DArray;
	placeholderView.baseMipLevel = 0;
	placeholderView.mipLevelCount = 1;
	placeholderView.baseArrayLayer = 0;
	placeholderView.arrayLayerCount = 1;
	shadowPlaceholderView_ = shadowPlaceholderTexture_.CreateView(&placeholderView);
	if (!shadowPlaceholderView_)
		return makeError("failed to create the shadow-casting placeholder view", "eos.render");

	wgpu::BindGroupEntry entries[3]{};
	entries[0].binding = 0;
	entries[0].buffer = viewBuffer;
	entries[0].size = sizeof(ViewParams);
	entries[1].binding = 1;
	entries[1].textureView = shadowPlaceholderView_;
	entries[2].binding = 2;
	entries[2].sampler = shadowSampler_;
	wgpu::BindGroupDescriptor bindGroupDescriptor{};
	bindGroupDescriptor.label = "shadow-casting bind group";
	bindGroupDescriptor.layout = viewLayout;
	bindGroupDescriptor.entryCount = 3;
	bindGroupDescriptor.entries = entries;
	shadowCastingBindGroup_ = device_.CreateBindGroup(&bindGroupDescriptor);
	if (!shadowCastingBindGroup_)
		return makeError("failed to create shadow-casting bind group", "eos.render");
	return {};
}

void ShadowSystem::release() noexcept {
	shadowCastingBindGroup_ = {};
	shadowPlaceholderView_ = {};
	shadowPlaceholderTexture_ = {};
	shadowSampler_ = {};
	shadowCascadeViews_ = {};
	shadowArrayView_ = {};
	shadowTexture_ = {};
	casterBounds_.clear();
	cascades_ = {};
	device_ = nullptr;
}

void ShadowSystem::beginFrame() noexcept { casterBounds_.clear(); }

void ShadowSystem::collectCasters(std::span<const DrawListEntry> entries, bool shadows) {
	casterBounds_.clear();
	if (!shadows)
		return;
	casterBounds_.reserve(entries.size());
	for (const DrawListEntry& entry : entries) {
		if (!entry.item.drawable || !entry.pass(eos::material::PassKind::Shadow).eligible)
			continue;
		if (!entry.bounds.valid())
			continue;
		casterBounds_.push_back(entry.bounds);
	}
}

Result<void> ShadowSystem::update(
	eos::gpu::UploadRing& upload,
	wgpu::Buffer viewBuffer,
	wgpu::Buffer passParamsBuffer,
	std::span<const uint32_t> passParamsOffsets,
	const eos::world::Camera& camera,
	const eos::world::DirectionalLight& light,
	float ambientFraction,
	float aspect,
	uint32_t width,
	uint32_t height,
	bool shadows) {
	cascades_ = computeShadowCascades(camera, light, aspect, kShadowCascadeCount, kShadowMapSize, casterBounds_);
	ViewParams viewParams = packViewParams(camera, light, ambientFraction, cascades_, width, height);
	if (!shadows)
		viewParams.shadowParams.z = 0.0f;
	if (auto result = upload.write(viewBuffer, 0, &viewParams, sizeof(viewParams)); !result)
		return result;

	const float proj11 = camera.projection(aspect)(1, 1);
	const auto writePassParams = [&](uint32_t slot, const eos::math::Mat4f& viewProj, uint32_t cascade) {
		PassParams params{};
		params.passViewProj = viewProj;
		params.viewport = {
			static_cast<float>(width),
			static_cast<float>(height),
			1.0f / static_cast<float>(width),
			1.0f / static_cast<float>(height)};
		params.outline = {proj11, 1.0f, 0.0f, 0.0f};
		params.cascadeIndex = cascade;
		return upload.write(passParamsBuffer, passParamsOffsets[slot], &params, sizeof(params));
	};
	for (uint32_t slot = 0; slot < 4; ++slot) {
		if (slot >= passParamsOffsets.size())
			return makeError("shadow pass parameter slots are incomplete", "eos.render");
		if (auto result = writePassParams(slot, viewParams.viewProj, 0); !result)
			return result;
	}
	for (uint32_t index = 0; index < kShadowCascadeCount; ++index) {
		if (4 + index >= passParamsOffsets.size())
			return makeError("shadow cascade pass parameter slots are incomplete", "eos.render");
		if (auto result = writePassParams(4 + index, cascades_.cascades[index].lightViewProjection, index); !result)
			return result;
	}
	return {};
}

Result<void> ShadowSystem::addPasses(
	FrameGraph& graph,
	FrameTextureHandle csm,
	wgpu::BindGroup passParamsBindGroup,
	std::span<const uint32_t> passParamsOffsets,
	wgpu::BindGroup objectBindGroup,
	std::span<const Batch> batches,
	DrawRecorder* drawRecorder,
	eos::gpu::FrameStats* stats) {
	ShadowPassInputs inputs;
	inputs.cascadeViews = std::span<const wgpu::TextureView>(shadowCascadeViews_.data(), shadowCascadeViews_.size());
	inputs.shadowCastingBindGroup = shadowCastingBindGroup_;
	inputs.passParamsBindGroup = passParamsBindGroup;
	inputs.passParamsOffsets = passParamsOffsets;
	inputs.objectBindGroup = objectBindGroup;
	inputs.batches = batches;
	inputs.stats = stats;
	inputs.drawRecorder = drawRecorder;
	inputs.csm = csm;
	ShadowPass{}.addToFrameGraph(graph, std::move(inputs));
	return {};
}

namespace {

[[nodiscard]] eos::math::Vec3f cameraForward(const world::Camera& camera) noexcept {
	const eos::math::Vec3f forward = camera.target - camera.position;
	const float length = eos::math::length(forward);
	if (length <= 1.0e-6f)
		return {0.0f, 0.0f, -1.0f};
	return forward / length;
}

[[nodiscard]] eos::math::Vec3f chooseUp(const eos::math::Vec3f& forward) noexcept {
	const float upDot = std::abs(eos::math::dot(forward, {0.0f, 1.0f, 0.0f}));
	return upDot > 0.99f ? eos::math::Vec3f{0.0f, 0.0f, 1.0f} : eos::math::Vec3f{0.0f, 1.0f, 0.0f};
}

[[nodiscard]] std::array<eos::math::Vec3f, 8>
frustumCorners(const world::Camera& camera, float aspect, float nearPlane, float farPlane) {
	const eos::math::Vec3f forward = cameraForward(camera);
	const eos::math::Vec3f right = eos::math::normalize(eos::math::cross(forward, chooseUp(forward)));
	const eos::math::Vec3f up = eos::math::cross(right, forward);
	const float tanHalf = std::tan(camera.fovYRadians * 0.5f);

	std::array<eos::math::Vec3f, 8> corners{};
	uint32_t index = 0;
	for (const float distance : {nearPlane, farPlane}) {
		const float halfHeight = tanHalf * distance;
		const float halfWidth = halfHeight * aspect;
		const eos::math::Vec3f center = camera.position + forward * distance;
		for (const float x : {-1.0f, 1.0f}) {
			for (const float y : {-1.0f, 1.0f}) {
				corners[index++] = center + right * (halfWidth * x) + up * (halfHeight * y);
			}
		}
	}
	return corners;
}

} // namespace

std::array<float, kShadowCascadeCount> cascadeSplitDistances(float nearPlane, float farPlane, uint32_t cascadeCount) {
	cascadeCount = std::clamp(cascadeCount, 1u, kShadowCascadeCount);
	nearPlane = std::max(nearPlane, 1.0e-4f);
	farPlane = std::max(farPlane, nearPlane + 1.0e-3f);

	std::array<float, kShadowCascadeCount> splits{};
	for (uint32_t index = 0; index < kShadowCascadeCount; ++index) {
		if (index >= cascadeCount) {
			splits[index] = farPlane;
			continue;
		}
		const float ratio = static_cast<float>(index + 1) / static_cast<float>(cascadeCount);
		const float logarithmic = nearPlane * std::pow(farPlane / nearPlane, ratio);
		const float linear = nearPlane + (farPlane - nearPlane) * ratio;
		splits[index] = linear + (logarithmic - linear) * 0.75f;
	}
	splits[cascadeCount - 1] = farPlane;
	return splits;
}

namespace {

template <class ReachFn>
[[nodiscard]] ShadowCascades fitCascades(
	const world::Camera& camera,
	const world::DirectionalLight& light,
	float aspect,
	uint32_t cascadeCount,
	uint32_t mapSize,
	ReachFn&& reachFor) {
	ShadowCascades result;
	result.count = std::clamp(cascadeCount, 1u, kShadowCascadeCount);
	result.mapSize = std::max(mapSize, 1u);

	const std::array<float, kShadowCascadeCount> splits =
		cascadeSplitDistances(camera.nearPlane, camera.shadowDistance, result.count);
	const float splitNear = camera.nearPlane;
	aspect = std::max(aspect, 1.0e-3f);

	eos::math::Vec3f lightForward = -light.direction;
	const float lightLength = eos::math::length(lightForward);
	lightForward = lightLength > 1.0e-6f ? lightForward / lightLength : eos::math::Vec3f{0.0f, -1.0f, 0.0f};
	const eos::math::Vec3f lightUp = chooseUp(lightForward);
	// A camera-independent orientation keeps the texel grid fixed as the view
	// camera moves.
	const eos::math::Vec3f lightSide = eos::math::normalize(eos::math::cross(lightForward, lightUp));
	const eos::math::Vec3f lightTrueUp = eos::math::cross(lightSide, lightForward);

	for (uint32_t index = 0; index < result.count; ++index) {
		const float nearPlane = index == 0 ? splitNear : splits[index - 1];
		const float farPlane = splits[index];
		const std::array<eos::math::Vec3f, 8> corners = frustumCorners(camera, aspect, nearPlane, farPlane);

		eos::math::Vec3f center{};
		for (const eos::math::Vec3f& corner : corners)
			center += corner;
		center /= static_cast<float>(corners.size());

		float radius = 0.0f;
		for (const eos::math::Vec3f& corner : corners)
			radius = std::max(radius, eos::math::length(corner - center));
		radius = std::max(radius * 1.05f, 1.0e-3f);

		const float texelWorld = 2.0f * radius / static_cast<float>(result.mapSize);
		const float centerSide = eos::math::dot(center, lightSide);
		const float centerUp = eos::math::dot(center, lightTrueUp);
		const float centerForward = eos::math::dot(center, lightForward);
		const float snappedX = std::floor(centerSide / texelWorld) * texelWorld;
		const float snappedY = std::floor(centerUp / texelWorld) * texelWorld;

		// The light eye has no side/up component: the projection window is
		// centred on the snapped light-space coordinate, so it only ever jumps
		// by whole texels. The z offset includes any caster reach toward the
		// light that lies outside the cascade sphere.
		const float casterReach = std::max(reachFor(center, radius, lightForward, lightSide, lightTrueUp), 0.0f);
		const float eyeOffset = 2.0f * radius + casterReach;
		const eos::math::Vec3f eye = lightForward * (centerForward - eyeOffset);
		const eos::math::Mat4f lightView = eos::math::lookAt(eye, eye + lightForward, lightUp);
		const float nearDistance = 1.0e-3f;
		const float farDistance = eyeOffset + radius;
		const eos::math::Mat4f projection = eos::math::orthographicReverseZ(
			snappedX - radius, snappedX + radius, snappedY - radius, snappedY + radius, nearDistance, farDistance);

		ShadowCascade& cascade = result.cascades[index];
		cascade.lightViewProjection = projection * lightView;
		cascade.splitDistance = farPlane;
		cascade.texelWorldSize = texelWorld;
		cascade.depthScale = 1.0f / (farDistance - nearDistance);
		cascade.center = center;
		cascade.radius = radius;
	}

	return result;
}

} // namespace

ShadowCascades computeShadowCascades(
	const world::Camera& camera,
	const world::DirectionalLight& light,
	float aspect,
	uint32_t cascadeCount,
	uint32_t mapSize,
	float casterReach) {
	return fitCascades(
		camera,
		light,
		aspect,
		cascadeCount,
		mapSize,
		[casterReach](
			const eos::math::Vec3f&, float, const eos::math::Vec3f&, const eos::math::Vec3f&, const eos::math::Vec3f&) {
			return casterReach;
		});
}

ShadowCascades computeShadowCascades(
	const world::Camera& camera,
	const world::DirectionalLight& light,
	float aspect,
	uint32_t cascadeCount,
	uint32_t mapSize,
	std::span<const eos::math::AABB> casterBounds) {
	return fitCascades(
		camera,
		light,
		aspect,
		cascadeCount,
		mapSize,
		[casterBounds](
			const eos::math::Vec3f& center,
			float radius,
			const eos::math::Vec3f& lightForward,
			const eos::math::Vec3f& lightSide,
			const eos::math::Vec3f& lightTrueUp) {
			const float centerSide = eos::math::dot(center, lightSide);
			const float centerUp = eos::math::dot(center, lightTrueUp);
			const eos::math::Vec3f absSide{std::abs(lightSide.x), std::abs(lightSide.y), std::abs(lightSide.z)};
			const eos::math::Vec3f absUp{std::abs(lightTrueUp.x), std::abs(lightTrueUp.y), std::abs(lightTrueUp.z)};
			float reach = 0.0f;
			for (const eos::math::AABB& bounds : casterBounds) {
				if (!bounds.valid())
					continue;
				const eos::math::Vec3f boundsCenter = (bounds.min + bounds.max) * 0.5f;
				const eos::math::Vec3f boundsHalf = (bounds.max - bounds.min) * 0.5f;
				const float sideRadius = eos::math::dot(boundsHalf, absSide);
				const float upRadius = eos::math::dot(boundsHalf, absUp);
				const float side = eos::math::dot(boundsCenter, lightSide);
				const float up = eos::math::dot(boundsCenter, lightTrueUp);
				if (side + sideRadius < centerSide - radius || side - sideRadius > centerSide + radius ||
					up + upRadius < centerUp - radius || up - upRadius > centerUp + radius) {
					continue;
				}
				float minAlong = 3.402823466e+38f;
				for (int corner = 0; corner < 8; ++corner) {
					const eos::math::Vec3f point{
						(corner & 1) ? bounds.max.x : bounds.min.x,
						(corner & 2) ? bounds.max.y : bounds.min.y,
						(corner & 4) ? bounds.max.z : bounds.min.z,
					};
					minAlong = std::min(minAlong, eos::math::dot(point - center, lightForward));
				}
				reach = std::max(reach, -minAlong - radius);
			}
			return reach;
		});
}

} // namespace eos::render
