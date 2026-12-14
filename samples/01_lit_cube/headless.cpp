#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <stb_image.h>
#include <webgpu/webgpu_cpp.h>

#include "capture.h"
#include "depth_path.h"
#include "eos/core/log.h"
#include "eos/gpu/context.h"
#include "eos/render/renderer.h"
#include "mtoon_material.h"
#include "sample_content.h"
#include "toon_material.h"

namespace {

struct Options {
	std::string_view output = "lit_cube.png";
	uint32_t width = 512;
	uint32_t height = 512;
	uint32_t variant = 1;
	uint32_t tonemap = 1;
	double gain = 1.0;
	bool multiMaterial = false;
	bool multiDefinition = false;
	bool mtoonCards = false;
	bool mtoonNormalized = false;
	bool shadows = false;
	bool shadowsLow = false;
	bool outlineWorld = false;
	bool outlineScreen = false;
	bool outlineLit = false;
	bool blendOutline = false;
	bool deform = false;
	bool edges = false;
	bool edgesWide = false;
	bool eyebrow = false;
	bool eyebrowDeepOccluder = false;
	bool measureOutline = false;
	float illuminance = 100000.0f;
	float ambientFraction = 0.05f;
	std::string reloadMaterialPath;
};

bool parseU32(std::string_view text, uint32_t& out) {
	const auto* begin = text.data();
	const auto* end = text.data() + text.size();
	const auto result = std::from_chars(begin, end, out);
	return result.ec == std::errc{} && result.ptr == end;
}

bool parseF64(std::string_view text, double& out) {
	const std::string value(text);
	char* end = nullptr;
	out = std::strtod(value.c_str(), &end);
	return end != value.c_str() && *end == '\0';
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
		} else if (arg == "--variant" && i + 1 < argc) {
			if (!parseU32(argv[++i], options.variant))
				return false;
		} else if (arg == "--tonemap" && i + 1 < argc) {
			if (!parseU32(argv[++i], options.tonemap))
				return false;
		} else if (arg == "--gain" && i + 1 < argc) {
			if (!parseF64(argv[++i], options.gain))
				return false;
		} else if (arg == "--multi-material") {
			options.multiMaterial = true;
		} else if (arg == "--multi-definition") {
			options.multiDefinition = true;
		} else if (arg == "--mtoon-cards") {
			options.mtoonCards = true;
		} else if (arg == "--mtoon-normalized") {
			options.mtoonNormalized = true;
		} else if (arg == "--shadows") {
			options.shadows = true;
		} else if (arg == "--shadows-low") {
			options.shadowsLow = true;
		} else if (arg == "--outline-world") {
			options.outlineWorld = true;
		} else if (arg == "--outline-screen") {
			options.outlineScreen = true;
		} else if (arg == "--outline-lit") {
			options.outlineLit = true;
		} else if (arg == "--edges") {
			options.edges = true;
		} else if (arg == "--edges-wide") {
			options.edges = true;
			options.edgesWide = true;
		} else if (arg == "--blend-outline") {
			options.blendOutline = true;
		} else if (arg == "--deform") {
			options.deform = true;
		} else if (arg == "--eyebrow") {
			options.eyebrow = true;
		} else if (arg == "--eyebrow-deep-occluder") {
			options.eyebrowDeepOccluder = true;
		} else if (arg == "--measure-outline") {
			options.measureOutline = true;
		} else if (arg == "--illuminance" && i + 1 < argc) {
			double value = 0.0;
			if (!parseF64(argv[++i], value) || value < 0.0)
				return false;
			options.illuminance = static_cast<float>(value);
		} else if (arg == "--ambient-fraction" && i + 1 < argc) {
			double value = 0.0;
			if (!parseF64(argv[++i], value) || value < 0.0)
				return false;
			options.ambientFraction = static_cast<float>(value);
		} else if (arg == "--reload-material-path" && i + 1 < argc) {
			options.reloadMaterialPath = argv[++i];
		} else {
			std::fprintf(stderr, "unknown argument: %.*s\n", static_cast<int>(arg.size()), arg.data());
			return false;
		}
	}
	return options.width > 0 && options.height > 0;
}

[[nodiscard]] bool isOutlinePixel(const uint8_t* pixel) {
	const int r = pixel[0];
	const int g = pixel[1];
	const int b = pixel[2];
	return r >= 28 && r <= 70 && std::abs(r - g) <= 5 && b <= r + 2;
}

[[nodiscard]] std::vector<int>
outlineRunLengths(const uint8_t* pixels, uint32_t width, uint32_t height, int dx, int dy) {
	std::vector<int> lengths;
	int run = 0;
	int x = static_cast<int>(width) / 2;
	int y = static_cast<int>(height) / 2;
	// Walk both directions from the centre so the two silhouette crossings are
	// measured without assuming the object is perfectly centred.
	const auto walk = [&](int sign) {
		run = 0;
		for (int step = 1; step < static_cast<int>(std::max(width, height)); ++step) {
			const int sx = x + sign * dx * step;
			const int sy = y + sign * dy * step;
			if (sx < 0 || sy < 0 || sx >= static_cast<int>(width) || sy >= static_cast<int>(height))
				break;
			const size_t offset = (static_cast<size_t>(sy) * width + static_cast<uint32_t>(sx)) * 4;
			if (isOutlinePixel(pixels + offset)) {
				++run;
			} else if (run > 0) {
				lengths.push_back(run);
				run = 0;
			}
		}
		if (run > 0)
			lengths.push_back(run);
	};
	walk(1);
	walk(-1);
	return lengths;
}

[[nodiscard]] float averageRun(const std::vector<int>& lengths) {
	if (lengths.empty())
		return 0.0f;
	int sum = 0;
	for (const int length : lengths)
		sum += length;
	return static_cast<float>(sum) / static_cast<float>(lengths.size());
}

[[nodiscard]] bool checkOutlineMetrics(const std::vector<uint8_t>& png, uint32_t width, uint32_t height) {
	int decodedWidth = 0;
	int decodedHeight = 0;
	int channels = 0;
	unsigned char* pixels =
		stbi_load_from_memory(png.data(), static_cast<int>(png.size()), &decodedWidth, &decodedHeight, &channels, 4);
	if (pixels == nullptr || decodedWidth != static_cast<int>(width) || decodedHeight != static_cast<int>(height)) {
		std::fprintf(stderr, "outline metrics: PNG decode failed\n");
		if (pixels != nullptr)
			stbi_image_free(pixels);
		return false;
	}

	const float expected = 0.018f * static_cast<float>(height) * 0.5f;
	const float horizontal = averageRun(outlineRunLengths(pixels, width, height, 1, 0));
	const float vertical = averageRun(outlineRunLengths(pixels, width, height, 0, 1));
	// Unit-step diagonal samples are sqrt(2) pixels apart.
	const float diagonal = averageRun(outlineRunLengths(pixels, width, height, 1, 1)) * 1.41421356f;
	stbi_image_free(pixels);

	const bool ok = std::abs(horizontal - expected) <= 2.0f && std::abs(vertical - expected) <= 2.0f &&
					std::abs(diagonal - expected) <= 2.0f && std::abs(horizontal - vertical) <= 1.5f;
	std::printf(
		"outline metrics: horizontal=%.2f vertical=%.2f diagonal=%.2f expected=%.2f%s\n",
		horizontal,
		vertical,
		diagonal,
		expected,
		ok ? "" : " (mismatch)");
	return ok;
}

} // namespace

int main(int argc, char** argv) {
	Options options;
	if (!parseArgs(argc, argv, options)) {
		std::fprintf(
			stderr,
			"usage: eos_lit_cube_headless [--output FILE] [--width N] [--height N] "
			"[--variant N] [--tonemap N] [--gain F] [--multi-material] "
			"[--multi-definition] [--mtoon-cards] [--mtoon-normalized] [--shadows] "
			"[--shadows-low] [--outline-world] [--outline-screen] [--outline-lit] [--blend-outline] [--deform] "
			"[--edges] "
			"[--eyebrow] "
			"[--eyebrow-deep-occluder] [--measure-outline] "
			"[--illuminance F] [--ambient-fraction F] [--reload-material-path FILE]\n");
		return 2;
	}

	eos::log::initFromEnvironment();

	wgpu::Instance instance = eos::gpu::Context::createInstance("eos-lit-cube");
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

	const eos::samples::MaterialAssets assets = eos::samples::materialAssets();
	eos::render::Renderer renderer;
	eos::render::RendererConfig config;
	for (const eos::samples::MaterialPack& pack : assets.materialPacks)
		config.materialPacks.push_back({std::string(pack.name), pack.json});
	config.outputJson = assets.outputJson;
	config.prepassJson = assets.prepassJson;
	config.shadowJson = assets.shadowJson;
	config.edgeJson = assets.edgeJson;
	config.edgeMaskJson = assets.edgeMaskJson;
	if (auto result = renderer.initialize(context, config); !result) {
		std::fprintf(stderr, "renderer init failed: %s\n", result.error().message.c_str());
		return 1;
	}
	if (!eos::samples::verifyDepthPath(context, renderer))
		return 1;

	auto cube = eos::samples::makeCubeMesh();
	auto cubeMesh = renderer.addMesh(cube.vertices, cube.indices);
	if (!cubeMesh) {
		std::fprintf(stderr, "cube mesh setup failed: %s\n", cubeMesh.error().message.c_str());
		return 1;
	}

	auto checker = eos::samples::makeCheckerTexture();
	const eos::render::TextureLevelView checkerLevel{checker.data(), 16, 16};
	const eos::render::MaterialTexture checkerTexture{
		"albedoTex", std::span<const eos::render::TextureLevelView>(&checkerLevel, 1), true};
	eos::render::MaterialDesc opaque;
	opaque.definition = options.variant == 0 ? "lit_unlit" : "lit_pbcel";
	opaque.baseColor = {1.0f, 0.6f, 0.45f, 1.0f};
	opaque.textures = std::span<const eos::render::MaterialTexture>(&checkerTexture, 1);
	auto opaqueMaterial = renderer.addMaterial(opaque);
	if (!opaqueMaterial) {
		std::fprintf(stderr, "material setup failed: %s\n", opaqueMaterial.error().message.c_str());
		return 1;
	}
	if (auto result = renderer.setOverride("kGain", options.gain); !result) {
		std::fprintf(stderr, "override setup failed: %s\n", result.error().message.c_str());
		return 1;
	}

	eos::render::Scene scene;
	if (options.deform) {
		if (auto result = eos::samples::configureDeformScene(renderer, scene); !result) {
			std::fprintf(stderr, "deform scene setup failed: %s\n", result.error().message.c_str());
			return 1;
		}
	} else if (options.shadows || options.shadowsLow) {
		auto quad = eos::samples::makeQuadMesh();
		auto quadMesh = renderer.addMesh(quad.vertices, quad.indices);
		if (!quadMesh) {
			std::fprintf(stderr, "quad mesh setup failed: %s\n", quadMesh.error().message.c_str());
			return 1;
		}

		eos::render::MaterialDesc ground;
		ground.definition = "lit_pbcel";
		ground.baseColor = {0.6f, 0.6f, 0.65f, 1.0f};
		ground.castShadow = false;
		eos::samples::ToonSettings groundSettings;
		groundSettings.shadingToony = options.shadowsLow ? 0.0f : 1.0f;
		auto groundParameters = eos::samples::toonParameters(groundSettings);
		if (options.shadowsLow)
			ground.parameters = groundParameters.span();
		auto groundMaterial = renderer.addMaterial(ground);
		if (!groundMaterial) {
			std::fprintf(stderr, "ground material setup failed: %s\n", groundMaterial.error().message.c_str());
			return 1;
		}

		eos::render::MaterialDesc caster;
		caster.definition = "lit_pbcel";
		caster.baseColor = {0.95f, 0.55f, 0.25f, 1.0f};
		auto casterMaterial = renderer.addMaterial(caster);
		if (!casterMaterial) {
			std::fprintf(stderr, "caster material setup failed: %s\n", casterMaterial.error().message.c_str());
			return 1;
		}

		auto alphaTexture = eos::samples::makeAlphaCheckerTexture();
		const eos::render::TextureLevelView alphaLevel{alphaTexture.data(), 16, 16};
		const eos::render::MaterialTexture alphaBinding{
			"albedoTex", std::span<const eos::render::TextureLevelView>(&alphaLevel, 1), true};
		eos::render::MaterialDesc alphaCaster;
		alphaCaster.definition = "lit_pbcel";
		alphaCaster.baseColor = {0.55f, 0.8f, 1.0f, 1.0f};
		alphaCaster.alphaCutoff = 0.5f;
		alphaCaster.doubleSided = true;
		alphaCaster.textures = std::span<const eos::render::MaterialTexture>(&alphaBinding, 1);
		auto alphaCasterMaterial = renderer.addMaterial(alphaCaster);
		if (!alphaCasterMaterial) {
			std::fprintf(stderr, "alpha caster setup failed: %s\n", alphaCasterMaterial.error().message.c_str());
			return 1;
		}

		auto gradient = eos::samples::makeGradientAlphaTexture();
		const eos::render::TextureLevelView gradientLevel{gradient.data(), 16, 16};
		const eos::render::MaterialTexture gradientBinding{
			"albedoTex", std::span<const eos::render::TextureLevelView>(&gradientLevel, 1), true};
		eos::render::MaterialDesc blended;
		blended.definition = "lit_pbcel";
		blended.baseColor = {0.9f, 0.6f, 1.0f, 1.0f};
		blended.overrideBlend = true;
		blended.blend = eos::material::BlendMode::Alpha;
		blended.textures = std::span<const eos::render::MaterialTexture>(&gradientBinding, 1);
		auto blendedMaterial = renderer.addMaterial(blended);
		if (!blendedMaterial) {
			std::fprintf(stderr, "blended caster setup failed: %s\n", blendedMaterial.error().message.c_str());
			return 1;
		}

		eos::samples::configureShadowScene(
			scene,
			quadMesh->index,
			cubeMesh->index,
			groundMaterial->index,
			casterMaterial->index,
			alphaCasterMaterial->index,
			blendedMaterial->index,
			options.shadowsLow);
	} else if (options.outlineWorld || options.outlineScreen) {
		auto sphere = eos::samples::makeSphereMesh();
		auto sphereMesh = eos::samples::addSampleMesh(renderer, sphere);
		if (!sphereMesh) {
			std::fprintf(stderr, "outline mesh setup failed: %s\n", sphereMesh.error().message.c_str());
			return 1;
		}
		eos::samples::ToonSettings settings;
		settings.shadeColor = {0.18f, 0.08f, 0.10f, 1.0f};
		settings.outlineColor = {0.02f, 0.02f, 0.02f, 1.0f};
		settings.outlineWidth = options.outlineScreen ? 0.018f : 0.055f;
		settings.outlineWidthMode = options.outlineScreen ? 1.0f : 0.0f;
		auto parameters = eos::samples::toonParameters(settings);
		eos::render::MaterialDesc description;
		description.definition = "lit_pbcel";
		description.baseColor = {0.86f, 0.48f, 0.32f, 1.0f};
		description.parameters = parameters.span();
		auto material = renderer.addMaterial(description);
		if (!material) {
			std::fprintf(stderr, "outline material setup failed: %s\n", material.error().message.c_str());
			return 1;
		}
		eos::samples::configureOutlineScene(scene, sphereMesh->index, material->index, options.outlineScreen);
	} else if (options.blendOutline) {
		auto sphere = eos::samples::makeSphereMesh();
		auto sphereMesh = eos::samples::addSampleMesh(renderer, sphere);
		if (!sphereMesh) {
			std::fprintf(stderr, "blend outline mesh setup failed: %s\n", sphereMesh.error().message.c_str());
			return 1;
		}
		const uint8_t translucent[4] = {230, 160, 200, 150};
		const eos::render::TextureLevelView level{translucent, 1, 1};
		const eos::render::MaterialTexture texture{
			"albedoTex", std::span<const eos::render::TextureLevelView>(&level, 1), true};
		const auto make = [&](bool zWrite) -> eos::Result<eos::render::MaterialHandle> {
			eos::samples::ToonSettings settings;
			settings.shadeColor = {0.16f, 0.07f, 0.10f, 1.0f};
			settings.outlineColor = {0.02f, 0.02f, 0.02f, 1.0f};
			settings.outlineWidth = 0.018f;
			settings.outlineWidthMode = 1.0f;
			auto parameters = eos::samples::toonParameters(settings);
			eos::render::MaterialDesc description;
			description.definition = "lit_pbcel";
			description.baseColor = {0.86f, 0.48f, 0.32f, 1.0f};
			description.parameters = parameters.span();
			description.textures = std::span<const eos::render::MaterialTexture>(&texture, 1);
			description.overrideBlend = true;
			description.blend = eos::material::BlendMode::Alpha;
			description.transparentWithZWrite = zWrite;
			return renderer.addMaterial(description);
		};
		auto blended = make(false);
		auto zWrite = make(true);
		if (!blended || !zWrite) {
			std::fprintf(stderr, "blend outline material setup failed\n");
			return 1;
		}
		eos::samples::configureBlendOutlineScene(scene, sphereMesh->index, blended->index, zWrite->index);
	} else if (options.outlineLit) {
		auto sphere = eos::samples::makeSphereMesh();
		auto sphereMesh = eos::samples::addSampleMesh(renderer, sphere);
		if (!sphereMesh) {
			std::fprintf(stderr, "outline mesh setup failed: %s\n", sphereMesh.error().message.c_str());
			return 1;
		}
		const auto addOutline = [&](float mix, eos::math::Vec4f color) -> eos::Result<eos::render::MaterialHandle> {
			eos::samples::ToonSettings settings;
			settings.shadeColor = {0.12f, 0.05f, 0.18f, 1.0f};
			settings.outlineColor = color;
			settings.outlineWidth = 0.06f;
			settings.outlineLightingMix = mix;
			auto parameters = eos::samples::toonParameters(settings);
			eos::render::MaterialDesc description;
			description.definition = "lit_pbcel";
			description.baseColor = {0.9f, 0.55f, 0.35f, 1.0f};
			description.parameters = parameters.span();
			return renderer.addMaterial(description);
		};
		auto unlitOutline = addOutline(0.0f, {0.08f, 0.08f, 0.08f, 1.0f});
		if (!unlitOutline) {
			std::fprintf(stderr, "unlit outline setup failed: %s\n", unlitOutline.error().message.c_str());
			return 1;
		}
		auto litOutline = addOutline(1.0f, {0.95f, 0.18f, 0.08f, 1.0f});
		if (!litOutline) {
			std::fprintf(stderr, "lit outline setup failed: %s\n", litOutline.error().message.c_str());
			return 1;
		}
		eos::samples::configureOutlineLitScene(scene, sphereMesh->index, unlitOutline->index, litOutline->index);
	} else if (options.edges) {
		auto edgeCube = eos::samples::makeCubeMesh();
		auto edgeCubeMesh = eos::samples::addSampleMesh(renderer, edgeCube);
		if (!edgeCubeMesh) {
			std::fprintf(stderr, "edge mesh setup failed: %s\n", edgeCubeMesh.error().message.c_str());
			return 1;
		}
		eos::render::MaterialDesc description;
		description.definition = "lit_pbcel";
		description.baseColor = {0.78f, 0.52f, 0.38f, 1.0f};
		auto material = renderer.addMaterial(description);
		if (!material) {
			std::fprintf(stderr, "edge material setup failed: %s\n", material.error().message.c_str());
			return 1;
		}
		auto first = renderer.createEdgeGroup();
		auto second = renderer.createEdgeGroup();
		if (!first || !second) {
			std::fprintf(stderr, "edge group setup failed\n");
			return 1;
		}
		const float edgeWidth = options.edgesWide ? 0.02f : 0.0078125f;
		if (auto result = renderer.configureEdgeGroup(
				*first, {.color = {0.95f, 0.20f, 0.12f, 1.0f}, .width = edgeWidth, .threshold = 0.015f});
			!result) {
			std::fprintf(stderr, "edge group setup failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (auto result = renderer.configureEdgeGroup(
				*second, {.color = {0.10f, 0.75f, 0.95f, 1.0f}, .width = edgeWidth, .threshold = 0.015f});
			!result) {
			std::fprintf(stderr, "edge group setup failed: %s\n", result.error().message.c_str());
			return 1;
		}
		eos::samples::configureEdgeScene(scene, edgeCubeMesh->index, material->index, *first, *second);
	} else if (options.eyebrow) {
		auto quad = eos::samples::makeQuadMesh();
		auto quadMesh = eos::samples::addSampleMesh(renderer, quad);
		if (!quadMesh) {
			std::fprintf(stderr, "eyebrow mesh setup failed: %s\n", quadMesh.error().message.c_str());
			return 1;
		}
		eos::render::MaterialDesc hair;
		hair.definition = "lit_hair";
		hair.baseColor = {0.16f, 0.10f, 0.08f, 1.0f};
		auto hairMaterial = renderer.addMaterial(hair);
		if (!hairMaterial) {
			std::fprintf(stderr, "hair material setup failed: %s\n", hairMaterial.error().message.c_str());
			return 1;
		}
		eos::render::MaterialDesc eyebrow;
		eyebrow.definition = "lit_eyebrow";
		eyebrow.baseColor = {0.95f, 0.74f, 0.18f, 1.0f};
		auto eyebrowMaterial = renderer.addMaterial(eyebrow);
		if (!eyebrowMaterial) {
			std::fprintf(stderr, "eyebrow material setup failed: %s\n", eyebrowMaterial.error().message.c_str());
			return 1;
		}
		eos::render::MaterialDesc occluder;
		occluder.definition = "lit_hair";
		occluder.baseColor = {0.72f, 0.18f, 0.14f, 1.0f};
		auto occluderMaterial = renderer.addMaterial(occluder);
		if (!occluderMaterial) {
			std::fprintf(stderr, "eyebrow occluder setup failed: %s\n", occluderMaterial.error().message.c_str());
			return 1;
		}
		eos::samples::configureEyebrowScene(
			scene,
			quadMesh->index,
			hairMaterial->index,
			eyebrowMaterial->index,
			occluderMaterial->index,
			options.eyebrowDeepOccluder);
	} else if (options.mtoonCards) {
		auto sphere = eos::samples::makeSphereMesh();
		auto sphereMesh = renderer.addMesh(sphere.vertices, sphere.indices);
		if (!sphereMesh) {
			std::fprintf(stderr, "sphere mesh setup failed: %s\n", sphereMesh.error().message.c_str());
			return 1;
		}
		auto mirrored = eos::samples::makeMirroredQuadMesh();
		auto mirroredMesh = renderer.addMesh(mirrored.vertices, mirrored.indices);
		if (!mirroredMesh) {
			std::fprintf(stderr, "mirrored mesh setup failed: %s\n", mirroredMesh.error().message.c_str());
			return 1;
		}
		auto cards = eos::samples::createMToonCards(renderer);
		if (!cards) {
			std::fprintf(stderr, "MToon card setup failed: %s\n", cards.error().message.c_str());
			return 1;
		}
		std::vector<uint32_t> cardMaterials;
		cardMaterials.reserve(cards->size());
		for (const eos::render::MaterialHandle handle : *cards)
			cardMaterials.push_back(handle.index);
		eos::samples::configureMToonCardsScene(scene, sphereMesh->index, cardMaterials, mirroredMesh->index);
	} else if (options.mtoonNormalized) {
		auto sphere = eos::samples::makeSphereMesh();
		auto sphereMesh = renderer.addMesh(sphere.vertices, sphere.indices);
		if (!sphereMesh) {
			std::fprintf(stderr, "sphere mesh setup failed: %s\n", sphereMesh.error().message.c_str());
			return 1;
		}
		eos::samples::MToonSettings settings;
		settings.shadeColor = {0.12f, 0.05f, 0.2f, 1.0f};
		settings.shadingToony = 1.0f;
		settings.keyLightNormalization = true;
		auto parameters = eos::samples::mtoonParameters(settings);
		eos::render::MaterialDesc normalized;
		normalized.definition = "lit_mtoon";
		normalized.baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
		normalized.parameters = parameters.span();
		auto material = renderer.addMaterial(normalized);
		if (!material) {
			std::fprintf(stderr, "normalized material setup failed: %s\n", material.error().message.c_str());
			return 1;
		}
		eos::samples::configureSphereScene(
			scene, sphereMesh->index, material->index, options.illuminance, options.ambientFraction);
	} else if (options.multiDefinition) {
		const uint8_t white[4] = {255, 255, 255, 255};
		const eos::render::TextureLevelView whiteLevel{white, 1, 1};
		const uint8_t tintPixels[2 * 2 * 4] = {
			124,
			237,
			225,
			255,
			107,
			218,
			211,
			255,
			107,
			218,
			211,
			255,
			124,
			237,
			225,
			255,
		};
		const eos::render::TextureLevelView tintLevel{tintPixels, 2, 2};
		const eos::render::MaterialTexture textures[2] = {
			{"albedoTex", std::span<const eos::render::TextureLevelView>(&whiteLevel, 1), true},
			{"tintTex", std::span<const eos::render::TextureLevelView>(&tintLevel, 1), true},
		};
		const eos::render::MaterialSampler samplers[2] = {
			{"albedoSampler",
			 wgpu::AddressMode::Repeat,
			 wgpu::AddressMode::Repeat,
			 wgpu::AddressMode::Repeat,
			 wgpu::FilterMode::Linear,
			 wgpu::FilterMode::Linear,
			 wgpu::MipmapFilterMode::Linear,
			 1,
			 wgpu::CompareFunction::Undefined},
			{"tintSampler",
			 wgpu::AddressMode::ClampToEdge,
			 wgpu::AddressMode::ClampToEdge,
			 wgpu::AddressMode::ClampToEdge,
			 wgpu::FilterMode::Nearest,
			 wgpu::FilterMode::Nearest,
			 wgpu::MipmapFilterMode::Nearest,
			 1,
			 wgpu::CompareFunction::Undefined},
		};
		eos::render::MaterialDesc flat;
		flat.definition = "lit_flat";
		flat.baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
		flat.textures = std::span<const eos::render::MaterialTexture>(textures, 2);
		flat.samplers = std::span<const eos::render::MaterialSampler>(samplers, 2);
		auto flatMaterial = renderer.addMaterial(flat);
		if (!flatMaterial) {
			std::fprintf(stderr, "flat material setup failed: %s\n", flatMaterial.error().message.c_str());
			return 1;
		}
		if (auto result =
				renderer.setMaterialParameter(*flatMaterial, "tint", eos::math::Vec4f{1.0f, 1.0f, 1.0f, 1.0f});
			!result) {
			std::fprintf(stderr, "flat tint setup failed: %s\n", result.error().message.c_str());
			return 1;
		}
		eos::samples::configureMultiDefinitionScene(scene, cubeMesh->index, opaqueMaterial->index, flatMaterial->index);
	} else if (options.multiMaterial) {
		auto quad = eos::samples::makeQuadMesh();
		auto quadMesh = renderer.addMesh(quad.vertices, quad.indices);
		if (!quadMesh) {
			std::fprintf(stderr, "quad mesh setup failed: %s\n", quadMesh.error().message.c_str());
			return 1;
		}
		auto alphaTexture = eos::samples::makeAlphaCheckerTexture();
		const eos::render::TextureLevelView alphaLevel{alphaTexture.data(), 16, 16};
		const eos::render::MaterialTexture alphaTextureBinding{
			"albedoTex", std::span<const eos::render::TextureLevelView>(&alphaLevel, 1), true};
		eos::render::MaterialDesc alpha;
		alpha.definition = "lit_pbcel";
		alpha.baseColor = {0.55f, 0.8f, 1.0f, 1.0f};
		alpha.alphaCutoff = 0.5f;
		alpha.doubleSided = true;
		alpha.textures = std::span<const eos::render::MaterialTexture>(&alphaTextureBinding, 1);
		auto alphaMaterial = renderer.addMaterial(alpha);
		if (!alphaMaterial) {
			std::fprintf(stderr, "alpha material setup failed: %s\n", alphaMaterial.error().message.c_str());
			return 1;
		}
		eos::samples::configureMultiMaterialScene(
			scene, cubeMesh->index, quadMesh->index, opaqueMaterial->index, alphaMaterial->index);
	} else {
		eos::samples::configureCubeScene(scene, cubeMesh->index, opaqueMaterial->index);
	}

	eos::render::View renderView;
	renderView.outputTransform = options.tonemap;

	if (!options.reloadMaterialPath.empty()) {
		if (auto result = renderer.reloadMaterialPackFromFile(options.reloadMaterialPath); !result) {
			std::fprintf(stderr, "material reload failed: %s\n", result.error().message.c_str());
			return 1;
		}
	}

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
		std::fprintf(stderr, "pipelines did not become ready\n");
		return 1;
	}

	if (auto result =
			renderer.render(scene, renderView, view, wgpu::TextureFormat::RGBA8Unorm, options.width, options.height);
		!result) {
		std::fprintf(stderr, "render failed: %s\n", result.error().message.c_str());
		return 1;
	}
	renderer.stats().log("eos.samples.lit_cube");
	if (context.errorCount() != 0) {
		std::fprintf(stderr, "WebGPU reported %u error(s)\n", context.errorCount());
		return 1;
	}
	if (options.multiMaterial) {
		const eos::gpu::FrameStats& stats = renderer.stats();
		if (stats.draws != 5 || stats.instances != 8) {
			std::fprintf(
				stderr, "multi-material stats mismatch: draws=%u instances=%u\n", stats.draws, stats.instances);
			return 1;
		}
	}
	if (options.multiDefinition) {
		const eos::gpu::FrameStats& stats = renderer.stats();
		if (stats.draws != 5 || stats.instances != 4) {
			std::fprintf(
				stderr, "multi-definition stats mismatch: draws=%u instances=%u\n", stats.draws, stats.instances);
			return 1;
		}
	}
	if (options.mtoonCards) {
		const eos::gpu::FrameStats& stats = renderer.stats();
		if (stats.prepassDraws != 9 || stats.forwardDraws != 9) {
			std::fprintf(
				stderr, "MToon card stats mismatch: prepass=%u forward=%u\n", stats.prepassDraws, stats.forwardDraws);
			return 1;
		}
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
		"wrote %.*s (%ux%u)\n",
		static_cast<int>(options.output.size()),
		options.output.data(),
		options.width,
		options.height);
	if (options.measureOutline && !checkOutlineMetrics(png, options.width, options.height))
		return 1;
	return 0;
}
