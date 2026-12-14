#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <SDL3/SDL.h>
#include <SDL3/SDL_hints.h>

#include "capture.h"
#include "eos/core/log.h"
#include "eos/core/math.h"

#include "eos/gpu/context.h"
#include "eos/gpu/surface.h"
#include "eos/log/native.h"
#include "eos/platform/sdl3/app.h"
#include "eos/platform/sdl3/log.h"
#include "eos/platform/sdl3/surface.h"
#include "eos/render/renderer.h"
#include "sample_content.h"
#include "toon_material.h"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>

// clang-format off
EM_JS(int, eos_is_capture, (),
      { return new URLSearchParams(location.search).has('capture') ? 1 : 0; });

EM_JS(int, eos_variant_param, (), {
  const text = new URLSearchParams(location.search).get('variant');
  const value = text ? parseInt(text, 10) : 1;
  return Number.isFinite(value) ? value : 1;
});

EM_JS(int, eos_tonemap_param, (), {
  const text = new URLSearchParams(location.search).get('tonemap');
  const value = text ? parseInt(text, 10) : 1;
  return Number.isFinite(value) ? value : 1;
});

EM_JS(double, eos_gain_param, (), {
  const text = new URLSearchParams(location.search).get('gain');
  const value = text ? parseFloat(text) : 1.0;
  return Number.isFinite(value) ? value : 1.0;
});

EM_JS(int, eos_multi_material_param, (),
      { return new URLSearchParams(location.search).has('multi') ? 1 : 0; });

EM_JS(int, eos_multi_definition_param, (),
      { return new URLSearchParams(location.search).has('multi_definition') ? 1 : 0; });

EM_JS(int, eos_mtoon_cards_param, (),
      { return new URLSearchParams(location.search).has('mtoon') ? 1 : 0; });

EM_JS(int, eos_shadows_param, (),
      { return new URLSearchParams(location.search).has('shadows') ? 1 : 0; });

EM_JS(int, eos_shadows_low_param, (),
      { return new URLSearchParams(location.search).has('shadows_low') ? 1 : 0; });

EM_JS(int, eos_outline_world_param, (),
      { return new URLSearchParams(location.search).has('outline_world') ? 1 : 0; });

EM_JS(int, eos_outline_screen_param, (),
      { return new URLSearchParams(location.search).has('outline_screen') ? 1 : 0; });

EM_JS(int, eos_outline_lit_param, (),
      { return new URLSearchParams(location.search).has('outline_lit') ? 1 : 0; });

EM_JS(int, eos_edges_param, (),
      { return new URLSearchParams(location.search).has('edges') ? 1 : 0; });

EM_JS(int, eos_eyebrow_param, (),
      { return new URLSearchParams(location.search).has('eyebrow') ? 1 : 0; });

EM_JS(int, eos_deform_param, (),
      { return new URLSearchParams(location.search).has('deform') ? 1 : 0; });

EM_JS(void, eos_set_ready, (), { window.eosReady = true; });

EM_JS(void, eos_publish_capture, (const unsigned char* data, int size), {
  let binary = "";
  const chunk = 0x8000;
  for (let i = 0; i < size; i += chunk) {
    binary += String.fromCharCode.apply(
        null, HEAPU8.subarray(data + i, data + Math.min(i + chunk, size)));
  }
  window.eosCapture = btoa(binary);
  window.eosCaptureDone = true;
});
// clang-format on
#endif

namespace {

constexpr const char* kLogger = "eos.samples.lit_cube";
constexpr uint32_t kCaptureWidth = 256;
constexpr uint32_t kCaptureHeight = 256;

class LitCubeApp {
public:
	SDL_AppResult init(int argc, char** argv) {
		(void)argc;
		(void)argv;
		eos::log::initFromEnvironment();
		eos::log::installNative();
		eos::platform::sdl3::installLogBridge();

#if defined(__EMSCRIPTEN__)
		SDL_SetHint(SDL_HINT_EMSCRIPTEN_CANVAS_SELECTOR, "#canvas");
#endif

		if (!SDL_Init(SDL_INIT_VIDEO)) {
			std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
			return SDL_APP_FAILURE;
		}

		window_ = SDL_CreateWindow("eos - lit cube", 960, 540, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
		if (!window_) {
			std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
			return SDL_APP_FAILURE;
		}
		SDL_AddEventWatch(&LitCubeApp::eventWatch, this);
		EOS_LOG_INFO(kLogger, "window created");

		instance_ = eos::gpu::Context::createInstance("eos");

		auto surface = eos::platform::sdl3::makeSurface(instance_, window_);
		if (!surface) {
			std::fprintf(stderr, "surface creation failed: %s\n", surface.error().message.c_str());
			return SDL_APP_FAILURE;
		}
		auto ownedSurface = eos::gpu::Surface::create(instance_, std::move(*surface));
		if (!ownedSurface) {
			std::fprintf(stderr, "surface creation failed: %s\n", ownedSurface.error().message.c_str());
			return SDL_APP_FAILURE;
		}
		surface_.emplace(std::move(*ownedSurface));

		eos::gpu::Context::Options options;
		options.compatibleSurface = surface_->handle();
		context_.begin(instance_, options);

#if defined(__EMSCRIPTEN__)
		captureMode_ = eos_is_capture() != 0;
#else
		captureMode_ = std::getenv("EOS_CAPTURE") != nullptr;
#endif

		updatePixelSize();
		return SDL_APP_CONTINUE;
	}

	SDL_AppResult iterate() {
		context_.poll();

		if (context_.failed()) {
			std::fprintf(
				stderr,
				"gpu context failed: %s\n",
				context_.error() ? context_.error()->message.c_str() : "unknown error");
			return SDL_APP_FAILURE;
		}
		if (!context_.ready())
			return SDL_APP_CONTINUE;
		if (context_.errorCount() != 0) {
			std::fprintf(stderr, "WebGPU reported %u error(s)\n", context_.errorCount());
			return SDL_APP_FAILURE;
		}

		if (suspendRequested_.exchange(false, std::memory_order_acquire)) {
			if (surface_)
				surface_->suspend();
		}
		if (resumeRequested_.exchange(false, std::memory_order_acquire)) {
			if (surface_) {
				surface_->suspend();
#if defined(__ANDROID__)
				auto raw = eos::platform::sdl3::makeSurface(instance_, window_);
				if (!raw) {
					std::fprintf(stderr, "surface recreation failed: %s\n", raw.error().message.c_str());
					return SDL_APP_FAILURE;
				}
				surface_->reset(std::move(*raw));
#endif
			}
			updatePixelSize();
		}

		if (!renderer_.initialized()) {
			const eos::samples::MaterialAssets assets = eos::samples::materialAssets();
			eos::render::RendererConfig config;
			for (const eos::samples::MaterialPack& pack : assets.materialPacks)
				config.materialPacks.push_back({std::string(pack.name), pack.json});
			config.outputJson = assets.outputJson;
			config.prepassJson = assets.prepassJson;
			config.shadowJson = assets.shadowJson;
			config.edgeJson = assets.edgeJson;
			config.edgeMaskJson = assets.edgeMaskJson;
			if (auto result = renderer_.initialize(context_, config); !result) {
				std::fprintf(stderr, "renderer init failed: %s\n", result.error().message.c_str());
				return SDL_APP_FAILURE;
			}

			auto cube = eos::samples::makeCubeMesh();
			auto cubeMesh = renderer_.addMesh(cube.vertices, cube.indices);
			if (!cubeMesh) {
				std::fprintf(stderr, "mesh setup failed: %s\n", cubeMesh.error().message.c_str());
				return SDL_APP_FAILURE;
			}
			auto checker = eos::samples::makeCheckerTexture();
			const eos::render::TextureLevelView checkerLevel{checker.data(), 16, 16};
			const eos::render::MaterialTexture checkerTexture{
				"albedoTex", std::span<const eos::render::TextureLevelView>(&checkerLevel, 1), true};
#if defined(__EMSCRIPTEN__)
			const uint32_t variant = static_cast<uint32_t>(eos_variant_param());
			const uint32_t tonemap = static_cast<uint32_t>(eos_tonemap_param());
			const double gain = eos_gain_param();
			const bool multiMaterial = eos_multi_material_param() != 0;
			const bool multiDefinition = eos_multi_definition_param() != 0;
			const bool mtoonCards = eos_mtoon_cards_param() != 0;
			const bool shadows = eos_shadows_param() != 0;
			const bool shadowsLow = eos_shadows_low_param() != 0;
			const bool outlineWorld = eos_outline_world_param() != 0;
			const bool outlineScreen = eos_outline_screen_param() != 0;
			const bool outlineLit = eos_outline_lit_param() != 0;
			const bool edges = eos_edges_param() != 0;
			const bool eyebrow = eos_eyebrow_param() != 0;
			const bool deform = eos_deform_param() != 0;
#else
			const uint32_t variant = 1;
			const uint32_t tonemap = 1;
			const double gain = 1.0;
			const bool multiMaterial = false;
			const bool multiDefinition = false;
			const bool mtoonCards = false;
			const bool shadows = false;
			const bool shadowsLow = false;
			const bool outlineWorld = false;
			const bool outlineScreen = false;
			const bool outlineLit = false;
			const bool edges = false;
			const bool eyebrow = false;
			const bool deform = false;
#endif
			eos::render::MaterialDesc opaque;
			opaque.definition = variant == 0 ? "lit_unlit" : "lit_pbcel";
			opaque.baseColor = {1.0f, 0.6f, 0.45f, 1.0f};
			opaque.textures = std::span<const eos::render::MaterialTexture>(&checkerTexture, 1);
			auto opaqueMaterial = renderer_.addMaterial(opaque);
			if (!opaqueMaterial) {
				std::fprintf(stderr, "material setup failed: %s\n", opaqueMaterial.error().message.c_str());
				return SDL_APP_FAILURE;
			}
			if (auto result = renderer_.setOverride("kGain", gain); !result) {
				std::fprintf(stderr, "override setup failed: %s\n", result.error().message.c_str());
				return SDL_APP_FAILURE;
			}

			if (deform) {
				if (auto result = eos::samples::configureDeformScene(renderer_, scene_); !result) {
					std::fprintf(stderr, "deform scene setup failed: %s\n", result.error().message.c_str());
					return SDL_APP_FAILURE;
				}
			} else if (shadows || shadowsLow) {
				auto quad = eos::samples::makeQuadMesh();
				auto quadMesh = renderer_.addMesh(quad.vertices, quad.indices);
				if (!quadMesh) {
					std::fprintf(stderr, "quad mesh setup failed: %s\n", quadMesh.error().message.c_str());
					return SDL_APP_FAILURE;
				}

				eos::render::MaterialDesc ground;
				ground.definition = "lit_pbcel";
				ground.baseColor = {0.6f, 0.6f, 0.65f, 1.0f};
				ground.castShadow = false;
				eos::samples::ToonSettings groundSettings;
				groundSettings.shadingToony = shadowsLow ? 0.0f : 1.0f;
				auto groundParameters = eos::samples::toonParameters(groundSettings);
				if (shadowsLow)
					ground.parameters = groundParameters.span();
				auto groundMaterial = renderer_.addMaterial(ground);
				if (!groundMaterial) {
					std::fprintf(stderr, "ground material setup failed: %s\n", groundMaterial.error().message.c_str());
					return SDL_APP_FAILURE;
				}

				eos::render::MaterialDesc caster;
				caster.definition = "lit_pbcel";
				caster.baseColor = {0.95f, 0.55f, 0.25f, 1.0f};
				auto casterMaterial = renderer_.addMaterial(caster);
				if (!casterMaterial) {
					std::fprintf(stderr, "caster material setup failed: %s\n", casterMaterial.error().message.c_str());
					return SDL_APP_FAILURE;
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
				auto alphaCasterMaterial = renderer_.addMaterial(alphaCaster);
				if (!alphaCasterMaterial) {
					std::fprintf(
						stderr, "alpha caster setup failed: %s\n", alphaCasterMaterial.error().message.c_str());
					return SDL_APP_FAILURE;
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
				auto blendedMaterial = renderer_.addMaterial(blended);
				if (!blendedMaterial) {
					std::fprintf(stderr, "blended caster setup failed: %s\n", blendedMaterial.error().message.c_str());
					return SDL_APP_FAILURE;
				}

				eos::samples::configureShadowScene(
					scene_,
					quadMesh->index,
					cubeMesh->index,
					groundMaterial->index,
					casterMaterial->index,
					alphaCasterMaterial->index,
					blendedMaterial->index,
					shadowsLow);
			} else if (outlineWorld || outlineScreen) {
				auto sphere = eos::samples::makeSphereMesh();
				auto sphereMesh = eos::samples::addSampleMesh(renderer_, sphere);
				if (!sphereMesh) {
					std::fprintf(stderr, "outline mesh setup failed: %s\n", sphereMesh.error().message.c_str());
					return SDL_APP_FAILURE;
				}
				eos::samples::ToonSettings settings;
				settings.shadeColor = {0.18f, 0.08f, 0.10f, 1.0f};
				settings.outlineColor = {0.02f, 0.02f, 0.02f, 1.0f};
				settings.outlineWidth = outlineScreen ? 0.018f : 0.055f;
				settings.outlineWidthMode = outlineScreen ? 1.0f : 0.0f;
				auto parameters = eos::samples::toonParameters(settings);
				eos::render::MaterialDesc description;
				description.definition = "lit_pbcel";
				description.baseColor = {0.86f, 0.48f, 0.32f, 1.0f};
				description.parameters = parameters.span();
				auto material = renderer_.addMaterial(description);
				if (!material) {
					std::fprintf(stderr, "outline material setup failed: %s\n", material.error().message.c_str());
					return SDL_APP_FAILURE;
				}
				eos::samples::configureOutlineScene(scene_, sphereMesh->index, material->index, outlineScreen);
			} else if (outlineLit) {
				auto sphere = eos::samples::makeSphereMesh();
				auto sphereMesh = eos::samples::addSampleMesh(renderer_, sphere);
				if (!sphereMesh) {
					std::fprintf(stderr, "outline mesh setup failed: %s\n", sphereMesh.error().message.c_str());
					return SDL_APP_FAILURE;
				}
				const auto addOutline = [&](float mix,
											eos::math::Vec4f color) -> eos::Result<eos::render::MaterialHandle> {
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
					return renderer_.addMaterial(description);
				};
				auto unlitOutline = addOutline(0.0f, {0.08f, 0.08f, 0.08f, 1.0f});
				if (!unlitOutline) {
					std::fprintf(stderr, "unlit outline setup failed: %s\n", unlitOutline.error().message.c_str());
					return SDL_APP_FAILURE;
				}
				auto litOutline = addOutline(1.0f, {0.95f, 0.18f, 0.08f, 1.0f});
				if (!litOutline) {
					std::fprintf(stderr, "lit outline setup failed: %s\n", litOutline.error().message.c_str());
					return SDL_APP_FAILURE;
				}
				eos::samples::configureOutlineLitScene(
					scene_, sphereMesh->index, unlitOutline->index, litOutline->index);
			} else if (edges) {
				auto edgeCube = eos::samples::makeCubeMesh();
				auto edgeCubeMesh = eos::samples::addSampleMesh(renderer_, edgeCube);
				if (!edgeCubeMesh) {
					std::fprintf(stderr, "edge mesh setup failed: %s\n", edgeCubeMesh.error().message.c_str());
					return SDL_APP_FAILURE;
				}
				eos::render::MaterialDesc description;
				description.definition = "lit_pbcel";
				description.baseColor = {0.78f, 0.52f, 0.38f, 1.0f};
				auto material = renderer_.addMaterial(description);
				if (!material) {
					std::fprintf(stderr, "edge material setup failed: %s\n", material.error().message.c_str());
					return SDL_APP_FAILURE;
				}
				auto first = renderer_.createEdgeGroup();
				auto second = renderer_.createEdgeGroup();
				if (!first || !second) {
					std::fprintf(stderr, "edge group setup failed\n");
					return SDL_APP_FAILURE;
				}
				if (auto result = renderer_.configureEdgeGroup(
						*first, {.color = {0.95f, 0.20f, 0.12f, 1.0f}, .width = 0.0078125f, .threshold = 0.015f});
					!result) {
					std::fprintf(stderr, "edge group setup failed: %s\n", result.error().message.c_str());
					return SDL_APP_FAILURE;
				}
				if (auto result = renderer_.configureEdgeGroup(
						*second, {.color = {0.10f, 0.75f, 0.95f, 1.0f}, .width = 0.0078125f, .threshold = 0.015f});
					!result) {
					std::fprintf(stderr, "edge group setup failed: %s\n", result.error().message.c_str());
					return SDL_APP_FAILURE;
				}
				eos::samples::configureEdgeScene(scene_, edgeCubeMesh->index, material->index, *first, *second);
			} else if (eyebrow) {
				auto quad = eos::samples::makeQuadMesh();
				auto quadMesh = eos::samples::addSampleMesh(renderer_, quad);
				if (!quadMesh) {
					std::fprintf(stderr, "eyebrow mesh setup failed: %s\n", quadMesh.error().message.c_str());
					return SDL_APP_FAILURE;
				}
				eos::render::MaterialDesc hair;
				hair.definition = "lit_hair";
				hair.baseColor = {0.16f, 0.10f, 0.08f, 1.0f};
				auto hairMaterial = renderer_.addMaterial(hair);
				if (!hairMaterial) {
					std::fprintf(stderr, "hair material setup failed: %s\n", hairMaterial.error().message.c_str());
					return SDL_APP_FAILURE;
				}
				eos::render::MaterialDesc eyebrowDescription;
				eyebrowDescription.definition = "lit_eyebrow";
				eyebrowDescription.baseColor = {0.95f, 0.74f, 0.18f, 1.0f};
				auto eyebrowMaterial = renderer_.addMaterial(eyebrowDescription);
				if (!eyebrowMaterial) {
					std::fprintf(
						stderr, "eyebrow material setup failed: %s\n", eyebrowMaterial.error().message.c_str());
					return SDL_APP_FAILURE;
				}
				eos::render::MaterialDesc occluderDescription;
				occluderDescription.definition = "lit_hair";
				occluderDescription.baseColor = {0.72f, 0.18f, 0.14f, 1.0f};
				auto occluderMaterial = renderer_.addMaterial(occluderDescription);
				if (!occluderMaterial) {
					std::fprintf(
						stderr, "eyebrow occluder setup failed: %s\n", occluderMaterial.error().message.c_str());
					return SDL_APP_FAILURE;
				}
				eos::samples::configureEyebrowScene(
					scene_, quadMesh->index, hairMaterial->index, eyebrowMaterial->index, occluderMaterial->index);
			} else if (mtoonCards) {
				auto sphere = eos::samples::makeSphereMesh();
				auto sphereMesh = renderer_.addMesh(sphere.vertices, sphere.indices);
				if (!sphereMesh) {
					std::fprintf(stderr, "sphere mesh setup failed: %s\n", sphereMesh.error().message.c_str());
					return SDL_APP_FAILURE;
				}
				auto mirrored = eos::samples::makeMirroredQuadMesh();
				auto mirroredMesh = renderer_.addMesh(mirrored.vertices, mirrored.indices);
				if (!mirroredMesh) {
					std::fprintf(stderr, "mirrored mesh setup failed: %s\n", mirroredMesh.error().message.c_str());
					return SDL_APP_FAILURE;
				}
				auto cards = eos::samples::createMToonCards(renderer_);
				if (!cards) {
					std::fprintf(stderr, "MToon card setup failed: %s\n", cards.error().message.c_str());
					return SDL_APP_FAILURE;
				}
				std::vector<uint32_t> cardMaterials;
				cardMaterials.reserve(cards->size());
				for (const eos::render::MaterialHandle handle : *cards)
					cardMaterials.push_back(handle.index);
				eos::samples::configureMToonCardsScene(scene_, sphereMesh->index, cardMaterials, mirroredMesh->index);
			} else if (multiDefinition) {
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
				auto flatMaterial = renderer_.addMaterial(flat);
				if (!flatMaterial) {
					std::fprintf(stderr, "flat material setup failed: %s\n", flatMaterial.error().message.c_str());
					return SDL_APP_FAILURE;
				}
				if (auto result =
						renderer_.setMaterialParameter(*flatMaterial, "tint", eos::math::Vec4f{1.0f, 1.0f, 1.0f, 1.0f});
					!result) {
					std::fprintf(stderr, "flat tint setup failed: %s\n", result.error().message.c_str());
					return SDL_APP_FAILURE;
				}
				eos::samples::configureMultiDefinitionScene(
					scene_, cubeMesh->index, opaqueMaterial->index, flatMaterial->index);
			} else if (multiMaterial) {
				auto quad = eos::samples::makeQuadMesh();
				auto quadMesh = renderer_.addMesh(quad.vertices, quad.indices);
				if (!quadMesh) {
					std::fprintf(stderr, "quad mesh setup failed: %s\n", quadMesh.error().message.c_str());
					return SDL_APP_FAILURE;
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
				auto alphaMaterial = renderer_.addMaterial(alpha);
				if (!alphaMaterial) {
					std::fprintf(stderr, "alpha material setup failed: %s\n", alphaMaterial.error().message.c_str());
					return SDL_APP_FAILURE;
				}
				eos::samples::configureMultiMaterialScene(
					scene_, cubeMesh->index, quadMesh->index, opaqueMaterial->index, alphaMaterial->index);
			} else {
				eos::samples::configureCubeScene(scene_, cubeMesh->index, opaqueMaterial->index);
			}
			view_.outputTransform = tonemap;
		}

#if defined(EOS_MATERIAL_JSON) && defined(EOS_UNLIT_MATERIAL_JSON) && defined(EOS_FLAT_MATERIAL_JSON) &&               \
	!defined(__EMSCRIPTEN__)
		hotReloadCheck();
#endif

		if (captureMode_)
			return captureIterate();

		if (window_ && (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) != 0) {
			if (surface_ && surface_->configured())
				surface_->unconfigure();
			return SDL_APP_CONTINUE;
		}
		if (minimized_ || width_ == 0 || height_ == 0)
			return SDL_APP_CONTINUE;

		if (!surface_->configured()) {
			if (auto result = surface_->configure(context_, width_, height_); !result) {
				std::fprintf(stderr, "surface configure failed: %s\n", result.error().message.c_str());
				return SDL_APP_FAILURE;
			}
		}
		if (!renderer_.ready(surface_->format())) {
			if (auto result = renderer_.prepare(scene_, surface_->format()); !result) {
				std::fprintf(stderr, "renderer prepare failed: %s\n", result.error().message.c_str());
				return SDL_APP_FAILURE;
			}
			return SDL_APP_CONTINUE;
		}

		auto frame = surface_->acquire();
		if (!frame) {
			const auto& error = frame.error();
			switch (error.status) {
			case eos::gpu::SurfaceStatus::Timeout:
				return SDL_APP_CONTINUE;
			case eos::gpu::SurfaceStatus::Outdated:
			case eos::gpu::SurfaceStatus::Lost:
				surface_->unconfigure();
				return SDL_APP_CONTINUE;
			case eos::gpu::SurfaceStatus::Error:
			default:
				std::fprintf(stderr, "acquire failed: %s\n", error.message.c_str());
				return SDL_APP_FAILURE;
			}
		}

		if (auto result = renderer_.render(scene_, view_, frame->view, surface_->format(), width_, height_); !result) {
			std::fprintf(stderr, "render failed: %s\n", result.error().message.c_str());
			return SDL_APP_FAILURE;
		}

		if (auto result = surface_->present(); !result) {
			surface_->unconfigure();
			return SDL_APP_CONTINUE;
		}
		if (surface_->needsReconfigure())
			surface_->unconfigure();

		if (context_.errorCount() != 0) {
			std::fprintf(stderr, "WebGPU reported %u error(s)\n", context_.errorCount());
			return SDL_APP_FAILURE;
		}

#if defined(__EMSCRIPTEN__)
		if (!announcedReady_) {
			announcedReady_ = true;
			eos_set_ready();
		}
#endif
		return SDL_APP_CONTINUE;
	}

	SDL_AppResult event(const SDL_Event& event) {
		switch (event.type) {
		case SDL_EVENT_QUIT:
			return SDL_APP_SUCCESS;
		case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
			updatePixelSize();
			if (surface_)
				surface_->unconfigure();
			return SDL_APP_CONTINUE;
		case SDL_EVENT_WINDOW_MINIMIZED:
			minimized_ = true;
			if (surface_)
				surface_->unconfigure();
			return SDL_APP_CONTINUE;
		case SDL_EVENT_WINDOW_RESTORED:
			minimized_ = false;
			updatePixelSize();
			if (surface_)
				surface_->unconfigure();
			return SDL_APP_CONTINUE;
		case SDL_EVENT_KEY_DOWN:
			if (event.key.key == SDLK_ESCAPE)
				return SDL_APP_SUCCESS;
			return SDL_APP_CONTINUE;
		default:
			return SDL_APP_CONTINUE;
		}
	}

	void quit(SDL_AppResult result) {
		(void)result;
		if (window_)
			SDL_RemoveEventWatch(&LitCubeApp::eventWatch, this);
		captureTexture_ = {};
		captureView_ = {};
		renderer_.shutdown();
		if (surface_)
			surface_->unconfigure();
		surface_.reset();
		context_.reset();
		instance_ = nullptr;
		if (window_) {
			SDL_DestroyWindow(window_);
			window_ = nullptr;
		}
		SDL_Quit();
		eos::log::shutdownNative();
	}

private:
	static bool SDLCALL eventWatch(void* userdata, SDL_Event* event) {
		auto* self = static_cast<LitCubeApp*>(userdata);
		if (event->type == SDL_EVENT_WILL_ENTER_BACKGROUND) {
			self->suspendRequested_.store(true, std::memory_order_release);
		} else if (event->type == SDL_EVENT_DID_ENTER_FOREGROUND || event->type == SDL_EVENT_WINDOW_RESTORED) {
			self->resumeRequested_.store(true, std::memory_order_release);
		}
		return true;
	}

#if defined(EOS_MATERIAL_JSON) && defined(EOS_UNLIT_MATERIAL_JSON) && defined(EOS_FLAT_MATERIAL_JSON) &&               \
	!defined(__EMSCRIPTEN__)
	void hotReloadCheck() {
		const char* paths[3] = {EOS_MATERIAL_JSON, EOS_UNLIT_MATERIAL_JSON, EOS_FLAT_MATERIAL_JSON};
		for (size_t index = 0; index < 3; ++index) {
			std::error_code error;
			const auto writeTime = std::filesystem::last_write_time(paths[index], error);
			if (error || writeTime == lastMaterialWrite_[index])
				continue;
			lastMaterialWrite_[index] = writeTime;
			if (auto result = renderer_.reloadMaterialPackFromFile(paths[index]); !result) {
				EOS_LOG_WARN(kLogger, "hot reload failed: {}", result.error().message);
			}
		}
	}
#endif

	void updatePixelSize() {
		int width = 0;
		int height = 0;
		if (window_)
			SDL_GetWindowSizeInPixels(window_, &width, &height);
		width_ = width > 0 ? static_cast<uint32_t>(width) : 0;
		height_ = height > 0 ? static_cast<uint32_t>(height) : 0;
		const bool windowMinimized = window_ && (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) != 0;
		minimized_ = windowMinimized || width_ == 0 || height_ == 0;
	}

	SDL_AppResult captureIterate() {
		if (captureDone_) {
			if (context_.errorCount() != 0) {
				std::fprintf(stderr, "WebGPU reported %u error(s)\n", context_.errorCount());
				return SDL_APP_FAILURE;
			}
			return SDL_APP_SUCCESS;
		}
		if (!captureStarted_) {
			captureStarted_ = true;
			if (auto result = renderer_.prepare(scene_, wgpu::TextureFormat::RGBA8Unorm); !result) {
				std::fprintf(stderr, "renderer prepare failed: %s\n", result.error().message.c_str());
				return SDL_APP_FAILURE;
			}
			wgpu::TextureDescriptor descriptor{};
			descriptor.label = "web capture";
			descriptor.size = {kCaptureWidth, kCaptureHeight, 1};
			descriptor.format = wgpu::TextureFormat::RGBA8Unorm;
			descriptor.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::CopySrc;
			captureTexture_ = context_.device().CreateTexture(&descriptor);
			captureView_ = captureTexture_.CreateView();
		}
		if (!renderer_.ready(wgpu::TextureFormat::RGBA8Unorm))
			return SDL_APP_CONTINUE;
		if (captureRendered_)
			return SDL_APP_CONTINUE;

		captureRendered_ = true;
		if (auto result = renderer_.render(
				scene_, view_, captureView_, wgpu::TextureFormat::RGBA8Unorm, kCaptureWidth, kCaptureHeight);
			!result) {
			std::fprintf(stderr, "capture render failed: %s\n", result.error().message.c_str());
			return SDL_APP_FAILURE;
		}
		renderer_.stats().log(kLogger);

		eos::samples::captureToPng(
			context_.device(),
			context_.queue(),
			captureTexture_,
			kCaptureWidth,
			kCaptureHeight,
			[this](std::vector<uint8_t> png) {
#if defined(__EMSCRIPTEN__)
				if (context_.errorCount() != 0) {
					EM_ASM({
						window.eosCaptureError = "WebGPU reported validation/device errors";
						window.eosCaptureDone = true;
					});
				} else if (!png.empty()) {
					eos_publish_capture(png.data(), static_cast<int>(png.size()));
				} else {
					EM_ASM({
						window.eosCaptureError = "readback returned no pixels";
						window.eosCaptureDone = true;
					});
				}
#else
				if (context_.errorCount() != 0)
					std::fprintf(stderr, "WebGPU reported %u error(s)\n", context_.errorCount());
				std::printf("captured %zu bytes (native EOS_CAPTURE)\n", png.size());
#endif
				captureDone_ = true;
			});
		return SDL_APP_CONTINUE;
	}

	SDL_Window* window_ = nullptr;
	wgpu::Instance instance_;
	eos::gpu::Context context_;
	std::optional<eos::gpu::Surface> surface_;
	eos::render::Renderer renderer_;
	eos::render::View view_;
	eos::render::Scene scene_;
	wgpu::Texture captureTexture_;
	wgpu::TextureView captureView_;
	uint32_t width_ = 0;
	uint32_t height_ = 0;
	std::array<std::filesystem::file_time_type, 3> lastMaterialWrite_{};
	bool captureMode_ = false;
	bool captureStarted_ = false;
	bool captureRendered_ = false;
	bool captureDone_ = false;
	bool minimized_ = false;
	std::atomic<bool> suspendRequested_{false};
	std::atomic<bool> resumeRequested_{false};
#if defined(__EMSCRIPTEN__)
	bool announcedReady_ = false;
#endif
};

} // namespace

EOS_DECLARE_SDL3_APP(LitCubeApp)
