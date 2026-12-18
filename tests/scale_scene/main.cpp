#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <webgpu/webgpu_cpp.h>

#include "capture.h"
#include "depth_path.h"
#include "eos/core/log.h"
#include "eos/gpu/context.h"
#include "eos/render/renderer.h"
#include "sample_content.h"

namespace {

constexpr const char* kLogger = "eos.tests.scale_scene";
constexpr uint32_t kGridSize = 8;
constexpr float kSpacing = 1.25f;
constexpr float kCubeScale = 0.8f;

struct Options {
	std::string_view output = "scale_scene.png";
	uint32_t width = 512;
	uint32_t height = 512;
	bool cameraInside = false;
	bool depthPrepass = false;
	bool debugDisableCulling = false;
};

bool parseU32(std::string_view text, uint32_t& out) {
	const auto* begin = text.data();
	const auto* end = text.data() + text.size();
	const auto result = std::from_chars(begin, end, out);
	return result.ec == std::errc{} && result.ptr == end;
}

bool parseArgs(int argc, char** argv, Options& options) {
	for (int i = 1; i < argc; ++i) {
		const std::string_view arg = argv[i];
		if (arg == "--output" && i + 1 < argc) {
			options.output = argv[++i];
		} else if (arg == "--width" && i + 1 < argc) {
			if (!parseU32(argv[++i], options.width))
				return false;
		} else if (arg == "--height" && i + 1 < argc) {
			if (!parseU32(argv[++i], options.height))
				return false;
		} else if (arg == "--camera-inside") {
			options.cameraInside = true;
		} else if (arg == "--depth-prepass") {
			options.depthPrepass = true;
		} else if (arg == "--debug-disable-culling") {
			options.debugDisableCulling = true;
		} else {
			std::fprintf(stderr, "unknown argument: %.*s\n", static_cast<int>(arg.size()), arg.data());
			return false;
		}
	}
	return options.width > 0 && options.height > 0;
}

void buildScene(
	eos::world::Scene& scene,
	eos::render::MeshHandle mesh,
	eos::render::MaterialHandle material,
	bool cameraInside) {
	scene.clear();
	if (cameraInside) {
		scene.camera.position = {0.0f, 0.0f, 0.0f};
		scene.camera.target = {0.18f, 0.12f, -1.0f};
	} else {
		scene.camera.position = {13.0f, 10.0f, 17.0f};
		scene.camera.target = {0.0f, 0.0f, 0.0f};
	}
	scene.camera.fovYRadians = eos::math::radians(45.0f);
	scene.camera.ev100 = 14.0f;

	scene.lights.keyLight().direction = {0.6f, 0.8f, 0.5f};
	scene.lights.keyLight().color = {1.0f, 0.96f, 0.9f};
	scene.lights.keyLight().illuminance = 100000.0f;

	const float offset = (static_cast<float>(kGridSize) - 1.0f) * kSpacing * 0.5f;
	const eos::math::Mat4f scale = eos::math::scaleMatrix({kCubeScale, kCubeScale, kCubeScale});
	for (uint32_t z = 0; z < kGridSize; ++z) {
		for (uint32_t y = 0; y < kGridSize; ++y) {
			for (uint32_t x = 0; x < kGridSize; ++x) {
				const eos::math::Vec3f position{
					static_cast<float>(x) * kSpacing - offset,
					static_cast<float>(y) * kSpacing - offset,
					static_cast<float>(z) * kSpacing - offset,
				};
				const eos::world::Entity entity = scene.create();
				scene.transforms().setLocal(entity, eos::math::translationMatrix(position) * scale);
				scene.renderables().add(entity, {.mesh = mesh, .material = material});
			}
		}
	}
}

bool checkStats(
	const eos::gpu::FrameStats& stats,
	uint32_t itemCount,
	bool cameraInside,
	bool depthPrepass,
	bool cullingDisabled) {
	// The whole grid shares one mesh and one material, so the outside view
	// collapses the forward pass to one instanced draw. No edge group is
	// enabled, so the prepass is culled and only forward and output render
	// passes remain. Preparation must collapse to a handful of unique
	// requirements. Per-cascade shadow culling keeps fewer than all 4*caster
	// instances, and the inside view must reject more than half the scene.
	const uint32_t shadowPairs = itemCount * 4;
	const bool forwardMatches =
		cullingDisabled ? stats.forwardInstances == itemCount
						: (cameraInside ? stats.forwardInstances * 2 < itemCount : stats.forwardInstances == itemCount);
	const bool culledMatches = cullingDisabled
								   ? stats.culledItems == 0
								   : (cameraInside ? stats.culledItems > itemCount / 2 : stats.culledItems == 0);
	const bool shadowMatches =
		cullingDisabled ? (stats.shadowInstances == shadowPairs && stats.culledCasters == 0 && stats.shadowDraws == 4)
						: (stats.shadowInstances > 0 && stats.shadowInstances <= shadowPairs &&
						   stats.culledCasters > 0 && stats.culledCasters < shadowPairs && stats.shadowDraws > 0);
	const uint32_t expectedPasses = depthPrepass ? 3u : 2u;
	const uint32_t expectedDepthPrepassDraws = depthPrepass ? stats.forwardDraws : 0u;
	const uint32_t expectedDepthPrepassInstances = depthPrepass ? stats.forwardInstances : 0u;
	const bool prepassMatches = stats.prepassDraws == 0 && stats.prepassInstances == 0 &&
								stats.depthPrepassDraws == expectedDepthPrepassDraws &&
								stats.depthPrepassInstances == expectedDepthPrepassInstances &&
								(!depthPrepass || expectedDepthPrepassDraws > 0);
	const bool drawCountsMatch = stats.draws == stats.forwardDraws + expectedDepthPrepassDraws + 1 &&
								 stats.instances == stats.forwardInstances + expectedDepthPrepassInstances;
	const bool ok = stats.passes == expectedPasses && drawCountsMatch && prepassMatches && forwardMatches &&
					stats.forwardDraws > 0 && culledMatches && shadowMatches && stats.preparedItems == itemCount &&
					stats.preparedRequirements <= 8 && (cullingDisabled ? stats.unresolvedItems == 0 : true);
	if (!ok) {
		std::fprintf(
			stderr,
			"scale stats mismatch: passes=%u draws=%u instances=%u forwardDraws=%u/forwardInstances=%u "
			"(expected %u) prepass=%u/%u depthPrepass=%u/%u shadow=%u/%u culled=%u/%u bindGroups=%u pipelineBinds=%u "
			"prepared=%u/%u\n",
			stats.passes,
			stats.draws,
			stats.instances,
			stats.forwardDraws,
			stats.forwardInstances,
			itemCount,
			stats.prepassDraws,
			stats.prepassInstances,
			stats.depthPrepassDraws,
			stats.depthPrepassInstances,
			stats.shadowDraws,
			stats.shadowInstances,
			stats.culledItems,
			stats.culledCasters,
			stats.bindGroups,
			stats.pipelineBinds,
			stats.preparedRequirements,
			stats.preparedItems);
	}
	return ok;
}

} // namespace

int main(int argc, char** argv) {
	Options options;
	if (!parseArgs(argc, argv, options)) {
		std::fprintf(
			stderr,
			"usage: eos_scale_scene_test [--output FILE] [--width N] [--height N] [--camera-inside] "
			"[--depth-prepass] [--debug-disable-culling]\n");
		return 2;
	}

	eos::log::initFromEnvironment();

	wgpu::Instance instance = eos::gpu::Context::createInstance("eos-scale-scene");
	eos::gpu::Context context;
	context.begin(instance);
	context.wait();
	if (!context.ready()) {
		std::fprintf(
			stderr, "gpu context failed: %s\n", context.error() ? context.error()->message.c_str() : "unknown error");
		return 1;
	}

	wgpu::TextureDescriptor targetDescriptor{};
	targetDescriptor.label = "scale scene output";
	targetDescriptor.size = {options.width, options.height, 1};
	targetDescriptor.format = wgpu::TextureFormat::RGBA8Unorm;
	targetDescriptor.usage = static_cast<wgpu::TextureUsage>(
		static_cast<uint64_t>(wgpu::TextureUsage::RenderAttachment) |
		static_cast<uint64_t>(wgpu::TextureUsage::CopySrc));
	wgpu::Texture target = context.device().CreateTexture(&targetDescriptor);
	wgpu::TextureView view = target.CreateView();

	eos::render::RendererConfig config;
	config.debugDisableCulling = options.debugDisableCulling;

	eos::render::Renderer renderer;
	if (auto result = renderer.initialize(context, config); !result) {
		std::fprintf(stderr, "renderer init failed: %s\n", result.error().message.c_str());
		return 1;
	}
	if (!eos::samples::verifyDepthPath(context, renderer))
		return 1;
	auto cube = eos::samples::makeCubeMesh();
	auto mesh = renderer.addMesh(cube.vertices, cube.indices);
	if (!mesh) {
		std::fprintf(stderr, "mesh setup failed: %s\n", mesh.error().message.c_str());
		return 1;
	}
	// The scale golden uses a flat albedo to avoid checker moire.
	const uint8_t flat[4] = {255, 255, 255, 255};
	const eos::render::TextureLevelView level{flat, 1, 1};
	const eos::render::MaterialTexture texture{
		"albedoTex", std::span<const eos::render::TextureLevelView>(&level, 1), true};
	eos::render::MaterialDesc material;
	material.definition = "lit_pbcel";
	material.baseColor = {1.0f, 0.6f, 0.45f, 1.0f};
	material.textures = std::span<const eos::render::MaterialTexture>(&texture, 1);
	auto materialHandle = renderer.addMaterial(material);
	if (!materialHandle) {
		std::fprintf(stderr, "material setup failed: %s\n", materialHandle.error().message.c_str());
		return 1;
	}

	eos::world::Scene scene;
	buildScene(scene, *mesh, *materialHandle, options.cameraInside);
	eos::render::View renderView;
	renderView.depthPrepass = options.depthPrepass;

	if (auto result = renderer.prepare(scene, wgpu::TextureFormat::RGBA8Unorm); !result) {
		std::fprintf(stderr, "renderer prepare failed: %s\n", result.error().message.c_str());
		return 1;
	}
	const auto pipelineDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
	while (!renderer.ready(wgpu::TextureFormat::RGBA8Unorm) && std::chrono::steady_clock::now() < pipelineDeadline) {
		context.poll();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	if (!renderer.ready(wgpu::TextureFormat::RGBA8Unorm)) {
		std::fprintf(stderr, "base pipelines did not become ready\n");
		return 1;
	}
	if (options.depthPrepass) {
		// The first view with the opt-in flag requests the optional depth-prepass
		// pipelines during resolve; render one fallback frame to trigger them,
		// then wait for readiness before capturing the measured frame.
		if (auto result = renderer.render(
				scene, renderView, view, wgpu::TextureFormat::RGBA8Unorm, options.width, options.height);
			!result) {
			std::fprintf(stderr, "depth-prepass trigger render failed: %s\n", result.error().message.c_str());
			return 1;
		}
	}
	while (!renderer.ready(renderView, wgpu::TextureFormat::RGBA8Unorm) &&
		   std::chrono::steady_clock::now() < pipelineDeadline) {
		context.poll();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	if (!renderer.ready(renderView, wgpu::TextureFormat::RGBA8Unorm)) {
		std::fprintf(stderr, "pipelines did not become ready\n");
		return 1;
	}

	if (auto result =
			renderer.render(scene, renderView, view, wgpu::TextureFormat::RGBA8Unorm, options.width, options.height);
		!result) {
		std::fprintf(stderr, "render failed: %s\n", result.error().message.c_str());
		return 1;
	}
	renderer.stats().log(kLogger);
	if (!checkStats(
			renderer.stats(),
			static_cast<uint32_t>(scene.renderables().size()),
			options.cameraInside,
			options.depthPrepass,
			options.debugDisableCulling))
		return 1;
	if (context.errorCount() != 0) {
		std::fprintf(stderr, "WebGPU reported %u error(s)\n", context.errorCount());
		return 1;
	}

	std::vector<uint8_t> png;
	bool done = false;
	eos::samples::captureToPng(
		context.device(), context.queue(), target, options.width, options.height, [&](std::vector<uint8_t> bytes) {
			png = std::move(bytes);
			done = true;
		});

	const auto captureDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
	while (!done && std::chrono::steady_clock::now() < captureDeadline) {
		context.poll();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	if (!done || png.empty()) {
		std::fprintf(stderr, "readback failed\n");
		return 1;
	}

	std::ofstream file(std::string(options.output), std::ios::binary);
	if (!file) {
		std::fprintf(stderr, "could not open %.*s\n", static_cast<int>(options.output.size()), options.output.data());
		return 1;
	}
	file.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
	if (!file) {
		std::fprintf(stderr, "failed to write %.*s\n", static_cast<int>(options.output.size()), options.output.data());
		return 1;
	}

	std::printf(
		"wrote %.*s (%ux%u, %u instances)\n",
		static_cast<int>(options.output.size()),
		options.output.data(),
		options.width,
		options.height,
		static_cast<uint32_t>(scene.renderables().size()));
	return 0;
}
