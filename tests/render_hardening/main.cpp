#include <cstdio>
#include <string>

#include <boost/json.hpp>

#include "eos/assets/gltf.h"
#include "eos/builtin_materials/materials.h"
#include "eos/core/log.h"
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
		stats.skippedIndexBindings < 1 || stats.bindGroups != 18) {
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
	if (auto result = harness.prepare(scene); !result) {
		std::fprintf(stderr, "edge readiness prepare failed: %s\n", result.error().message.c_str());
		return false;
	}
	if (!waitReady(harness, view, "edge readiness base"))
		return false;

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
	if (!testRedundantStateFilter(harness))
		return 1;
	if (!testTwoViewFullscreenCache(harness))
		return 1;
	if (!testEdgeReadinessKeyedOnGroups(harness))
		return 1;
	if (!testSampleSceneMoveAssignment(harness))
		return 1;
	std::printf("render hardening checks passed\n");
	return 0;
}
