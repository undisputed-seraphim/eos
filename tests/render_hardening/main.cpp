#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include <boost/json.hpp>

#include "eos/assets/gltf.h"
#include "eos/builtin_materials/materials.h"
#include "eos/core/log.h"
#include "eos/gpu/callback.h"
#include "eos/render/frame_data.h"
#include "eos/render/fullscreen_pass.h"
#include "eos/render/renderer.h"
#include "eos/world/scene.h"
#include "gltf_scene.h"
#include "headless.h"
#include "sample_content.h"
#include "vrm_scene.h"

#ifndef EOS_FIXTURE_DIR
#define EOS_FIXTURE_DIR "tests/fixtures"
#endif
#ifndef EOS_ASSET_DIR
#define EOS_ASSET_DIR "tests/assets"
#endif

namespace {

using eos::render::FullscreenPassId;

bool checkDeviceErrors(const eos::samples::HeadlessHarness& harness, const char* label) {
	if (harness.context().errorCount() != 0) {
		std::fprintf(stderr, "%s: WebGPU reported %u error(s)\n", label, harness.context().errorCount());
		return false;
	}
	return true;
}

bool waitReady(eos::samples::HeadlessHarness& harness, const eos::render::View& view, const char* label) {
	auto result = harness.waitReady(label, view);
	if (!result) {
		std::fprintf(stderr, "%s\n", result.error().message.c_str());
		return false;
	}
	return true;
}

bool testRedundantStateFilter(eos::samples::HeadlessHarness& harness) {
	eos::render::Renderer& renderer = harness.renderer();
	const eos::samples::MeshData cube = eos::samples::makeCubeMesh();
	auto mesh = eos::samples::addSampleMesh(renderer, cube);
	if (!mesh) {
		std::fprintf(stderr, "state filter mesh failed: %s\n", mesh.error().message.c_str());
		return false;
	}
	const uint8_t flat[4] = {255, 255, 255, 255};
	const eos::render::TextureLevelView level{flat, 1, 1};
	const eos::render::MaterialTexture texture{
		"albedoTex", std::span<const eos::render::TextureLevelView>(&level, 1), true};
	eos::render::MaterialDesc desc;
	desc.definition = "lit_pbcel";
	desc.baseColor = {1.0f, 0.6f, 0.45f, 1.0f};
	desc.textures = std::span<const eos::render::MaterialTexture>(&texture, 1);
	auto material = renderer.addMaterial(desc);
	if (!material) {
		std::fprintf(stderr, "state filter material failed: %s\n", material.error().message.c_str());
		return false;
	}
	eos::world::Scene scene;
	scene.camera.position = {0.0f, 0.0f, 5.0f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	for (uint32_t index = 0; index < 2; ++index) {
		const eos::world::Entity entity = scene.create();
		scene.transforms().setLocal(entity, eos::math::translationMatrix({index * 1.5f - 0.75f, 0.0f, 0.0f}));
		scene.renderables().add(entity, {.mesh = *mesh, .material = *material, .queue = 2000u + index});
	}
	eos::render::View view;
	view.shadows = false;
	view.outputTransform = 0;
	if (auto result = harness.prepare(scene); !result) {
		std::fprintf(stderr, "state filter prepare failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (!waitReady(harness, view, "state filter"))
		return false;
	if (auto result = harness.render(scene, view); !result) {
		std::fprintf(stderr, "state filter render failed: %s\n", result.error().message.c_str());
		return false;
	}
	const eos::gpu::FrameStats& stats = renderer.stats();
	if (stats.forwardDraws != 2 || stats.pipelineBinds != 2 || stats.skippedPipelineBinds < 1 ||
		stats.skippedBindGroups < 1 || stats.skippedStencilReferences < 1 || stats.skippedVertexStreams < 1 ||
		stats.skippedIndexBindings < 1 || stats.bindGroups != 6) {
		std::fprintf(
			stderr,
			"state filter counters mismatch: forwardDraws=%u pipelineBinds=%u bindGroups=%u "
			"skipped(pipe=%u group=%u stencil=%u vertex=%u index=%u)\n",
			stats.forwardDraws,
			stats.pipelineBinds,
			stats.bindGroups,
			stats.skippedPipelineBinds,
			stats.skippedBindGroups,
			stats.skippedStencilReferences,
			stats.skippedVertexStreams,
			stats.skippedIndexBindings);
		return false;
	}
	return checkDeviceErrors(harness, "state filter");
}

bool testFrameGraphCsmEdges(eos::samples::HeadlessHarness& harness) {
	eos::render::Renderer& renderer = harness.renderer();
	const eos::samples::MeshData cube = eos::samples::makeCubeMesh();
	auto mesh = eos::samples::addSampleMesh(renderer, cube);
	if (!mesh) {
		std::fprintf(stderr, "csm mesh failed: %s\n", mesh.error().message.c_str());
		return false;
	}
	const uint8_t flat[4] = {255, 255, 255, 255};
	const eos::render::TextureLevelView level{flat, 1, 1};
	const eos::render::MaterialTexture texture{
		"albedoTex", std::span<const eos::render::TextureLevelView>(&level, 1), true};
	eos::render::MaterialDesc desc;
	desc.definition = "lit_pbcel";
	desc.baseColor = {1.0f, 0.6f, 0.45f, 1.0f};
	desc.textures = std::span<const eos::render::MaterialTexture>(&texture, 1);
	auto material = renderer.addMaterial(desc);
	if (!material) {
		std::fprintf(stderr, "csm material failed: %s\n", material.error().message.c_str());
		return false;
	}
	eos::world::Scene scene;
	scene.camera.position = {0.0f, 0.0f, 5.0f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	scene.lights.keyLight().illuminance = 100000.0f;
	const eos::world::Entity entity = scene.create();
	scene.renderables().add(entity, {.mesh = *mesh, .material = *material});
	eos::render::View view;
	view.shadows = true;
	view.outputTransform = 0;
	if (auto result = harness.prepare(scene); !result) {
		std::fprintf(stderr, "csm prepare failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (!waitReady(harness, view, "csm"))
		return false;
	if (auto result = harness.render(scene, view); !result) {
		std::fprintf(stderr, "csm render failed: %s\n", result.error().message.c_str());
		return false;
	}
	const boost::json::value document = boost::json::parse(renderer.frameGraphJson());
	const boost::json::object& object = document.as_object();
	if (!object.at("validation").as_array().empty()) {
		std::fprintf(stderr, "normal frame graph reported validation diagnostics\n");
		return false;
	}
	int32_t csmIndex = -1;
	for (const boost::json::value& value : object.at("resources").as_array()) {
		const boost::json::object& resource = value.as_object();
		if (resource.at("type") == "texture" && resource.at("label") == "shadow cascades") {
			if (!resource.at("imported").as_bool()) {
				std::fprintf(stderr, "csm resource was not imported\n");
				return false;
			}
			csmIndex = static_cast<int32_t>(resource.at("index").as_int64());
		}
	}
	if (csmIndex < 0) {
		std::fprintf(stderr, "csm resource missing from frame graph dump\n");
		return false;
	}
	bool shadowWrites = false;
	bool forwardReads = false;
	for (const boost::json::value& value : object.at("passes").as_array()) {
		const boost::json::object& pass = value.as_object();
		const std::string_view name = pass.at("name").as_string();
		const auto hasIndex = [&](std::string_view field) {
			for (const boost::json::value& entry : pass.at(field).as_array())
				if (entry.as_int64() == csmIndex)
					return true;
			return false;
		};
		if (name == "shadow 0" || name == "shadow 1" || name == "shadow 2" || name == "shadow 3") {
			if (!hasIndex("writes")) {
				std::fprintf(
					stderr, "%.*s did not write the CSM resource\n", static_cast<int>(name.size()), name.data());
				return false;
			}
			if (!pass.at("live").as_bool() || pass.at("sideEffect").as_bool()) {
				std::fprintf(
					stderr,
					"%.*s should be live via its imported write edge, not sideEffect\n",
					static_cast<int>(name.size()),
					name.data());
				return false;
			}
			shadowWrites = true;
		}
		if (name == "forward") {
			if (!hasIndex("reads")) {
				std::fprintf(stderr, "forward pass did not read the CSM resource\n");
				return false;
			}
			forwardReads = true;
		}
	}
	if (!shadowWrites || !forwardReads) {
		std::fprintf(stderr, "CSM edge coverage missing: shadow=%d forward=%d\n", shadowWrites, forwardReads);
		return false;
	}
	return checkDeviceErrors(harness, "csm frame graph");
}

bool testTwoViewFullscreenCache(eos::samples::HeadlessHarness& harness) {
	eos::render::Renderer& renderer = harness.renderer();
	const eos::samples::MeshData cube = eos::samples::makeCubeMesh();
	auto mesh = eos::samples::addSampleMesh(renderer, cube);
	if (!mesh) {
		std::fprintf(stderr, "two-view mesh failed: %s\n", mesh.error().message.c_str());
		return false;
	}
	const uint8_t flat[4] = {255, 255, 255, 255};
	const eos::render::TextureLevelView level{flat, 1, 1};
	const eos::render::MaterialTexture texture{
		"albedoTex", std::span<const eos::render::TextureLevelView>(&level, 1), true};
	eos::render::MaterialDesc desc;
	desc.definition = "lit_pbcel";
	desc.baseColor = {1.0f, 0.6f, 0.45f, 1.0f};
	desc.textures = std::span<const eos::render::MaterialTexture>(&texture, 1);
	auto material = renderer.addMaterial(desc);
	if (!material) {
		std::fprintf(stderr, "two-view material failed: %s\n", material.error().message.c_str());
		return false;
	}
	eos::world::Scene scene;
	scene.camera.position = {0.0f, 0.0f, 5.0f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	scene.lights.keyLight().illuminance = 100000.0f;
	const eos::world::Entity entity = scene.create();
	scene.renderables().add(entity, {.mesh = *mesh, .material = *material});
	eos::render::View bloomView;
	bloomView.outputTransform = 0;
	bloomView.shadows = false;
	bloomView.bloom.enabled = true;
	bloomView.bloom.threshold = 0.0f;
	eos::render::View plainView = bloomView;
	plainView.bloom.enabled = false;
	if (auto result = harness.prepare(scene); !result) {
		std::fprintf(stderr, "two-view prepare failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (!waitReady(harness, bloomView, "two-view bloom"))
		return false;
	const auto renderView = [&](const eos::render::View& view) {
		return renderer.render(
			scene, view, harness.targetView(), wgpu::TextureFormat::RGBA8Unorm, harness.width(), harness.height());
	};
	renderer.beginFrame();
	if (auto result = renderView(bloomView); !result) {
		std::fprintf(stderr, "two-view bloom render failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (auto result = renderView(plainView); !result) {
		std::fprintf(stderr, "two-view plain render failed: %s\n", result.error().message.c_str());
		return false;
	}
	const size_t cachedDown = renderer.postBindGroupCacheSize(FullscreenPassId::BloomDown, 0);
	const size_t cachedUp = renderer.postBindGroupCacheSize(FullscreenPassId::BloomUp, 0);
	renderer.beginFrame();
	if (auto result = renderView(bloomView); !result) {
		std::fprintf(stderr, "two-view second bloom render failed: %s\n", result.error().message.c_str());
		return false;
	}
	const uint32_t created = renderer.stats().bindGroupsCreated;
	if (cachedDown == 0 || cachedUp == 0 || created != 0) {
		std::fprintf(
			stderr,
			"two-view bind cache thrashed: cachedDown=%zu cachedUp=%zu recreated=%u\n",
			cachedDown,
			cachedUp,
			created);
		return false;
	}
	return checkDeviceErrors(harness, "two-view");
}

bool testEdgeReadinessKeyedOnGroups(eos::samples::HeadlessHarness& harness) {
	eos::render::Renderer& renderer = harness.renderer();
	eos::world::Scene scene;
	eos::render::View view;
	view.outputTransform = 0;
	eos::render::View bloomView = view;
	bloomView.bloom.enabled = true;
	if (auto result = harness.prepare(scene); !result) {
		std::fprintf(stderr, "edge readiness prepare failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (!waitReady(harness, bloomView, "edge readiness base"))
		return false;
	const eos::render::PipelineRef edgeMaskBefore = renderer.preparedPostPipeline(FullscreenPassId::EdgeMask);
	const eos::render::PipelineRef bloomDownBefore = renderer.preparedPostPipeline(FullscreenPassId::BloomDown);
	const eos::render::PipelineRef bloomUpBefore = renderer.preparedPostPipeline(FullscreenPassId::BloomUp);

	// Reload the edge pack to invalidate only edge pipelines; with no enabled
	// edge group the renderer must not require them for readiness.
	boost::json::value document = boost::json::parse(eos::builtin::materialAssets().edgeJson);
	boost::json::object& materialDoc = document.as_object()["materials"].as_array()[0].as_object();
	boost::json::object& passDoc = materialDoc["passes"].as_array()[0].as_object();
	boost::json::object& variantDoc = passDoc["variants"].as_array()[0].as_object();
	std::string fragment = variantDoc["fragmentWgsl"].as_string().c_str();
	fragment += "\n// edge reload\n";
	variantDoc["fragmentWgsl"] = std::move(fragment);
	if (auto result = renderer.reloadMaterialPack(boost::json::serialize(document)); !result) {
		std::fprintf(stderr, "edge reload failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (!renderer.ready(view, wgpu::TextureFormat::RGBA8Unorm)) {
		std::fprintf(stderr, "edge pipelines were required with no enabled edge group\n");
		return false;
	}
	auto group = renderer.createEdgeGroup();
	if (!group) {
		std::fprintf(stderr, "edge group create failed: %s\n", group.error().message.c_str());
		return false;
	}
	if (auto result = renderer.configureEdgeGroup(*group, {}); !result) {
		std::fprintf(stderr, "edge group configure failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (renderer.ready(view, wgpu::TextureFormat::RGBA8Unorm)) {
		std::fprintf(stderr, "edge pipelines reported ready before recompiling\n");
		return false;
	}
	if (!waitReady(harness, view, "edge reload"))
		return false;
	if (renderer.preparedPostPipeline(FullscreenPassId::EdgeMask) != edgeMaskBefore ||
		renderer.preparedPostPipeline(FullscreenPassId::BloomDown) != bloomDownBefore ||
		renderer.preparedPostPipeline(FullscreenPassId::BloomUp) != bloomUpBefore) {
		std::fprintf(stderr, "edge reload invalidated sibling post pipelines\n");
		return false;
	}
	if (auto result = renderer.destroyEdgeGroup(*group); !result) {
		std::fprintf(stderr, "edge group destroy failed: %s\n", result.error().message.c_str());
		return false;
	}
	return checkDeviceErrors(harness, "edge readiness");
}

bool testSampleSceneMoveAssignment(eos::samples::HeadlessHarness& harness) {
	eos::render::Renderer& renderer = harness.renderer();
	auto gltfAsset = eos::assets::loadGltf(std::string(EOS_ASSET_DIR) + "/DamagedHelmet/DamagedHelmet.gltf");
	if (!gltfAsset) {
		std::fprintf(stderr, "gltf move test load failed: %s\n", gltfAsset.error().message.c_str());
		return false;
	}
	auto gltfFirst = eos::samples::buildGltfScene(renderer, *gltfAsset, 14.0f);
	auto gltfSecond = eos::samples::buildGltfScene(renderer, *gltfAsset, 14.0f);
	if (!gltfFirst || !gltfSecond) {
		std::fprintf(stderr, "gltf move test build failed\n");
		return false;
	}
	eos::samples::GltfScene gltfTarget = std::move(*gltfFirst);
	const eos::world::Scene* secondScene = gltfSecond->scene.get();
	gltfTarget = std::move(*gltfSecond);
	if (gltfTarget.scene.get() != secondScene || (!gltfTarget.instance.root && gltfTarget.instance.entities.empty())) {
		std::fprintf(stderr, "gltf move assignment lost the loaded scene/instance\n");
		return false;
	}
	gltfTarget.view.outputTransform = 0;
	if (auto result = harness.prepare(*gltfTarget.scene); !result) {
		std::fprintf(stderr, "gltf move render prepare failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (!waitReady(harness, gltfTarget.view, "gltf move"))
		return false;
	if (auto result = harness.render(*gltfTarget.scene, gltfTarget.view); !result) {
		std::fprintf(stderr, "gltf move render failed: %s\n", result.error().message.c_str());
		return false;
	}

	auto vrmAsset = eos::assets::loadGltf(std::string(EOS_FIXTURE_DIR) + "/VrmDeform.vrm");
	if (!vrmAsset) {
		std::fprintf(stderr, "vrm move test load failed: %s\n", vrmAsset.error().message.c_str());
		return false;
	}
	eos::samples::VrmViewerOptions options;
	options.shadows = false;
	options.outlines = false;
	auto vrmFirst = eos::samples::buildVrmViewerScene(renderer, *vrmAsset, options);
	auto vrmSecond = eos::samples::buildVrmViewerScene(renderer, *vrmAsset, options);
	if (!vrmFirst || !vrmSecond) {
		std::fprintf(stderr, "vrm move test build failed\n");
		return false;
	}
	eos::samples::VrmViewerScene vrmTarget = std::move(*vrmFirst);
	const eos::world::Scene* vrmSecondScene = vrmSecond->scene.get();
	vrmTarget = std::move(*vrmSecond);
	if (vrmTarget.scene.get() != vrmSecondScene || vrmTarget.instance.materials.empty()) {
		std::fprintf(stderr, "vrm move assignment lost the loaded scene/instance\n");
		return false;
	}
	vrmTarget.view.outputTransform = 0;
	if (auto result = harness.prepare(*vrmTarget.scene); !result) {
		std::fprintf(stderr, "vrm move render prepare failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (!waitReady(harness, vrmTarget.view, "vrm move"))
		return false;
	if (auto result = harness.render(*vrmTarget.scene, vrmTarget.view); !result) {
		std::fprintf(stderr, "vrm move render failed: %s\n", result.error().message.c_str());
		return false;
	}
	return checkDeviceErrors(harness, "scene move");
}

bool testBindGroupCacheBounded(eos::samples::HeadlessHarness& harness) {
	eos::render::Renderer& renderer = harness.renderer();
	const eos::samples::MeshData cube = eos::samples::makeCubeMesh();
	auto mesh = eos::samples::addSampleMesh(renderer, cube);
	if (!mesh) {
		std::fprintf(stderr, "bounded cache mesh failed: %s\n", mesh.error().message.c_str());
		return false;
	}
	const uint8_t flat[4] = {255, 255, 255, 255};
	const eos::render::TextureLevelView level{flat, 1, 1};
	const eos::render::MaterialTexture texture{
		"albedoTex", std::span<const eos::render::TextureLevelView>(&level, 1), true};
	eos::render::MaterialDesc desc;
	desc.definition = "lit_pbcel";
	desc.baseColor = {1.0f, 0.6f, 0.45f, 1.0f};
	desc.textures = std::span<const eos::render::MaterialTexture>(&texture, 1);
	auto material = renderer.addMaterial(desc);
	if (!material) {
		std::fprintf(stderr, "bounded cache material failed: %s\n", material.error().message.c_str());
		return false;
	}
	eos::world::Scene scene;
	scene.camera.position = {0.0f, 0.0f, 5.0f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	scene.lights.keyLight().illuminance = 100000.0f;
	const eos::world::Entity entity = scene.create();
	scene.renderables().add(entity, {.mesh = *mesh, .material = *material});
	eos::render::View view;
	view.outputTransform = 0;
	view.shadows = false;
	view.bloom.enabled = true;
	view.bloom.threshold = 0.0f;
	if (auto result = harness.prepare(scene); !result) {
		std::fprintf(stderr, "bounded cache prepare failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (!waitReady(harness, view, "bounded cache"))
		return false;
	for (uint32_t iteration = 0; iteration < 50; ++iteration) {
		const uint32_t width = 64 + (iteration % 7) * 8;
		const uint32_t height = 64 + (iteration % 5) * 8;
		renderer.beginFrame();
		if (auto result =
				renderer.render(scene, view, harness.targetView(), wgpu::TextureFormat::RGBA8Unorm, width, height);
			!result) {
			std::fprintf(stderr, "bounded cache render failed: %s\n", result.error().message.c_str());
			return false;
		}
		const auto withinCap = [&](FullscreenPassId id, uint32_t group) {
			return renderer.postBindGroupCacheSize(id, group) <= renderer.postBindGroupCacheCapacity(id);
		};
		if (!withinCap(FullscreenPassId::BloomDown, 0) || !withinCap(FullscreenPassId::BloomUp, 0) ||
			!withinCap(FullscreenPassId::Output, 0) || !withinCap(FullscreenPassId::Output, 1)) {
			std::fprintf(
				stderr,
				"post bind-group cache exceeded cap at iteration %u: bloomDown=%zu/%u bloomUp=%zu/%u "
				"out0=%zu/%u out1=%zu/%u\n",
				iteration,
				renderer.postBindGroupCacheSize(FullscreenPassId::BloomDown, 0),
				renderer.postBindGroupCacheCapacity(FullscreenPassId::BloomDown),
				renderer.postBindGroupCacheSize(FullscreenPassId::BloomUp, 0),
				renderer.postBindGroupCacheCapacity(FullscreenPassId::BloomUp),
				renderer.postBindGroupCacheSize(FullscreenPassId::Output, 0),
				renderer.postBindGroupCacheCapacity(FullscreenPassId::Output),
				renderer.postBindGroupCacheSize(FullscreenPassId::Output, 1),
				renderer.postBindGroupCacheCapacity(FullscreenPassId::Output));
			return false;
		}
	}
	return checkDeviceErrors(harness, "bounded cache");
}

bool testPostTargetPooling(eos::samples::HeadlessHarness& harness) {
	eos::render::Renderer& renderer = harness.renderer();
	const eos::samples::MeshData cube = eos::samples::makeCubeMesh();
	auto mesh = eos::samples::addSampleMesh(renderer, cube);
	if (!mesh) {
		std::fprintf(stderr, "pooling mesh failed: %s\n", mesh.error().message.c_str());
		return false;
	}
	const uint8_t flat[4] = {255, 255, 255, 255};
	const eos::render::TextureLevelView level{flat, 1, 1};
	const eos::render::MaterialTexture texture{
		"albedoTex", std::span<const eos::render::TextureLevelView>(&level, 1), true};
	eos::render::MaterialDesc desc;
	desc.definition = "lit_pbcel";
	desc.baseColor = {1.0f, 0.6f, 0.45f, 1.0f};
	desc.textures = std::span<const eos::render::MaterialTexture>(&texture, 1);
	auto material = renderer.addMaterial(desc);
	if (!material) {
		std::fprintf(stderr, "pooling material failed: %s\n", material.error().message.c_str());
		return false;
	}
	auto edgeGroup = renderer.createEdgeGroup();
	if (!edgeGroup) {
		std::fprintf(stderr, "pooling edge group failed: %s\n", edgeGroup.error().message.c_str());
		return false;
	}
	if (auto result = renderer.configureEdgeGroup(*edgeGroup, {}); !result) {
		std::fprintf(stderr, "pooling edge configure failed: %s\n", result.error().message.c_str());
		return false;
	}
	eos::world::Scene scene;
	scene.camera.position = {0.0f, 0.0f, 5.0f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	scene.lights.keyLight().illuminance = 100000.0f;
	const eos::world::Entity entity = scene.create();
	scene.renderables().add(entity, {.mesh = *mesh, .material = *material});
	eos::render::View view;
	view.outputTransform = 0;
	view.shadows = false;
	view.bloom.enabled = true;
	view.bloom.threshold = 0.0f;
	if (auto result = harness.prepare(scene); !result) {
		std::fprintf(stderr, "pooling prepare failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (!waitReady(harness, view, "pooling"))
		return false;
	renderer.beginFrame();
	if (auto result = renderer.render(
			scene, view, harness.targetView(), wgpu::TextureFormat::RGBA8Unorm, harness.width(), harness.height());
		!result) {
		std::fprintf(stderr, "pooling render failed: %s\n", result.error().message.c_str());
		return false;
	}
	const boost::json::value document = boost::json::parse(renderer.frameGraphJson());
	const boost::json::object& object = document.as_object();
	int32_t prepassNormalSlot = -1;
	int32_t hdrResolvedSlot = -1;
	std::vector<int32_t> slots;
	for (const boost::json::value& value : object.at("resources").as_array()) {
		const boost::json::object& resource = value.as_object();
		if (resource.at("type") != "texture")
			continue;
		const int32_t slot = static_cast<int32_t>(resource.at("poolSlot").as_int64());
		const std::string_view label = resource.at("label").as_string();
		if (label == "prepass normal")
			prepassNormalSlot = slot;
		if (label == "hdr resolved")
			hdrResolvedSlot = slot;
		if (slot >= 0 && std::find(slots.begin(), slots.end(), slot) == slots.end())
			slots.push_back(slot);
	}
	if (prepassNormalSlot < 0 || prepassNormalSlot != hdrResolvedSlot) {
		std::fprintf(
			stderr,
			"post targets were not pooled: prepass normal slot=%d hdr resolved slot=%d\n",
			prepassNormalSlot,
			hdrResolvedSlot);
		return false;
	}
	if (slots.size() > 10) {
		std::fprintf(stderr, "edges+bloom frame used %zu pooled texture slots, expected <= 10\n", slots.size());
		return false;
	}
	if (auto result = renderer.destroyEdgeGroup(*edgeGroup); !result) {
		std::fprintf(stderr, "pooling edge destroy failed: %s\n", result.error().message.c_str());
		return false;
	}
	return checkDeviceErrors(harness, "post target pooling");
}

bool testMultiViewPoolEpoch(eos::samples::HeadlessHarness& harness) {
	eos::render::Renderer& renderer = harness.renderer();
	const eos::samples::MeshData cube = eos::samples::makeCubeMesh();
	auto mesh = eos::samples::addSampleMesh(renderer, cube);
	if (!mesh) {
		std::fprintf(stderr, "multiview mesh failed: %s\n", mesh.error().message.c_str());
		return false;
	}
	const uint8_t flat[4] = {255, 255, 255, 255};
	const eos::render::TextureLevelView level{flat, 1, 1};
	const eos::render::MaterialTexture texture{
		"albedoTex", std::span<const eos::render::TextureLevelView>(&level, 1), true};
	eos::render::MaterialDesc desc;
	desc.definition = "lit_pbcel";
	desc.baseColor = {1.0f, 0.6f, 0.45f, 1.0f};
	desc.textures = std::span<const eos::render::MaterialTexture>(&texture, 1);
	auto material = renderer.addMaterial(desc);
	if (!material) {
		std::fprintf(stderr, "multiview material failed: %s\n", material.error().message.c_str());
		return false;
	}
	eos::world::Scene scene;
	scene.camera.position = {0.0f, 0.0f, 5.0f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	scene.lights.keyLight().illuminance = 100000.0f;
	const eos::world::Entity entity = scene.create();
	scene.renderables().add(entity, {.mesh = *mesh, .material = *material});
	eos::render::View view;
	view.outputTransform = 0;
	view.shadows = false;
	view.bloom.enabled = true;
	view.bloom.threshold = 0.0f;
	if (auto result = harness.prepare(scene); !result) {
		std::fprintf(stderr, "multiview prepare failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (!waitReady(harness, view, "multiview"))
		return false;
	const std::array<std::pair<uint32_t, uint32_t>, 4> sizes{{{64, 64}, {72, 72}, {80, 80}, {96, 96}}};
	std::array<wgpu::Texture, 4> targets{};
	std::array<wgpu::TextureView, 4> targetViews{};
	const wgpu::Device& device = harness.context().device();
	for (size_t index = 0; index < sizes.size(); ++index) {
		wgpu::TextureDescriptor descriptor{};
		descriptor.label = "multiview target";
		descriptor.size = {sizes[index].first, sizes[index].second, 1};
		descriptor.format = wgpu::TextureFormat::RGBA8Unorm;
		descriptor.usage = wgpu::TextureUsage::RenderAttachment;
		targets[index] = device.CreateTexture(&descriptor);
		targetViews[index] = targets[index].CreateView();
	}
	const auto renderAll = [&]() -> bool {
		renderer.beginFrame();
		for (size_t index = 0; index < sizes.size(); ++index) {
			if (auto result = renderer.render(
					scene,
					view,
					targetViews[index],
					wgpu::TextureFormat::RGBA8Unorm,
					sizes[index].first,
					sizes[index].second);
				!result) {
				std::fprintf(stderr, "multiview render failed: %s\n", result.error().message.c_str());
				return false;
			}
		}
		return true;
	};
	if (!renderAll())
		return false;
	const uint64_t warmCreations = renderer.frameGraphTextureCreations();
	for (int frame = 0; frame < 3; ++frame) {
		if (!renderAll())
			return false;
	}
	if (renderer.frameGraphTextureCreations() != warmCreations) {
		std::fprintf(
			stderr,
			"multiview frame graph recreated textures: before=%llu after=%llu\n",
			static_cast<unsigned long long>(warmCreations),
			static_cast<unsigned long long>(renderer.frameGraphTextureCreations()));
		return false;
	}
	return checkDeviceErrors(harness, "multi-view pool epoch");
}

bool testPerViewDrawDistanceCulling(eos::samples::HeadlessHarness& harness) {
	eos::render::Renderer& renderer = harness.renderer();
	const eos::samples::MeshData cube = eos::samples::makeCubeMesh();
	auto mesh = eos::samples::addSampleMesh(renderer, cube);
	if (!mesh) {
		std::fprintf(stderr, "cull mesh failed: %s\n", mesh.error().message.c_str());
		return false;
	}
	const uint8_t flat[4] = {255, 255, 255, 255};
	const eos::render::TextureLevelView level{flat, 1, 1};
	const eos::render::MaterialTexture texture{
		"albedoTex", std::span<const eos::render::TextureLevelView>(&level, 1), true};
	eos::render::MaterialDesc desc;
	desc.definition = "lit_pbcel";
	desc.baseColor = {1.0f, 0.6f, 0.45f, 1.0f};
	desc.textures = std::span<const eos::render::MaterialTexture>(&texture, 1);
	auto material = renderer.addMaterial(desc);
	if (!material) {
		std::fprintf(stderr, "cull material failed: %s\n", material.error().message.c_str());
		return false;
	}
	eos::world::Scene scene;
	scene.camera.position = {0.0f, 0.0f, 5.0f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	scene.camera.shadowDistance = 100.0f;
	const eos::world::Entity nearEntity = scene.create();
	scene.renderables().add(nearEntity, {.mesh = *mesh, .material = *material});
	const eos::world::Entity farEntity = scene.create();
	scene.transforms().setLocal(farEntity, eos::math::translationMatrix({0.0f, 0.0f, -10.0f}));
	scene.renderables().add(farEntity, {.mesh = *mesh, .material = *material});
	eos::render::View clipped;
	clipped.outputTransform = 0;
	clipped.shadows = false;
	clipped.drawDistance = 8.0f;
	eos::render::View unlimited = clipped;
	unlimited.drawDistance = 0.0f;
	if (auto result = harness.prepare(scene); !result) {
		std::fprintf(stderr, "cull prepare failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (!waitReady(harness, clipped, "draw distance"))
		return false;
	renderer.beginFrame();
	if (auto result = renderer.render(
			scene, clipped, harness.targetView(), wgpu::TextureFormat::RGBA8Unorm, harness.width(), harness.height());
		!result) {
		std::fprintf(stderr, "clipped render failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (renderer.stats().forwardInstances != 1 || renderer.stats().culledItems != 1) {
		std::fprintf(
			stderr,
			"clipped view counters mismatch: forward=%u culled=%u\n",
			renderer.stats().forwardInstances,
			renderer.stats().culledItems);
		return false;
	}
	// Same application frame / same scene snapshot, different view: the draw
	// list must be culled again for this view.
	if (auto result = renderer.render(
			scene, unlimited, harness.targetView(), wgpu::TextureFormat::RGBA8Unorm, harness.width(), harness.height());
		!result) {
		std::fprintf(stderr, "unlimited render failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (renderer.stats().forwardInstances != 2 || renderer.stats().culledItems != 0) {
		std::fprintf(
			stderr,
			"unlimited view counters mismatch: forward=%u culled=%u\n",
			renderer.stats().forwardInstances,
			renderer.stats().culledItems);
		return false;
	}
	return checkDeviceErrors(harness, "per-view draw distance culling");
}

bool testDepthPrepassFallbackAndEligibility(eos::samples::HeadlessHarness& harness) {
	eos::render::Renderer& renderer = harness.renderer();
	const eos::samples::MeshData cube = eos::samples::makeCubeMesh();
	auto mesh = eos::samples::addSampleMesh(renderer, cube);
	if (!mesh) {
		std::fprintf(stderr, "depth-prepass mesh failed: %s\n", mesh.error().message.c_str());
		return false;
	}
	const uint8_t flat[4] = {255, 255, 255, 255};
	const eos::render::TextureLevelView level{flat, 1, 1};
	const eos::render::MaterialTexture texture{
		"albedoTex", std::span<const eos::render::TextureLevelView>(&level, 1), true};
	eos::render::MaterialDesc opaqueDesc;
	opaqueDesc.definition = "lit_pbcel";
	opaqueDesc.baseColor = {1.0f, 0.6f, 0.45f, 1.0f};
	opaqueDesc.textures = std::span<const eos::render::MaterialTexture>(&texture, 1);
	auto opaqueMaterial = renderer.addMaterial(opaqueDesc);
	if (!opaqueMaterial) {
		std::fprintf(stderr, "depth-prepass material failed: %s\n", opaqueMaterial.error().message.c_str());
		return false;
	}
	eos::world::Scene scene;
	scene.camera.position = {0.0f, 0.0f, 5.0f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	scene.lights.keyLight().illuminance = 100000.0f;
	const eos::world::Entity entity = scene.create();
	scene.renderables().add(entity, {.mesh = *mesh, .material = *opaqueMaterial});
	eos::render::View view;
	view.outputTransform = 0;
	view.shadows = false;
	if (auto result = harness.prepare(scene); !result) {
		std::fprintf(stderr, "depth-prepass prepare failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (!waitReady(harness, view, "depth-prepass base"))
		return false;
	if (auto result = renderer.render(
			scene, view, harness.targetView(), wgpu::TextureFormat::RGBA8Unorm, harness.width(), harness.height());
		!result) {
		std::fprintf(stderr, "depth-prepass base render failed: %s\n", result.error().message.c_str());
		return false;
	}
	const auto totalStatePermutations = [&]() {
		uint32_t total = 0;
		for (const eos::render::DefinitionPipelineSummary& summary : renderer.pipelineSummaries())
			total += summary.statePermutations;
		return total;
	};
	const uint32_t beforeDepthPrepassRequest = totalStatePermutations();
	if (beforeDepthPrepassRequest == 0) {
		std::fprintf(stderr, "depth-prepass base left no cached pipelines\n");
		return false;
	}

	eos::render::View depthView = view;
	depthView.depthPrepass = true;
	renderer.beginFrame();
	// Enabling the flag without a wait must fall back to the normal forward
	// pipeline for the first frame rather than returning an error.
	if (auto result = renderer.render(
			scene, depthView, harness.targetView(), wgpu::TextureFormat::RGBA8Unorm, harness.width(), harness.height());
		!result) {
		std::fprintf(stderr, "first depth-prepass frame failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (renderer.stats().forwardInstances != 1 || renderer.stats().depthPrepassDraws > 1) {
		std::fprintf(
			stderr,
			"depth-prepass fallback counters mismatch: forward=%u prepass=%u\n",
			renderer.stats().forwardInstances,
			renderer.stats().depthPrepassDraws);
		return false;
	}
	// The optional depth pipelines must not be compiled until the first view
	// opts into the prepass; this frame's resolve is what requests them.
	if (totalStatePermutations() <= beforeDepthPrepassRequest) {
		std::fprintf(
			stderr,
			"depth-prepass pipelines were requested before opt-in: before=%u after=%u\n",
			beforeDepthPrepassRequest,
			totalStatePermutations());
		return false;
	}
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
	while (std::chrono::steady_clock::now() < deadline) {
		harness.context().poll();
		if (renderer.preparedPostPipeline(FullscreenPassId::Output))
			break;
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	// Give the depth-prep pipeline callbacks time to complete.
	for (int poll = 0; poll < 100; ++poll) {
		harness.context().poll();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	renderer.beginFrame();
	if (auto result = renderer.render(
			scene, depthView, harness.targetView(), wgpu::TextureFormat::RGBA8Unorm, harness.width(), harness.height());
		!result) {
		std::fprintf(stderr, "second depth-prepass frame failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (renderer.stats().depthPrepassInstances != renderer.stats().forwardInstances ||
		renderer.stats().forwardInstances != 1) {
		std::fprintf(
			stderr,
			"depth-prepass counters mismatch: prepass=%u forward=%u\n",
			renderer.stats().depthPrepassInstances,
			renderer.stats().forwardInstances);
		return false;
	}

	// Alpha-masked materials stay on the normal forward path and are skipped
	// by the depth prepass because the depth-only pipeline has no alpha test.
	eos::render::MaterialDesc alphaDesc = opaqueDesc;
	alphaDesc.alphaCutoff = 0.5f;
	auto alphaMaterial = renderer.addMaterial(alphaDesc);
	if (!alphaMaterial) {
		std::fprintf(stderr, "depth-prepass alpha material failed: %s\n", alphaMaterial.error().message.c_str());
		return false;
	}
	eos::world::Scene alphaScene;
	alphaScene.camera = scene.camera;
	alphaScene.lights = scene.lights;
	const eos::world::Entity alphaEntity = alphaScene.create();
	alphaScene.renderables().add(alphaEntity, {.mesh = *mesh, .material = *alphaMaterial});
	if (auto result = harness.prepare(alphaScene); !result) {
		std::fprintf(stderr, "depth-prepass alpha prepare failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (!waitReady(harness, depthView, "depth-prepass alpha"))
		return false;
	renderer.beginFrame();
	if (auto result = renderer.render(
			alphaScene,
			depthView,
			harness.targetView(),
			wgpu::TextureFormat::RGBA8Unorm,
			harness.width(),
			harness.height());
		!result) {
		std::fprintf(stderr, "depth-prepass alpha render failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (renderer.stats().depthPrepassDraws != 0 || renderer.stats().depthPrepassInstances != 0 ||
		renderer.stats().forwardInstances != 1) {
		std::fprintf(
			stderr,
			"alpha depth-prepass eligibility mismatch: depth=%u/%u forward=%u\n",
			renderer.stats().depthPrepassDraws,
			renderer.stats().depthPrepassInstances,
			renderer.stats().forwardInstances);
		return false;
	}
	return checkDeviceErrors(harness, "depth-prepass fallback");
}

bool testMorphBoundsInflation(eos::samples::HeadlessHarness& harness) {
	eos::render::Renderer& renderer = harness.renderer();
	const eos::samples::MeshData cube = eos::samples::makeCubeMesh();
	std::vector<eos::math::Vec3f> positions;
	std::vector<eos::math::Vec3f> normals;
	std::vector<eos::math::Vec4f> tangents;
	std::vector<eos::math::Vec2f> uvs;
	std::vector<uint32_t> indices = cube.indices;
	for (const eos::render::Vertex& vertex : cube.vertices) {
		positions.push_back(vertex.position);
		normals.push_back(vertex.normal);
		tangents.push_back(vertex.tangent);
		uvs.push_back(vertex.uv);
	}
	std::vector<eos::math::Vec3f> deltaPositions(positions.size(), eos::math::Vec3f{-5.0f, 0.0f, 0.0f});
	const eos::render::MorphTargetDesc morphTarget{deltaPositions, {}, {}};
	eos::render::MeshDesc desc;
	desc.positions = positions;
	desc.normals = normals;
	desc.tangents = tangents;
	desc.uvs = uvs;
	desc.indices = indices;
	desc.morphTargets = std::span<const eos::render::MorphTargetDesc>(&morphTarget, 1);
	auto mesh = renderer.addMesh(desc);
	if (!mesh) {
		std::fprintf(stderr, "morph bounds mesh failed: %s\n", mesh.error().message.c_str());
		return false;
	}
	const uint8_t flat[4] = {255, 255, 255, 255};
	const eos::render::TextureLevelView level{flat, 1, 1};
	const eos::render::MaterialTexture texture{
		"albedoTex", std::span<const eos::render::TextureLevelView>(&level, 1), true};
	eos::render::MaterialDesc materialDesc;
	materialDesc.definition = "lit_pbcel";
	materialDesc.baseColor = {1.0f, 0.6f, 0.45f, 1.0f};
	materialDesc.textures = std::span<const eos::render::MaterialTexture>(&texture, 1);
	auto material = renderer.addMaterial(materialDesc);
	if (!material) {
		std::fprintf(stderr, "morph bounds material failed: %s\n", material.error().message.c_str());
		return false;
	}
	eos::world::Scene scene;
	scene.camera.position = {0.0f, 0.0f, 5.0f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	const eos::world::Entity entity = scene.create();
	// Bind pose sits outside the camera frustum; the morph delta moves it into
	// view. The inflated bounds must keep the item visible.
	scene.transforms().setLocal(entity, eos::math::translationMatrix({5.0f, 0.0f, 0.0f}));
	scene.renderables().add(entity, {.mesh = *mesh, .material = *material});
	eos::render::View view;
	view.outputTransform = 0;
	view.shadows = false;
	if (auto result = harness.prepare(scene); !result) {
		std::fprintf(stderr, "morph bounds prepare failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (!waitReady(harness, view, "morph bounds"))
		return false;
	renderer.beginFrame();
	if (auto result = renderer.render(
			scene, view, harness.targetView(), wgpu::TextureFormat::RGBA8Unorm, harness.width(), harness.height());
		!result) {
		std::fprintf(stderr, "morph bounds render failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (renderer.stats().forwardInstances != 1 || renderer.stats().culledItems != 0) {
		std::fprintf(
			stderr,
			"morph bounds culling mismatch: forward=%u culled=%u\n",
			renderer.stats().forwardInstances,
			renderer.stats().culledItems);
		return false;
	}
	return checkDeviceErrors(harness, "morph bounds");
}

bool testMeshDestroyInvalidatesSnapshot(eos::samples::HeadlessHarness& harness) {
	eos::render::Renderer& renderer = harness.renderer();
	const eos::samples::MeshData cube = eos::samples::makeCubeMesh();
	auto mesh = eos::samples::addSampleMesh(renderer, cube);
	if (!mesh) {
		std::fprintf(stderr, "snapshot mesh failed: %s\n", mesh.error().message.c_str());
		return false;
	}
	const uint8_t flat[4] = {255, 255, 255, 255};
	const eos::render::TextureLevelView level{flat, 1, 1};
	const eos::render::MaterialTexture texture{
		"albedoTex", std::span<const eos::render::TextureLevelView>(&level, 1), true};
	eos::render::MaterialDesc desc;
	desc.definition = "lit_pbcel";
	desc.baseColor = {1.0f, 0.6f, 0.45f, 1.0f};
	desc.textures = std::span<const eos::render::MaterialTexture>(&texture, 1);
	auto material = renderer.addMaterial(desc);
	if (!material) {
		std::fprintf(stderr, "snapshot material failed: %s\n", material.error().message.c_str());
		return false;
	}
	eos::world::Scene scene;
	scene.camera.position = {0.0f, 0.0f, 5.0f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	const eos::world::Entity entity = scene.create();
	scene.renderables().add(entity, {.mesh = *mesh, .material = *material});
	eos::render::View view;
	view.outputTransform = 0;
	view.shadows = false;
	if (auto result = harness.prepare(scene); !result) {
		std::fprintf(stderr, "snapshot prepare failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (!waitReady(harness, view, "snapshot"))
		return false;
	renderer.beginFrame();
	if (auto result = renderer.render(
			scene, view, harness.targetView(), wgpu::TextureFormat::RGBA8Unorm, harness.width(), harness.height());
		!result) {
		std::fprintf(stderr, "snapshot first render failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (renderer.stats().forwardInstances != 1) {
		std::fprintf(stderr, "snapshot first render instances=%u\n", renderer.stats().forwardInstances);
		return false;
	}
	if (auto result = renderer.destroyMesh(*mesh); !result) {
		std::fprintf(stderr, "snapshot mesh destroy failed: %s\n", result.error().message.c_str());
		return false;
	}
	// Same application frame, no beginFrame: the cached snapshot must have been
	// invalidated so the stale mesh handle is skipped rather than dereferenced.
	if (auto result = renderer.render(
			scene, view, harness.targetView(), wgpu::TextureFormat::RGBA8Unorm, harness.width(), harness.height());
		!result) {
		std::fprintf(stderr, "snapshot stale render failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (renderer.stats().forwardInstances != 0 || renderer.stats().unresolvedItems != 1) {
		std::fprintf(
			stderr,
			"snapshot stale counters mismatch: forward=%u unresolved=%u\n",
			renderer.stats().forwardInstances,
			renderer.stats().unresolvedItems);
		return false;
	}
	return checkDeviceErrors(harness, "mesh destroy snapshot");
}

bool testMultiViewBloomBindGroups(eos::samples::HeadlessHarness& harness) {
	eos::render::Renderer& renderer = harness.renderer();
	const eos::samples::MeshData cube = eos::samples::makeCubeMesh();
	auto mesh = eos::samples::addSampleMesh(renderer, cube);
	if (!mesh) {
		std::fprintf(stderr, "bloom-cache mesh failed: %s\n", mesh.error().message.c_str());
		return false;
	}
	const uint8_t flat[4] = {255, 255, 255, 255};
	const eos::render::TextureLevelView level{flat, 1, 1};
	const eos::render::MaterialTexture texture{
		"albedoTex", std::span<const eos::render::TextureLevelView>(&level, 1), true};
	eos::render::MaterialDesc desc;
	desc.definition = "lit_pbcel";
	desc.baseColor = {1.0f, 0.6f, 0.45f, 1.0f};
	desc.textures = std::span<const eos::render::MaterialTexture>(&texture, 1);
	auto material = renderer.addMaterial(desc);
	if (!material) {
		std::fprintf(stderr, "bloom-cache material failed: %s\n", material.error().message.c_str());
		return false;
	}
	eos::world::Scene scene;
	scene.camera.position = {0.0f, 0.0f, 5.0f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	scene.lights.keyLight().illuminance = 100000.0f;
	const eos::world::Entity entity = scene.create();
	scene.renderables().add(entity, {.mesh = *mesh, .material = *material});
	eos::render::View view;
	view.outputTransform = 0;
	view.shadows = false;
	view.bloom.enabled = true;
	view.bloom.threshold = 0.0f;
	if (auto result = harness.prepare(scene); !result) {
		std::fprintf(stderr, "bloom-cache prepare failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (!waitReady(harness, view, "bloom-cache"))
		return false;
	const std::array<std::pair<uint32_t, uint32_t>, 3> sizes{{{512, 512}, {576, 512}, {640, 512}}};
	std::array<wgpu::Texture, 3> targets{};
	std::array<wgpu::TextureView, 3> targetViews{};
	const wgpu::Device& device = harness.context().device();
	for (size_t index = 0; index < sizes.size(); ++index) {
		wgpu::TextureDescriptor descriptor{};
		descriptor.label = "bloom-cache target";
		descriptor.size = {sizes[index].first, sizes[index].second, 1};
		descriptor.format = wgpu::TextureFormat::RGBA8Unorm;
		descriptor.usage = wgpu::TextureUsage::RenderAttachment;
		targets[index] = device.CreateTexture(&descriptor);
		targetViews[index] = targets[index].CreateView();
	}
	const auto renderAll = [&](uint32_t& created) -> bool {
		created = 0;
		renderer.beginFrame();
		for (size_t index = 0; index < sizes.size(); ++index) {
			if (auto result = renderer.render(
					scene,
					view,
					targetViews[index],
					wgpu::TextureFormat::RGBA8Unorm,
					sizes[index].first,
					sizes[index].second);
				!result) {
				std::fprintf(stderr, "bloom-cache render failed: %s\n", result.error().message.c_str());
				return false;
			}
			created += renderer.stats().bindGroupsCreated;
		}
		return true;
	};
	uint32_t created = 0;
	if (!renderAll(created))
		return false;
	const size_t downCached = renderer.postBindGroupCacheSize(FullscreenPassId::BloomDown, 0);
	const size_t upCached = renderer.postBindGroupCacheSize(FullscreenPassId::BloomUp, 0);
	if (downCached <= 16 || upCached <= 16) {
		std::fprintf(stderr, "three bloom views did not fill past 16 bind groups: %zu/%zu\n", downCached, upCached);
		return false;
	}
	if (!renderAll(created))
		return false;
	if (created != 0) {
		std::fprintf(stderr, "three-view bloom bind groups were recreated every frame: %u\n", created);
		return false;
	}
	return checkDeviceErrors(harness, "multi-view bloom bind groups");
}

bool testBloomLevel0Support(eos::samples::HeadlessHarness& harness) {
	const wgpu::Device& device = harness.context().device();
	const wgpu::Queue& queue = harness.context().queue();
	constexpr uint32_t kSourceSize = 16;
	constexpr uint32_t kTargetSize = 8;

	std::vector<uint8_t> sourcePixels(static_cast<size_t>(kSourceSize) * kSourceSize * 4, 0);
	const size_t hot = (static_cast<size_t>(8) * kSourceSize + 8) * 4;
	sourcePixels[hot + 0] = 255;
	sourcePixels[hot + 1] = 255;
	sourcePixels[hot + 2] = 255;
	sourcePixels[hot + 3] = 255;

	wgpu::TextureDescriptor sourceDescriptor{};
	sourceDescriptor.label = "bloom support source";
	sourceDescriptor.size = {kSourceSize, kSourceSize, 1};
	sourceDescriptor.format = wgpu::TextureFormat::RGBA8Unorm;
	sourceDescriptor.usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst;
	wgpu::Texture source = device.CreateTexture(&sourceDescriptor);
	if (!source) {
		std::fprintf(stderr, "bloom support: source texture creation failed\n");
		return false;
	}
	wgpu::TexelCopyTextureInfo sourceDst{};
	sourceDst.texture = source;
	sourceDst.mipLevel = 0;
	sourceDst.origin = {0, 0, 0};
	sourceDst.aspect = wgpu::TextureAspect::All;
	wgpu::TexelCopyBufferLayout sourceLayout{};
	sourceLayout.offset = 0;
	sourceLayout.bytesPerRow = kSourceSize * 4;
	sourceLayout.rowsPerImage = kSourceSize;
	wgpu::Extent3D sourceExtent{kSourceSize, kSourceSize, 1};
	queue.WriteTexture(&sourceDst, sourcePixels.data(), sourcePixels.size(), &sourceLayout, &sourceExtent);

	wgpu::TextureDescriptor targetDescriptor{};
	targetDescriptor.label = "bloom support target";
	targetDescriptor.size = {kTargetSize, kTargetSize, 1};
	targetDescriptor.format = wgpu::TextureFormat::RGBA16Float;
	targetDescriptor.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::CopySrc;
	wgpu::Texture target = device.CreateTexture(&targetDescriptor);
	if (!target) {
		std::fprintf(stderr, "bloom support: target texture creation failed\n");
		return false;
	}
	wgpu::TextureView sourceView = source.CreateView();
	wgpu::TextureView targetView = target.CreateView();

	eos::render::BloomParams params{};
	params.settings = {0.0f, 0.0f, 1.0f, 1.0f};
	params.texel = {1.0f / kSourceSize, 1.0f / kSourceSize, 0.0f, 0.0f};
	wgpu::BufferDescriptor paramsDescriptor{};
	paramsDescriptor.label = "bloom support params";
	paramsDescriptor.size = sizeof(params);
	paramsDescriptor.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
	wgpu::Buffer paramsBuffer = device.CreateBuffer(&paramsDescriptor);
	queue.WriteBuffer(paramsBuffer, 0, &params, sizeof(params));

	wgpu::SamplerDescriptor samplerDescriptor{};
	samplerDescriptor.label = "bloom support sampler";
	samplerDescriptor.addressModeU = wgpu::AddressMode::ClampToEdge;
	samplerDescriptor.addressModeV = wgpu::AddressMode::ClampToEdge;
	samplerDescriptor.addressModeW = wgpu::AddressMode::ClampToEdge;
	samplerDescriptor.magFilter = wgpu::FilterMode::Linear;
	samplerDescriptor.minFilter = wgpu::FilterMode::Linear;
	wgpu::Sampler sampler = device.CreateSampler(&samplerDescriptor);

	eos::render::FullscreenPass pass;
	eos::render::FullscreenPassConfig config;
	config.label = "bloom support";
	config.owner = eos::render::PipelineOwner::BloomDown;
	config.renderPass = eos::render::RenderPassType::Bloom;
	config.materialName = "lit_bloom_down";
	config.groupCount = 1;
	config.groups[0].bindingCount = 3;
	config.groups[0].bindings[0] = {
		0, eos::render::FullscreenBindingKind::UniformBuffer, 0, sizeof(eos::render::BloomParams)};
	config.groups[0].bindings[1] = {1, eos::render::FullscreenBindingKind::Texture, 0, 0};
	config.groups[0].bindings[2] = {2, eos::render::FullscreenBindingKind::Sampler, 0, 0};
	if (auto result = pass.initialize(device, eos::builtin::materialAssets().bloomDownJson, std::move(config));
		!result) {
		std::fprintf(stderr, "bloom support pass init failed: %s\n", result.error().message.c_str());
		return false;
	}
	eos::render::PipelineRegistry registry;
	eos::gpu::PipelineCache pipelines;
	auto ref = pass.requestPipeline(device, registry, pipelines, wgpu::TextureFormat::RGBA16Float);
	if (!ref) {
		std::fprintf(stderr, "bloom support pipeline request failed: %s\n", ref.error().message.c_str());
		return false;
	}
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
	while (!pipelines.get(ref->pipelineId) && !pipelines.failed(ref->pipelineId) &&
		   std::chrono::steady_clock::now() < deadline) {
		harness.context().poll();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	wgpu::RenderPipeline pipeline = pipelines.get(ref->pipelineId);
	if (!pipeline) {
		std::fprintf(stderr, "bloom support pipeline did not become ready\n");
		return false;
	}

	eos::render::FullscreenPassBindings bindings;
	bindings.buffers[0] = paramsBuffer;
	bindings.views[0] = sourceView;
	bindings.sampler = sampler;
	auto group = pass.ensureBindGroup(device, 0, bindings);
	if (!group) {
		std::fprintf(stderr, "bloom support bind group failed: %s\n", group.error().message.c_str());
		return false;
	}

	wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
	wgpu::RenderPassColorAttachment attachment{};
	attachment.view = targetView;
	attachment.loadOp = wgpu::LoadOp::Clear;
	attachment.storeOp = wgpu::StoreOp::Store;
	attachment.clearValue = {0.0, 0.0, 0.0, 0.0};
	wgpu::RenderPassDescriptor renderPass{};
	renderPass.label = "bloom support pass";
	renderPass.colorAttachmentCount = 1;
	renderPass.colorAttachments = &attachment;
	{
		wgpu::RenderPassEncoder encoderPass = encoder.BeginRenderPass(&renderPass);
		encoderPass.SetPipeline(pipeline);
		encoderPass.SetBindGroup(0, *group);
		encoderPass.Draw(3);
		encoderPass.End();
	}

	constexpr uint32_t kRowBytes = 256;
	wgpu::BufferDescriptor readDescriptor{};
	readDescriptor.label = "bloom support readback";
	readDescriptor.size = static_cast<uint64_t>(kRowBytes) * kTargetSize;
	readDescriptor.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead;
	wgpu::Buffer readback = device.CreateBuffer(&readDescriptor);
	wgpu::TexelCopyTextureInfo copySource{};
	copySource.texture = target;
	copySource.mipLevel = 0;
	copySource.origin = {0, 0, 0};
	copySource.aspect = wgpu::TextureAspect::All;
	wgpu::TexelCopyBufferInfo copyDst{};
	copyDst.buffer = readback;
	copyDst.layout.offset = 0;
	copyDst.layout.bytesPerRow = kRowBytes;
	copyDst.layout.rowsPerImage = kTargetSize;
	wgpu::Extent3D copyExtent{kTargetSize, kTargetSize, 1};
	encoder.CopyTextureToBuffer(&copySource, &copyDst, &copyExtent);
	wgpu::CommandBuffer commands = encoder.Finish();
	queue.Submit(1, &commands);

	bool mapped = false;
	readback.MapAsync(
		wgpu::MapMode::Read,
		0,
		readDescriptor.size,
		eos::gpu::callbackMode(),
		[&mapped](wgpu::MapAsyncStatus status, wgpu::StringView) { mapped = status == wgpu::MapAsyncStatus::Success; });
	const auto mapDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
	while (!mapped && std::chrono::steady_clock::now() < mapDeadline) {
		harness.context().poll();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	if (!mapped) {
		std::fprintf(stderr, "bloom support readback map failed\n");
		return false;
	}
	const auto* mappedBytes = static_cast<const uint8_t*>(readback.GetConstMappedRange(0, readDescriptor.size));
	uint32_t nonzeroPixels = 0;
	if (mappedBytes != nullptr) {
		for (uint32_t y = 0; y < kTargetSize; ++y) {
			for (uint32_t x = 0; x < kTargetSize; ++x) {
				const size_t offset = static_cast<size_t>(y) * kRowBytes + static_cast<size_t>(x) * 8;
				uint16_t red = 0;
				uint16_t green = 0;
				uint16_t blue = 0;
				std::memcpy(&red, mappedBytes + offset, sizeof(red));
				std::memcpy(&green, mappedBytes + offset + 2, sizeof(green));
				std::memcpy(&blue, mappedBytes + offset + 4, sizeof(blue));
				if (red != 0 || green != 0 || blue != 0)
					++nonzeroPixels;
			}
		}
		readback.Unmap();
	}
	if (nonzeroPixels <= 4) {
		std::fprintf(
			stderr, "bloom level-0 support collapsed to %u destination pixels (expected more than 4)\n", nonzeroPixels);
		return false;
	}
	return checkDeviceErrors(harness, "bloom support");
}

} // namespace

int main() {
	eos::log::initFromEnvironment();
	eos::samples::HeadlessHarness harness("eos-render-hardening", 128, 128);
	if (auto result = harness.initialize(); !result) {
		std::fprintf(stderr, "%s\n", result.error().message.c_str());
		return 1;
	}
	if (auto result = harness.initializeRenderer(); !result) {
		std::fprintf(stderr, "%s\n", result.error().message.c_str());
		return 1;
	}
	if (harness.renderer().gpuTimingsEnabled()) {
		std::fprintf(stderr, "GPU timings were enabled by default\n");
		return 1;
	}
	if (!testRedundantStateFilter(harness))
		return 1;
	if (!testTwoViewFullscreenCache(harness))
		return 1;
	if (!testEdgeReadinessKeyedOnGroups(harness))
		return 1;
	if (!testSampleSceneMoveAssignment(harness))
		return 1;
	if (!testFrameGraphCsmEdges(harness))
		return 1;
	if (!testPostTargetPooling(harness))
		return 1;
	if (!testMultiViewPoolEpoch(harness))
		return 1;
	if (!testPerViewDrawDistanceCulling(harness))
		return 1;
	if (!testDepthPrepassFallbackAndEligibility(harness))
		return 1;
	if (!testMorphBoundsInflation(harness))
		return 1;
	if (!testMeshDestroyInvalidatesSnapshot(harness))
		return 1;
	if (!testMultiViewBloomBindGroups(harness))
		return 1;
	if (!testBindGroupCacheBounded(harness))
		return 1;
	if (!testBloomLevel0Support(harness))
		return 1;
	std::printf("render hardening checks passed\n");
	return 0;
}
