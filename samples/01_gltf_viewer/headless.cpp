#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <webgpu/webgpu_cpp.h>

#include "capture.h"
#include "eos/assets/gltf.h"
#include "eos/core/log.h"
#include "eos/core/math.h"
#include "eos/gpu/context.h"
#include "eos/render/scene.h"
#include "material_renderer.h"

#ifndef EOS_DEFAULT_MODEL
#define EOS_DEFAULT_MODEL "tests/assets/DamagedHelmet/DamagedHelmet.gltf"
#endif

namespace {

struct Options {
	std::string model = EOS_DEFAULT_MODEL;
	std::string output = "gltf_viewer.png";
	uint32_t width = 512;
	uint32_t height = 512;
	float ev100 = 14.0f;
	uint32_t tonemap = 1;
	bool reloadMaterial = false;
};

bool parseU32(std::string_view text, uint32_t& out) {
	const auto* begin = text.data();
	const auto* end = text.data() + text.size();
	const auto result = std::from_chars(begin, end, out);
	return result.ec == std::errc{} && result.ptr == end;
}

bool parseFloat(std::string_view text, float& out) {
	const auto* begin = text.data();
	const auto* end = text.data() + text.size();
	const auto result = std::from_chars(begin, end, out);
	return result.ec == std::errc{} && result.ptr == end;
}

bool parseArgs(int argc, char** argv, Options& options) {
	for (int i = 1; i < argc; ++i) {
		const std::string_view arg = argv[i];
		if (arg == "--model" && i + 1 < argc) {
			options.model = argv[++i];
		} else if (arg == "--output" && i + 1 < argc) {
			options.output = argv[++i];
		} else if (arg == "--width" && i + 1 < argc) {
			if (!parseU32(argv[++i], options.width))
				return false;
		} else if (arg == "--height" && i + 1 < argc) {
			if (!parseU32(argv[++i], options.height))
				return false;
		} else if (arg == "--ev" && i + 1 < argc) {
			if (!parseFloat(argv[++i], options.ev100))
				return false;
		} else if (arg == "--tonemap" && i + 1 < argc) {
			if (!parseU32(argv[++i], options.tonemap))
				return false;
		} else if (arg == "--reload-material") {
			options.reloadMaterial = true;
		} else {
			std::fprintf(stderr, "unknown argument: %.*s\n", static_cast<int>(arg.size()), arg.data());
			return false;
		}
	}
	return options.width > 0 && options.height > 0;
}

} // namespace

int main(int argc, char** argv) {
	Options options;
	if (!parseArgs(argc, argv, options)) {
		std::fprintf(
			stderr,
			"usage: eos_gltf_viewer_headless [--model FILE] [--output FILE] "
			"[--width N] [--height N] [--ev EV100] [--tonemap N]\n");
		return 2;
	}

	eos::log::initFromEnvironment();

	auto asset = eos::assets::loadGltf(options.model);
	if (!asset) {
		std::fprintf(stderr, "glTF load failed: %s\n", asset.error().message.c_str());
		return 1;
	}
	if (asset->nodes.empty() || asset->meshes.empty()) {
		std::fprintf(stderr, "glTF has no renderable mesh\n");
		return 1;
	}

	const eos::assets::RenderNode& node = asset->nodes[0];
	const eos::assets::Mesh& mesh = asset->meshes[node.mesh];
	eos::assets::Material material;
	if (node.material < asset->materials.size())
		material = asset->materials[node.material];

	std::vector<eos::samples::MeshVertex> vertices;
	vertices.reserve(mesh.vertices.size());
	for (const eos::assets::MeshVertex& vertex : mesh.vertices) {
		vertices.push_back({
			{vertex.position.x, vertex.position.y, vertex.position.z},
			{vertex.normal.x, vertex.normal.y, vertex.normal.z},
			{vertex.uv.x, vertex.uv.y},
		});
	}

	wgpu::Instance instance = eos::gpu::Context::createInstance("eos-gltf-viewer");
	eos::gpu::Context context;
	context.begin(instance);
	context.wait();
	if (!context.ready()) {
		std::fprintf(
			stderr, "gpu context failed: %s\n", context.error() ? context.error()->message.c_str() : "unknown error");
		return 1;
	}

	wgpu::TextureDescriptor targetDescriptor{};
	targetDescriptor.label = "headless output";
	targetDescriptor.size = {options.width, options.height, 1};
	targetDescriptor.format = wgpu::TextureFormat::RGBA8Unorm;
	targetDescriptor.usage = static_cast<wgpu::TextureUsage>(
		static_cast<uint64_t>(wgpu::TextureUsage::RenderAttachment) |
		static_cast<uint64_t>(wgpu::TextureUsage::CopySrc));
	wgpu::Texture target = context.device().CreateTexture(&targetDescriptor);
	wgpu::TextureView view = target.CreateView();

	eos::samples::MaterialRenderer renderer;
	if (auto result = renderer.initialize(context); !result) {
		std::fprintf(stderr, "renderer init failed: %s\n", result.error().message.c_str());
		return 1;
	}
	renderer.setOutputTransform(options.tonemap);
	if (auto result = renderer.setMesh(vertices, mesh.indices); !result) {
		std::fprintf(stderr, "mesh setup failed: %s\n", result.error().message.c_str());
		return 1;
	}
	if (auto result = renderer.setBaseColor(material.baseColor); !result) {
		std::fprintf(stderr, "material setup failed: %s\n", result.error().message.c_str());
		return 1;
	}
	if (material.baseColorTexture < asset->textures.size()) {
		const eos::assets::Texture& texture = asset->textures[material.baseColorTexture];
		std::vector<eos::samples::TextureLevelView> levels;
		levels.reserve(texture.levels.size());
		for (const eos::assets::TextureLevel& level : texture.levels)
			levels.push_back({level.rgba8.data(), level.width, level.height});
		if (auto result = renderer.setBaseColorTexture(levels, texture.srgb); !result) {
			std::fprintf(stderr, "texture setup failed: %s\n", result.error().message.c_str());
			return 1;
		}
	} else {
		const uint8_t white[4] = {255, 255, 255, 255};
		if (auto result = renderer.setBaseColorTexture(white, 1, 1, true); !result) {
			std::fprintf(stderr, "texture setup failed: %s\n", result.error().message.c_str());
			return 1;
		}
	}

	eos::render::Camera camera;
	camera.position = asset->bounds.center();
	const eos::math::Vec3f extents = asset->bounds.extents();
	const float radius = std::max({extents.x, extents.y, extents.z});
	camera.fovYRadians = eos::math::radians(45.0f);
	const float distance = radius / std::tan(camera.fovYRadians * 0.5f) * 1.7f;
	camera.position += eos::math::normalize(eos::math::Vec3f{0.6f, 0.35f, 1.0f}) * distance;
	camera.target = asset->bounds.center();
	camera.ev100 = options.ev100;

	eos::render::DirectionalLight light;
	light.direction = {0.4f, 0.8f, 0.6f};
	light.color = {1.0f, 0.96f, 0.9f};
	light.illuminance = 100000.0f;

	eos::render::Scene scene;
	scene.camera = camera;
	scene.light = light;
	for (const eos::assets::RenderNode& candidate : asset->nodes) {
		if (candidate.mesh != node.mesh || candidate.material != node.material)
			continue;
		const eos::render::Entity entity = scene.create();
		scene.transforms().setLocal(entity, candidate.transform);
		scene.renderables().add(entity, {.mesh = 0, .material = 0});
	}
	renderer.setCamera(scene.camera);
	renderer.setLight(scene.light);
	if (auto result = renderer.setRenderItems(scene.buildRenderItems()); !result) {
		std::fprintf(stderr, "render item setup failed: %s\n", result.error().message.c_str());
		return 1;
	}

	if (auto result = renderer.prepare(wgpu::TextureFormat::RGBA8Unorm); !result) {
		std::fprintf(stderr, "renderer prepare failed: %s\n", result.error().message.c_str());
		return 1;
	}

	const auto pipelineDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
	while (!renderer.ready(wgpu::TextureFormat::RGBA8Unorm) && std::chrono::steady_clock::now() < pipelineDeadline) {
		context.poll();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	if (!renderer.ready(wgpu::TextureFormat::RGBA8Unorm)) {
		std::fprintf(stderr, "pipelines did not become ready\n");
		return 1;
	}

	if (auto result = renderer.render(view, wgpu::TextureFormat::RGBA8Unorm, options.width, options.height); !result) {
		std::fprintf(stderr, "render failed: %s\n", result.error().message.c_str());
		return 1;
	}
	if (options.reloadMaterial) {
		if (auto result = renderer.reloadMaterialFromFile(EOS_MATERIAL_JSON); !result) {
			std::fprintf(stderr, "material reload failed: %s\n", result.error().message.c_str());
			return 1;
		}
		const auto reloadDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
		while (!renderer.ready(wgpu::TextureFormat::RGBA8Unorm) && std::chrono::steady_clock::now() < reloadDeadline) {
			context.poll();
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		if (!renderer.ready(wgpu::TextureFormat::RGBA8Unorm)) {
			std::fprintf(stderr, "reloaded pipeline did not become ready\n");
			return 1;
		}
		if (auto result = renderer.render(view, wgpu::TextureFormat::RGBA8Unorm, options.width, options.height);
			!result) {
			std::fprintf(stderr, "render after reload failed: %s\n", result.error().message.c_str());
			return 1;
		}
	}
	renderer.stats().log("eos.samples.gltf_viewer");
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

	std::ofstream file(options.output, std::ios::binary);
	if (!file) {
		std::fprintf(stderr, "could not open %s\n", options.output.c_str());
		return 1;
	}
	file.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
	if (!file) {
		std::fprintf(stderr, "failed to write %s\n", options.output.c_str());
		return 1;
	}

	std::printf(
		"wrote %s (%ux%u, %zu vertices)\n", options.output.c_str(), options.width, options.height, vertices.size());
	return 0;
}
