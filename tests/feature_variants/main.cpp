#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <boost/json.hpp>
#include <stb_image.h>
#include <webgpu/webgpu_cpp.h>

#include "alpha_only_material.h"
#include "capture.h"
#include "eos/asset_runtime/instance.h"
#include "eos/assets/gltf.h"
#include "eos/builtin_materials/materials.h"
#include "eos/core/log.h"
#include "eos/gpu/callback.h"
#include "eos/gpu/context.h"
#include "eos/render/renderer.h"
#include "feature_variants_material.h"
#include "sample_content.h"
#include "scene_helpers.h"

namespace {

constexpr const char* kLogger = "eos.tests.feature_variants";
constexpr uint32_t kWidth = 256;
constexpr uint32_t kHeight = 256;
constexpr wgpu::TextureFormat kColorFormat = wgpu::TextureFormat::RGBA8Unorm;

struct Pixel {
	uint8_t r = 0;
	uint8_t g = 0;
	uint8_t b = 0;
	uint8_t a = 0;
};

Pixel sample(const std::vector<uint8_t>& pixels, uint32_t width, uint32_t height, uint32_t x, uint32_t y) {
	if (pixels.empty() || x >= width || y >= height)
		return {};
	const size_t offset = (static_cast<size_t>(y) * width + x) * 4;
	return {pixels[offset], pixels[offset + 1], pixels[offset + 2], pixels[offset + 3]};
}

bool waitUntilReady(
	eos::gpu::Context& context,
	eos::render::Renderer& renderer,
	const eos::render::View* view = nullptr) {
	const auto ready = [&] {
		return renderer.ready(kColorFormat) && (view == nullptr || renderer.ready(*view, kColorFormat));
	};
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
	while (!ready() && std::chrono::steady_clock::now() < deadline) {
		context.poll();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	return ready();
}

bool capture(eos::gpu::Context& context, const wgpu::Texture& target, std::vector<uint8_t>& png) {
	bool done = false;
	eos::samples::captureToPng(
		context.device(), context.queue(), target, kWidth, kHeight, [&](std::vector<uint8_t> bytes) {
			png = std::move(bytes);
			done = true;
		});
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
	while (!done && std::chrono::steady_clock::now() < deadline) {
		context.poll();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	return done && !png.empty();
}

bool decode(const std::vector<uint8_t>& png, std::vector<uint8_t>& pixels) {
	int width = 0;
	int height = 0;
	int channels = 0;
	unsigned char* data =
		stbi_load_from_memory(png.data(), static_cast<int>(png.size()), &width, &height, &channels, STBI_rgb_alpha);
	if (data == nullptr || width != static_cast<int>(kWidth) || height != static_cast<int>(kHeight))
		return false;
	pixels.assign(data, data + static_cast<size_t>(width) * height * 4);
	stbi_image_free(data);
	return true;
}

bool readBufferRegion(
	eos::gpu::Context& context,
	const wgpu::Buffer& source,
	uint64_t offset,
	uint64_t size,
	std::vector<uint8_t>& out) {
	wgpu::BufferDescriptor descriptor{};
	descriptor.label = "test readback";
	descriptor.size = size;
	descriptor.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead;
	wgpu::Buffer buffer = context.device().CreateBuffer(&descriptor);
	if (!buffer)
		return false;
	wgpu::CommandEncoder encoder = context.device().CreateCommandEncoder();
	encoder.CopyBufferToBuffer(source, offset, buffer, 0, size);
	wgpu::CommandBuffer commands = encoder.Finish();
	context.queue().Submit(1, &commands);
	bool done = false;
	bool ok = false;
	buffer.MapAsync(
		wgpu::MapMode::Read, 0, size, eos::gpu::callbackMode(), [&](wgpu::MapAsyncStatus status, wgpu::StringView) {
			if (status == wgpu::MapAsyncStatus::Success) {
				const auto* mapped = static_cast<const uint8_t*>(buffer.GetConstMappedRange(0, size));
				if (mapped != nullptr) {
					out.assign(mapped, mapped + size);
					ok = true;
				}
			}
			done = true;
		});
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
	while (!done && std::chrono::steady_clock::now() < deadline) {
		context.poll();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	if (done)
		buffer.Unmap();
	return ok;
}

bool isClearBackground(const Pixel& pixel) {
	return pixel.r >= 23 && pixel.r <= 27 && pixel.g >= 23 && pixel.g <= 27 && pixel.b >= 27 && pixel.b <= 31 &&
		   pixel.a == 255;
}

eos::Result<eos::render::MeshHandle> makeSkinnedQuad(
	eos::render::Renderer& renderer,
	const eos::samples::MeshData& quad,
	uint16_t joint = 0,
	bool withMorph = false) {
	std::vector<eos::math::Vec3f> positions;
	std::vector<eos::math::Vec3f> normals;
	std::vector<eos::math::Vec4f> tangents;
	std::vector<eos::math::Vec2f> uvs;
	std::vector<std::array<uint16_t, 4>> joints;
	std::vector<std::array<uint16_t, 4>> weights;
	positions.reserve(quad.vertices.size());
	normals.reserve(quad.vertices.size());
	tangents.reserve(quad.vertices.size());
	uvs.reserve(quad.vertices.size());
	joints.reserve(quad.vertices.size());
	weights.reserve(quad.vertices.size());
	for (const eos::render::Vertex& vertex : quad.vertices) {
		positions.push_back(vertex.position);
		normals.push_back(vertex.normal);
		tangents.push_back(vertex.tangent);
		uvs.push_back(vertex.uv);
		joints.push_back({joint, 0, 0, 0});
		weights.push_back({65535, 0, 0, 0});
	}
	eos::render::MeshDesc desc;
	desc.positions = positions;
	desc.normals = normals;
	desc.tangents = tangents;
	desc.uvs = uvs;
	const std::vector<eos::math::Vec3f> offsets(positions.size(), eos::math::Vec3f{0.5f, 0.0f, 0.0f});
	const std::array<eos::render::MorphTargetDesc, 1> morphTargets = {{{offsets, {}, {}}}};
	desc.joints = joints;
	desc.weights = weights;
	if (withMorph)
		desc.morphTargets = morphTargets;
	desc.indices = quad.indices;
	desc.name = withMorph ? "deform_quad" : "skinned_quad";
	return renderer.addMesh(desc);
}

eos::Result<eos::render::MeshHandle>
makeMorphQuad(eos::render::Renderer& renderer, const eos::samples::MeshData& quad) {
	std::vector<eos::math::Vec3f> positions;
	std::vector<eos::math::Vec3f> normals;
	std::vector<eos::math::Vec4f> tangents;
	std::vector<eos::math::Vec2f> uvs;
	positions.reserve(quad.vertices.size());
	normals.reserve(quad.vertices.size());
	tangents.reserve(quad.vertices.size());
	uvs.reserve(quad.vertices.size());
	for (const eos::render::Vertex& vertex : quad.vertices) {
		positions.push_back(vertex.position);
		normals.push_back(vertex.normal);
		tangents.push_back(vertex.tangent);
		uvs.push_back(vertex.uv);
	}
	const std::vector<eos::math::Vec3f> offsets(positions.size(), eos::math::Vec3f{1.0f, 0.0f, 0.0f});
	const std::array<eos::render::MorphTargetDesc, 1> targets = {{{offsets, {}, {}}}};
	eos::render::MeshDesc desc;
	desc.positions = positions;
	desc.normals = normals;
	desc.tangents = tangents;
	desc.uvs = uvs;
	desc.morphTargets = targets;
	desc.indices = quad.indices;
	desc.name = "morph_quad";
	return renderer.addMesh(desc);
}

void buildScene(
	eos::world::Scene& scene,
	eos::render::MeshHandle staticMesh,
	eos::render::MeshHandle skinnedMesh,
	eos::render::MaterialHandle material) {
	scene.clear();
	scene.camera.position = {0.0f, 0.0f, 3.0f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	scene.camera.fovYRadians = eos::math::radians(45.0f);
	scene.camera.ev100 = 14.0f;
	scene.lights.keyLight().direction = {0.0f, 0.0f, -1.0f};
	scene.lights.keyLight().color = {1.0f, 1.0f, 1.0f};
	scene.lights.keyLight().illuminance = 100000.0f;

	const auto add = [&](eos::render::MeshHandle mesh, float x) {
		const eos::world::Entity entity = scene.create();
		scene.transforms().setLocal(entity, eos::math::translationMatrix({x, 0.0f, 0.0f}));
		scene.renderables().add(entity, {.mesh = mesh, .material = material});
	};
	add(staticMesh, -0.7f);
	add(skinnedMesh, 0.7f);
}

std::string withoutPrepassPass() {
	boost::json::value document = boost::json::parse(eos::generated::kFeatureVariantsMaterialJson());
	boost::json::object& material = document.as_object()["materials"].as_array()[0].as_object();
	boost::json::array& passes = material["passes"].as_array();
	boost::json::array filtered;
	for (const boost::json::value& passValue : passes) {
		if (passValue.as_object().at("kind").as_string() == "prepass")
			continue;
		filtered.push_back(passValue);
	}
	passes = std::move(filtered);
	return boost::json::serialize(document);
}

std::string withoutSkinningVariants() {
	boost::json::value document = boost::json::parse(eos::generated::kFeatureVariantsMaterialJson());
	boost::json::object& material = document.as_object()["materials"].as_array()[0].as_object();
	material["declaredFeatureMask"] = 0;
	for (boost::json::value& passValue : material["passes"].as_array()) {
		boost::json::object& pass = passValue.as_object();
		boost::json::array filtered;
		for (const boost::json::value& variant : pass["variants"].as_array()) {
			if (variant.as_object().at("key").as_int64() != 0)
				continue;
			filtered.push_back(variant);
		}
		pass["variants"] = std::move(filtered);
	}
	return boost::json::serialize(document);
}

std::string withForwardCull(std::string_view cull) {
	boost::json::value document = boost::json::parse(eos::generated::kFeatureVariantsMaterialJson());
	boost::json::object& material = document.as_object()["materials"].as_array()[0].as_object();
	bool found = false;
	for (boost::json::value& passValue : material["passes"].as_array()) {
		boost::json::object& pass = passValue.as_object();
		if (pass.at("kind").as_string() != "forward")
			continue;
		pass["renderState"].as_object()["cull"] = cull;
		found = true;
	}
	if (!found)
		return {};
	return boost::json::serialize(document);
}

std::string withoutVertexInvariant() {
	boost::json::value document = boost::json::parse(eos::generated::kFeatureVariantsMaterialJson());
	boost::json::object& material = document.as_object()["materials"].as_array()[0].as_object();
	for (boost::json::value& passValue : material["passes"].as_array()) {
		boost::json::object& pass = passValue.as_object();
		if (pass.at("kind").as_string() != "forward")
			continue;
		for (boost::json::value& variantValue : pass["variants"].as_array()) {
			boost::json::object& variant = variantValue.as_object();
			std::string vertex = std::string(variant.at("vertexWgsl").as_string());
			const std::string marker = "@invariant @builtin(position)";
			const size_t found = vertex.find(marker);
			if (found == std::string::npos)
				continue;
			vertex.replace(found, marker.size(), "@builtin(position)");
			variant["vertexWgsl"] = std::move(vertex);
		}
	}
	return boost::json::serialize(document);
}

bool noPassVariantReadsDeformBuffers() {
	const boost::json::value document = boost::json::parse(eos::generated::kFeatureVariantsMaterialJson());
	const boost::json::object& material = document.as_object().at("materials").as_array()[0].as_object();
	for (const boost::json::value& passValue : material.at("passes").as_array()) {
		const boost::json::object& pass = passValue.as_object();
		for (const boost::json::value& variantValue : pass.at("variants").as_array()) {
			const boost::json::object& variant = variantValue.as_object();
			const std::string vertex = variant.at("vertexWgsl").as_string().c_str();
			for (const char* needle : {"jointMatrices", "morphDeltas", "morphWeights", "skinOffset"}) {
				if (vertex.find(needle) != std::string::npos)
					return false;
			}
		}
	}
	return true;
}

} // namespace

int main() {
	eos::log::initFromEnvironment();
	if (!noPassVariantReadsDeformBuffers()) {
		std::fprintf(stderr, "a draw pass variant still reads deformation resources\n");
		return 1;
	}

	wgpu::Instance instance = eos::gpu::Context::createInstance("eos-feature-variants");
	eos::gpu::Context context;
	context.begin(instance);
	context.wait();
	if (!context.ready()) {
		std::fprintf(
			stderr, "gpu context failed: %s\n", context.error() ? context.error()->message.c_str() : "unknown error");
		return 1;
	}

	wgpu::TextureDescriptor targetDescriptor{};
	targetDescriptor.label = "feature variant target";
	targetDescriptor.size = {kWidth, kHeight, 1};
	targetDescriptor.format = kColorFormat;
	targetDescriptor.usage = static_cast<wgpu::TextureUsage>(
		static_cast<uint64_t>(wgpu::TextureUsage::RenderAttachment) |
		static_cast<uint64_t>(wgpu::TextureUsage::CopySrc));
	wgpu::Texture target = context.device().CreateTexture(&targetDescriptor);
	wgpu::TextureView view = target.CreateView();

	eos::render::RendererConfig config;
	config.materialPacks.push_back({"feature_variants", eos::generated::kFeatureVariantsMaterialJson()});
	config.materialPacks.push_back({"alpha_only", eos::generated::kAlphaOnlyMaterialJson()});

	eos::render::Renderer renderer;
	if (auto result = renderer.initialize(context, config); !result) {
		std::fprintf(stderr, "renderer init failed: %s\n", result.error().message.c_str());
		return 1;
	}

	// An empty scene must clear and present without requiring any meshes,
	// materials or drawable items. This also completes the engine-owned output
	// and edge pipelines before the pending-pipeline test below.
	{
		eos::world::Scene emptyScene;
		eos::render::View emptyView;
		emptyView.outputTransform = 0;
		if (auto result = renderer.prepare(emptyScene, kColorFormat); !result) {
			std::fprintf(stderr, "empty scene prepare failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!waitUntilReady(context, renderer)) {
			std::fprintf(stderr, "empty scene pipelines did not become ready\n");
			return 1;
		}
		if (auto result = renderer.render(emptyScene, emptyView, view, kColorFormat, kWidth, kHeight); !result) {
			std::fprintf(stderr, "empty scene render failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (renderer.stats().passes != 2 || renderer.stats().forwardDraws != 0 ||
			renderer.stats().prepassInstances != 0 || renderer.stats().shadowInstances != 0) {
			std::fprintf(
				stderr,
				"empty scene stats were wrong: passes=%u forward=%u prepass=%u shadow=%u\n",
				renderer.stats().passes,
				renderer.stats().forwardDraws,
				renderer.stats().prepassInstances,
				renderer.stats().shadowInstances);
			return 1;
		}
		std::vector<uint8_t> emptyPng;
		std::vector<uint8_t> emptyPixels;
		if (!capture(context, target, emptyPng) || !decode(emptyPng, emptyPixels)) {
			std::fprintf(stderr, "empty scene readback failed\n");
			return 1;
		}
		const Pixel center = sample(emptyPixels, kWidth, kHeight, 128, 128);
		if (!isClearBackground(center)) {
			std::fprintf(
				stderr,
				"empty scene did not clear to the background: (%u,%u,%u,%u)\n",
				center.r,
				center.g,
				center.b,
				center.a);
			return 1;
		}
		if (context.errorCount() != 0) {
			std::fprintf(stderr, "empty scene reported %u WebGPU error(s)\n", context.errorCount());
			return 1;
		}
	}

	// Post packs use the same reload/invalidation path as material packs:
	// editing a post shader invalidates its cached pipelines and rebuilds the
	// FullscreenPass on the next prepare.
	{
		boost::json::value document = boost::json::parse(eos::builtin::materialAssets().bloomDownJson);
		boost::json::object& material = document.as_object()["materials"].as_array()[0].as_object();
		boost::json::array& passes = material["passes"].as_array();
		boost::json::object& pass = passes[0].as_object();
		boost::json::array& variants = pass["variants"].as_array();
		boost::json::object& variant = variants[0].as_object();
		std::string fragment = variant["fragmentWgsl"].as_string().c_str();
		fragment += "\n// post-pack reload\n";
		variant["fragmentWgsl"] = std::move(fragment);
		const std::string reloaded = boost::json::serialize(document);

		eos::render::View bloomView;
		bloomView.outputTransform = 0;
		bloomView.bloom.enabled = true;
		if (auto result = renderer.reloadMaterialPack(reloaded); !result) {
			std::fprintf(stderr, "post pack reload failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (renderer.ready(bloomView, kColorFormat)) {
			std::fprintf(stderr, "post pack reload left old bloom pipelines ready\n");
			return 1;
		}
		if (!waitUntilReady(context, renderer, &bloomView)) {
			std::fprintf(stderr, "reloaded post pipelines did not become ready\n");
			return 1;
		}
		eos::world::Scene postReloadScene;
		if (auto result = renderer.prepare(postReloadScene, kColorFormat); !result) {
			std::fprintf(stderr, "post reload prepare failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!waitUntilReady(context, renderer, &bloomView)) {
			std::fprintf(stderr, "post reload prepare pipelines did not become ready\n");
			return 1;
		}
		if (auto result = renderer.render(postReloadScene, bloomView, view, kColorFormat, kWidth, kHeight); !result) {
			std::fprintf(stderr, "post reload render failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (context.errorCount() != 0) {
			std::fprintf(stderr, "post reload reported %u WebGPU error(s)\n", context.errorCount());
			return 1;
		}
		if (auto result = renderer.reloadMaterialPack(eos::builtin::materialAssets().bloomDownJson); !result) {
			std::fprintf(stderr, "post pack restore failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!waitUntilReady(context, renderer, &bloomView)) {
			std::fprintf(stderr, "restored post pipelines did not become ready\n");
			return 1;
		}
	}

	const eos::samples::MeshData quad = eos::samples::makeQuadMesh();
	auto staticMesh = eos::samples::addSampleMesh(renderer, quad);
	if (!staticMesh) {
		std::fprintf(stderr, "static mesh failed: %s\n", staticMesh.error().message.c_str());
		return 1;
	}
	auto skinnedMesh = makeSkinnedQuad(renderer, quad);
	if (!skinnedMesh) {
		std::fprintf(stderr, "skinned mesh failed: %s\n", skinnedMesh.error().message.c_str());
		return 1;
	}

	eos::render::MaterialDesc material;
	material.definition = "feature_variants";
	auto materialHandle = renderer.addMaterial(material);
	if (!materialHandle) {
		std::fprintf(stderr, "material setup failed: %s\n", materialHandle.error().message.c_str());
		return 1;
	}
	const eos::render::MaterialHandle materialValue = *materialHandle;

	eos::world::Scene scene;
	buildScene(scene, *staticMesh, *skinnedMesh, materialValue);
	eos::render::View renderView;
	renderView.outputTransform = 0;

	if (auto result = renderer.prepare(scene, kColorFormat); !result) {
		std::fprintf(stderr, "prepare failed: %s\n", result.error().message.c_str());
		return 1;
	}
	// Rendering before the async material pipelines complete must succeed and
	// skip the pending draws rather than issuing them or failing.
	if (auto result = renderer.render(scene, renderView, view, kColorFormat, kWidth, kHeight); !result) {
		std::fprintf(stderr, "pending-pipeline render failed: %s\n", result.error().message.c_str());
		return 1;
	}
	if (renderer.stats().forwardDraws != 0 || renderer.stats().prepassDraws != 0 || renderer.stats().shadowDraws != 0) {
		std::fprintf(
			stderr,
			"pending pipelines still drew: forward=%u prepass=%u shadow=%u\n",
			renderer.stats().forwardDraws,
			renderer.stats().prepassDraws,
			renderer.stats().shadowDraws);
		return 1;
	}
	{
		std::vector<uint8_t> pendingPng;
		std::vector<uint8_t> pendingPixels;
		if (!capture(context, target, pendingPng) || !decode(pendingPng, pendingPixels)) {
			std::fprintf(stderr, "pending-pipeline readback failed\n");
			return 1;
		}
		const Pixel center = sample(pendingPixels, kWidth, kHeight, 128, 128);
		if (!isClearBackground(center)) {
			std::fprintf(
				stderr, "pending pipeline draw left pixels: (%u,%u,%u,%u)\n", center.r, center.g, center.b, center.a);
			return 1;
		}
	}
	if (!waitUntilReady(context, renderer)) {
		std::fprintf(stderr, "pipelines did not become ready\n");
		return 1;
	}
	if (auto result = renderer.render(scene, renderView, view, kColorFormat, kWidth, kHeight); !result) {
		std::fprintf(stderr, "render failed: %s\n", result.error().message.c_str());
		return 1;
	}
	renderer.stats().log(kLogger);

	std::vector<uint8_t> png;
	if (!capture(context, target, png)) {
		std::fprintf(stderr, "readback failed\n");
		return 1;
	}
	std::vector<uint8_t> pixels;
	if (!decode(png, pixels)) {
		std::fprintf(stderr, "png decode failed\n");
		return 1;
	}
	const Pixel left = sample(pixels, kWidth, kHeight, 56, 128);
	const Pixel right = sample(pixels, kWidth, kHeight, 200, 128);
	if (left.b < 150 || left.r > 100 || right.b < 150 || right.r > 100) {
		std::fprintf(
			stderr,
			"variant selection mismatch: left=(%u,%u,%u) right=(%u,%u,%u)\n",
			left.r,
			left.g,
			left.b,
			right.r,
			right.g,
			right.b);
		return 1;
	}

	// A joint-bearing mesh must be rejected when the material does not declare
	// skinning, and the error must identify both the material and the mesh.
	eos::render::MaterialDesc unsupportedDescription;
	unsupportedDescription.definition = "lit_unlit";
	auto unsupportedMaterial = renderer.addMaterial(unsupportedDescription);
	if (!unsupportedMaterial) {
		std::fprintf(stderr, "unsupported material setup failed: %s\n", unsupportedMaterial.error().message.c_str());
		return 1;
	}
	const eos::world::RenderableDesc unsupportedDesc{.mesh = *skinnedMesh, .material = *unsupportedMaterial};
	// The same rejection is available at add time instead of waiting for
	// prepare/pipeline construction.
	const auto addTime = renderer.validateRenderable(unsupportedDesc);
	if (addTime || addTime.error().message.find("skinning") == std::string::npos) {
		std::fprintf(
			stderr,
			"add-time renderable validation missed the unsupported pair: %s\n",
			addTime ? "no error" : addTime.error().message.c_str());
		return 1;
	}
	eos::world::Scene unsupportedScene;
	unsupportedScene.camera = scene.camera;
	unsupportedScene.lights = scene.lights;
	const eos::world::Entity only = unsupportedScene.create();
	unsupportedScene.transforms().setLocal(only, eos::math::translationMatrix({0.0f, 0.0f, 0.0f}));
	unsupportedScene.renderables().add(only, unsupportedDesc);
	const auto unsupported = renderer.prepare(unsupportedScene, kColorFormat);
	const bool mentionsMaterial =
		!unsupported && (unsupported.error().message.find("lit_unlit") != std::string::npos ||
						 unsupported.error().message.find("FeatureVariantMaterial") != std::string::npos);
	if (unsupported || unsupported.error().message.find("skinning") == std::string::npos || !mentionsMaterial ||
		unsupported.error().message.find("skinned_quad") == std::string::npos) {
		std::fprintf(
			stderr,
			"unsupported skinning mesh was not rejected with material and mesh context: %s\n",
			unsupported ? "no error" : unsupported.error().message.c_str());
		return 1;
	}

	// Restore the drawable scene before testing reload rejection.
	if (auto result = renderer.prepare(scene, kColorFormat); !result) {
		std::fprintf(stderr, "scene restore failed: %s\n", result.error().message.c_str());
		return 1;
	}
	if (!waitUntilReady(context, renderer)) {
		std::fprintf(stderr, "restored scene did not become ready\n");
		return 1;
	}

	// A declared prepass that lacks the active skinning variant must fail
	// before the reload commits.
	{
		const auto missingPrepass = renderer.reloadMaterialPack(withoutPrepassPass());
		const bool mentionsPrepass =
			!missingPrepass && missingPrepass.error().message.find("prepass") != std::string::npos;
		const bool missingMessage =
			!missingPrepass && (missingPrepass.error().message.find("missing") != std::string::npos ||
								missingPrepass.error().message.find("must declare") != std::string::npos);
		if (missingPrepass || !mentionsPrepass || !missingMessage) {
			std::fprintf(
				stderr,
				"missing prepass variant was not rejected explicitly: %s\n",
				missingPrepass ? "no error" : missingPrepass.error().message.c_str());
			return 1;
		}
	}
	if (!renderer.ready(kColorFormat)) {
		std::fprintf(stderr, "prepass reload rejection invalidated the prepared scene\n");
		return 1;
	}

	const std::string modified = withoutSkinningVariants();
	if (auto result = renderer.reloadMaterialPack(modified); result) {
		std::fprintf(stderr, "reload removing an active skinning variant was accepted\n");
		return 1;
	}
	if (!renderer.ready(kColorFormat)) {
		std::fprintf(stderr, "reload rejection invalidated the previous prepared scene\n");
		return 1;
	}
	if (auto result = renderer.render(scene, renderView, view, kColorFormat, kWidth, kHeight); !result) {
		std::fprintf(stderr, "render after rejected reload failed: %s\n", result.error().message.c_str());
		return 1;
	}
	if (!capture(context, target, png) || !decode(png, pixels)) {
		std::fprintf(stderr, "post-reload readback failed\n");
		return 1;
	}
	const Pixel afterLeft = sample(pixels, kWidth, kHeight, 56, 128);
	const Pixel afterRight = sample(pixels, kWidth, kHeight, 200, 128);
	if (afterLeft.b < 150 || afterRight.b < 150) {
		std::fprintf(
			stderr,
			"previous scene did not remain drawable after rejected reload: left=(%u,%u,%u) right=(%u,%u,%u)\n",
			afterLeft.r,
			afterLeft.g,
			afterLeft.b,
			afterRight.r,
			afterRight.g,
			afterRight.b);
		return 1;
	}

	// A forward-only alpha-mask specialization must leave the shared prepass and
	// shadow fallbacks at mask 0 instead of failing the draw.
	eos::render::MaterialDesc alphaOnly;
	alphaOnly.definition = "alpha_only";
	alphaOnly.alphaCutoff = 0.5f;
	auto alphaMaterial = renderer.addMaterial(alphaOnly);
	if (!alphaMaterial) {
		std::fprintf(stderr, "alpha-only material setup failed: %s\n", alphaMaterial.error().message.c_str());
		return 1;
	}
	auto depthEdgeGroup = renderer.createEdgeGroup();
	if (!depthEdgeGroup) {
		std::fprintf(stderr, "depth edge group allocation failed\n");
		return 1;
	}
	if (auto result = renderer.configureEdgeGroup(
			*depthEdgeGroup, {.color = {0.95f, 0.20f, 0.12f, 1.0f}, .width = 0.0078125f, .threshold = 0.015f});
		!result) {
		std::fprintf(stderr, "depth edge group configure failed: %s\n", result.error().message.c_str());
		return 1;
	}
	eos::world::Scene alphaScene;
	alphaScene.camera = scene.camera;
	alphaScene.lights = scene.lights;
	const eos::world::Entity alphaEntity = alphaScene.create();
	alphaScene.transforms().setLocal(alphaEntity, eos::math::translationMatrix({0.0f, 0.0f, 0.0f}));
	alphaScene.renderables().add(
		alphaEntity, {.mesh = *staticMesh, .material = *alphaMaterial, .edgeGroup = *depthEdgeGroup});
	if (auto result = renderer.prepare(alphaScene, kColorFormat); !result) {
		std::fprintf(stderr, "alpha-only prepare failed: %s\n", result.error().message.c_str());
		return 1;
	}
	if (!waitUntilReady(context, renderer)) {
		std::fprintf(stderr, "alpha-only pipelines did not become ready\n");
		return 1;
	}
	if (auto result = renderer.render(alphaScene, renderView, view, kColorFormat, kWidth, kHeight); !result) {
		std::fprintf(stderr, "alpha-only render failed: %s\n", result.error().message.c_str());
		return 1;
	}
	if (renderer.stats().prepassInstances != 1 || renderer.stats().shadowInstances != 4) {
		std::fprintf(
			stderr,
			"alpha-only depth passes used the wrong mask: prepass=%u shadow=%u\n",
			renderer.stats().prepassInstances,
			renderer.stats().shadowInstances);
		return 1;
	}

	// render() skips one unsupported pair and still draws the valid item.
	eos::world::Scene mixedScene;
	mixedScene.camera = scene.camera;
	mixedScene.lights = scene.lights;
	const eos::world::Entity validEntity = mixedScene.create();
	mixedScene.transforms().setLocal(validEntity, eos::math::translationMatrix({-0.7f, 0.0f, 0.0f}));
	mixedScene.renderables().add(
		validEntity, {.mesh = *staticMesh, .material = materialValue, .edgeGroup = *depthEdgeGroup});
	const eos::world::Entity invalidEntity = mixedScene.create();
	mixedScene.transforms().setLocal(invalidEntity, eos::math::translationMatrix({0.7f, 0.0f, 0.0f}));
	mixedScene.renderables().add(
		invalidEntity, {.mesh = *skinnedMesh, .material = *unsupportedMaterial, .edgeGroup = *depthEdgeGroup});
	if (auto result = renderer.render(mixedScene, renderView, view, kColorFormat, kWidth, kHeight); !result) {
		std::fprintf(stderr, "mixed valid/invalid render failed: %s\n", result.error().message.c_str());
		return 1;
	}
	if (renderer.stats().forwardDraws != 1 || renderer.stats().prepassInstances != 1 ||
		renderer.stats().shadowInstances != 4) {
		std::fprintf(
			stderr,
			"rejected mixed item leaked into a pass: forward=%u prepass=%u shadow=%u\n",
			renderer.stats().forwardDraws,
			renderer.stats().prepassInstances,
			renderer.stats().shadowInstances);
		return 1;
	}

	// With edges active the prepass runs, but a transparent material without
	// depth write must still stay out of it while the opaque item draws.
	{
		eos::render::MaterialDesc transparentDesc;
		transparentDesc.definition = "lit_pbcel";
		transparentDesc.baseColor = {0.9f, 0.4f, 0.5f, 0.4f};
		transparentDesc.overrideBlend = true;
		transparentDesc.blend = eos::material::BlendMode::Alpha;
		auto transparentMaterial = renderer.addMaterial(transparentDesc);
		if (!transparentMaterial) {
			std::fprintf(
				stderr, "transparent material setup failed: %s\n", transparentMaterial.error().message.c_str());
			return 1;
		}
		eos::render::MaterialDesc opaqueDesc;
		opaqueDesc.definition = "lit_pbcel";
		opaqueDesc.baseColor = {0.2f, 0.6f, 0.9f, 1.0f};
		auto opaqueMaterial = renderer.addMaterial(opaqueDesc);
		if (!opaqueMaterial) {
			std::fprintf(stderr, "opaque material setup failed: %s\n", opaqueMaterial.error().message.c_str());
			return 1;
		}
		eos::world::Scene blendScene;
		blendScene.camera = scene.camera;
		blendScene.lights = scene.lights;
		const auto addBlendEntity = [&](float x, eos::render::MaterialHandle material) {
			const eos::world::Entity entity = blendScene.create();
			blendScene.transforms().setLocal(entity, eos::math::translationMatrix({x, 0.0f, 0.0f}));
			blendScene.renderables().add(
				entity, {.mesh = *staticMesh, .material = material, .edgeGroup = *depthEdgeGroup});
		};
		addBlendEntity(-0.6f, *opaqueMaterial);
		addBlendEntity(0.6f, *transparentMaterial);
		if (auto result = renderer.prepare(blendScene, kColorFormat); !result) {
			std::fprintf(stderr, "blend prepass scene prepare failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!waitUntilReady(context, renderer)) {
			std::fprintf(stderr, "blend prepass scene did not become ready\n");
			return 1;
		}
		if (auto result = renderer.render(blendScene, renderView, view, kColorFormat, kWidth, kHeight); !result) {
			std::fprintf(stderr, "blend prepass scene render failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (renderer.stats().prepassInstances != 1 || renderer.stats().forwardInstances != 2) {
			std::fprintf(
				stderr,
				"transparent prepass eligibility was wrong: prepass=%u forward=%u\n",
				renderer.stats().prepassInstances,
				renderer.stats().forwardInstances);
			return 1;
		}
	}

	// A morph target translates the quad in object space. Weight 1 moves it
	// right; weight 0 leaves it at the origin.
	{
		auto morphMesh = makeMorphQuad(renderer, quad);
		if (!morphMesh) {
			std::fprintf(stderr, "morph mesh failed: %s\n", morphMesh.error().message.c_str());
			return 1;
		}
		const std::array<float, 1> weights = {1.0f};
		eos::world::Scene morphScene;
		morphScene.camera = scene.camera;
		morphScene.lights = scene.lights;
		const eos::world::Entity entity = morphScene.create();
		morphScene.renderables().add(entity, {.mesh = *morphMesh, .material = materialValue, .morphWeights = weights});
		if (auto result = renderer.prepare(morphScene, kColorFormat); !result) {
			std::fprintf(stderr, "morph scene prepare failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!waitUntilReady(context, renderer)) {
			std::fprintf(stderr, "morph scene did not become ready\n");
			return 1;
		}
		if (auto result = renderer.render(morphScene, renderView, view, kColorFormat, kWidth, kHeight); !result) {
			std::fprintf(stderr, "morph scene render failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!capture(context, target, png) || !decode(png, pixels)) {
			std::fprintf(stderr, "morph scene readback failed\n");
			return 1;
		}
		const Pixel origin = sample(pixels, kWidth, kHeight, 56, 128);
		const Pixel shifted = sample(pixels, kWidth, kHeight, 220, 128);
		if (origin.r > 100 || shifted.b < 150) {
			std::fprintf(
				stderr,
				"morph weight was not applied: origin=(%u,%u,%u) shifted=(%u,%u,%u)\n",
				origin.r,
				origin.g,
				origin.b,
				shifted.r,
				shifted.g,
				shifted.b);
			return 1;
		}
	}

	// Per-character key-light overrides reach the lit shading model through
	// the vertex varyings; the quad is white under a red character light.
	{
		eos::render::MaterialDesc litDescription;
		litDescription.definition = "lit_pbcel";
		litDescription.baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
		auto litMaterial = renderer.addMaterial(litDescription);
		if (!litMaterial) {
			std::fprintf(stderr, "lit material setup failed: %s\n", litMaterial.error().message.c_str());
			return 1;
		}
		auto character = renderer.createCharacter();
		if (!character) {
			std::fprintf(stderr, "character allocation failed: %s\n", character.error().message.c_str());
			return 1;
		}
		eos::render::CharacterDesc characterDesc;
		characterDesc.overrideKeyLight = true;
		characterDesc.lightDirection = {0.0f, 0.0f, 1.0f};
		characterDesc.lightColor = {1.0f, 0.0f, 0.0f};
		characterDesc.illuminance = 100000.0f;
		characterDesc.keyLightNormalization = 1.0f;
		if (auto result = renderer.configureCharacter(*character, characterDesc); !result) {
			std::fprintf(stderr, "character configure failed: %s\n", result.error().message.c_str());
			return 1;
		}
		eos::world::Scene characterScene;
		characterScene.camera = scene.camera;
		characterScene.lights = scene.lights;
		const eos::world::Entity entity = characterScene.create();
		characterScene.renderables().add(
			entity, {.mesh = *staticMesh, .material = *litMaterial, .character = *character});
		if (auto result = renderer.prepare(characterScene, kColorFormat); !result) {
			std::fprintf(stderr, "character scene prepare failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!waitUntilReady(context, renderer)) {
			std::fprintf(stderr, "character scene did not become ready\n");
			return 1;
		}
		if (auto result = renderer.render(characterScene, renderView, view, kColorFormat, kWidth, kHeight); !result) {
			std::fprintf(stderr, "character scene render failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!capture(context, target, png) || !decode(png, pixels)) {
			std::fprintf(stderr, "character scene readback failed\n");
			return 1;
		}
		const Pixel lit = sample(pixels, kWidth, kHeight, 128, 128);
		if (lit.r < 150 || lit.g > 100 || lit.b > 100) {
			std::fprintf(stderr, "character light override was not applied: (%u,%u,%u)\n", lit.r, lit.g, lit.b);
			return 1;
		}
	}

	// A joint palette rotates the skinned quad in scene space. The skinned
	// renderable's own transform is ignored, matching glTF, so the forward,
	// prepass and shadow variants all see the same deformed geometry.
	{
		auto skin = renderer.createSkin();
		if (!skin) {
			std::fprintf(stderr, "skin allocation failed: %s\n", skin.error().message.c_str());
			return 1;
		}
		const std::array<eos::math::Mat4f, 1> palette = {
			eos::math::rotationMatrix(eos::math::fromAxisAngle({0.0f, 0.0f, 1.0f}, eos::math::radians(90.0f)))};
		if (auto result = renderer.setSkinPalette(*skin, palette); !result) {
			std::fprintf(stderr, "skin palette setup failed: %s\n", result.error().message.c_str());
			return 1;
		}
		eos::world::Scene skinScene;
		skinScene.camera = scene.camera;
		skinScene.lights = scene.lights;
		const eos::world::Entity entity = skinScene.create();
		skinScene.renderables().add(entity, {.mesh = *skinnedMesh, .material = materialValue, .skin = *skin});
		if (auto result = renderer.prepare(skinScene, kColorFormat); !result) {
			std::fprintf(stderr, "skin scene prepare failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!waitUntilReady(context, renderer)) {
			std::fprintf(stderr, "skin scene did not become ready\n");
			return 1;
		}
		if (auto result = renderer.render(skinScene, renderView, view, kColorFormat, kWidth, kHeight); !result) {
			std::fprintf(stderr, "skin scene render failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!capture(context, target, png) || !decode(png, pixels)) {
			std::fprintf(stderr, "skin scene readback failed\n");
			return 1;
		}
		const Pixel centre = sample(pixels, kWidth, kHeight, 128, 128);
		const Pixel side = sample(pixels, kWidth, kHeight, 200, 128);
		if (centre.b < 150 || side.b > 100 || side.r > 100) {
			std::fprintf(
				stderr,
				"joint palette was not applied: centre=(%u,%u,%u) side=(%u,%u,%u)\n",
				centre.r,
				centre.g,
				centre.b,
				side.r,
				side.g,
				side.b);
			return 1;
		}
	}

	// One mesh with both morph and skin: morph +X then joint-1 rotation +90
	// puts the quad above the origin. Reversing the order would put it to the
	// right instead.
	{
		auto deformMesh = makeSkinnedQuad(renderer, quad, 1, true);
		if (!deformMesh) {
			std::fprintf(stderr, "deform mesh failed: %s\n", deformMesh.error().message.c_str());
			return 1;
		}
		auto deformSkin = renderer.createSkin();
		if (!deformSkin) {
			std::fprintf(stderr, "deform skin failed\n");
			return 1;
		}
		const std::array<eos::math::Mat4f, 2> deformPalette = {
			eos::math::Mat4f::identity(),
			eos::math::rotationMatrix(eos::math::fromAxisAngle({0.0f, 0.0f, 1.0f}, eos::math::radians(90.0f)))};
		if (auto result = renderer.setSkinPalette(*deformSkin, deformPalette); !result) {
			std::fprintf(stderr, "deform palette failed: %s\n", result.error().message.c_str());
			return 1;
		}
		const std::array<float, 1> weights = {1.0f};
		eos::world::Scene deformScene;
		deformScene.camera = scene.camera;
		deformScene.lights = scene.lights;
		const eos::world::Entity entity = deformScene.create();
		deformScene.renderables().add(
			entity, {.mesh = *deformMesh, .material = materialValue, .skin = *deformSkin, .morphWeights = weights});
		if (auto result = renderer.prepare(deformScene, kColorFormat); !result) {
			std::fprintf(stderr, "deform scene prepare failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!waitUntilReady(context, renderer)) {
			std::fprintf(stderr, "deform scene did not become ready\n");
			return 1;
		}
		if (auto result = renderer.render(deformScene, renderView, view, kColorFormat, kWidth, kHeight); !result) {
			std::fprintf(stderr, "deform scene render failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!capture(context, target, png) || !decode(png, pixels)) {
			std::fprintf(stderr, "deform scene readback failed\n");
			return 1;
		}
		const Pixel above = sample(pixels, kWidth, kHeight, 128, 64);
		const Pixel side = sample(pixels, kWidth, kHeight, 200, 128);
		if (above.b < 150 || side.b > 100) {
			std::fprintf(
				stderr,
				"morph/skin order mismatch: above=(%u,%u,%u) side=(%u,%u,%u)\n",
				above.r,
				above.g,
				above.b,
				side.r,
				side.g,
				side.b);
			return 1;
		}
	}

	// Missing, stale and too-short palettes must fall back to the bind pose
	// without reading another character's matrices.
	{
		auto jointOneMesh = makeSkinnedQuad(renderer, quad, 1);
		if (!jointOneMesh) {
			std::fprintf(stderr, "joint-one mesh failed: %s\n", jointOneMesh.error().message.c_str());
			return 1;
		}
		auto liveSkin = renderer.createSkin();
		auto destroyedSkin = renderer.createSkin();
		auto shortSkin = renderer.createSkin();
		if (!liveSkin || !destroyedSkin || !shortSkin) {
			std::fprintf(stderr, "palette allocation failed\n");
			return 1;
		}
		const std::array<eos::math::Mat4f, 2> livePalette = {
			eos::math::translationMatrix({-0.7f, 0.0f, 0.0f}), eos::math::translationMatrix({-0.7f, 0.0f, 0.0f})};
		const std::array<eos::math::Mat4f, 1> shortPalette = {eos::math::translationMatrix({0.7f, 0.0f, 0.0f})};
		if (auto result = renderer.setSkinPalette(*liveSkin, livePalette); !result) {
			std::fprintf(stderr, "live palette failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (auto result = renderer.setSkinPalette(*shortSkin, shortPalette); !result) {
			std::fprintf(stderr, "short palette failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (auto result = renderer.destroySkin(*destroyedSkin); !result) {
			std::fprintf(stderr, "skin destroy failed: %s\n", result.error().message.c_str());
			return 1;
		}
		eos::world::Scene paletteScene;
		paletteScene.camera = scene.camera;
		paletteScene.lights = scene.lights;
		const auto addPaletteQuad = [&](eos::render::MeshHandle mesh, eos::world::SkinHandle skin) {
			const eos::world::Entity entity = paletteScene.create();
			paletteScene.renderables().add(entity, {.mesh = mesh, .material = materialValue, .skin = skin});
		};
		addPaletteQuad(*skinnedMesh, *liveSkin);
		addPaletteQuad(*jointOneMesh, *destroyedSkin);
		addPaletteQuad(*jointOneMesh, *shortSkin);
		if (auto result = renderer.prepare(paletteScene, kColorFormat); !result) {
			std::fprintf(stderr, "palette scene prepare failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!waitUntilReady(context, renderer)) {
			std::fprintf(stderr, "palette scene did not become ready\n");
			return 1;
		}
		if (auto result = renderer.render(paletteScene, renderView, view, kColorFormat, kWidth, kHeight); !result) {
			std::fprintf(stderr, "palette scene render failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!capture(context, target, png) || !decode(png, pixels)) {
			std::fprintf(stderr, "palette scene readback failed\n");
			return 1;
		}
		const Pixel shifted = sample(pixels, kWidth, kHeight, 56, 128);
		const Pixel fallback = sample(pixels, kWidth, kHeight, 128, 128);
		if (shifted.b < 150 || fallback.b < 150) {
			std::fprintf(
				stderr,
				"skin fallback read the wrong palette: shifted=(%u,%u,%u) fallback=(%u,%u,%u)\n",
				shifted.r,
				shifted.g,
				shifted.b,
				fallback.r,
				fallback.g,
				fallback.b);
			return 1;
		}
	}

	// More than 64 groups exercise the growable storage table rather than a
	// fixed uniform array. Only the last group is used by the two quads.
	std::vector<eos::render::EdgeGroupHandle> edgeGroups;
	for (uint32_t index = 0; index < 80; ++index) {
		auto group = renderer.createEdgeGroup();
		if (!group) {
			std::fprintf(stderr, "edge group %u allocation failed: %s\n", index, group.error().message.c_str());
			return 1;
		}
		edgeGroups.push_back(*group);
	}
	if (auto result = renderer.configureEdgeGroup(
			edgeGroups.back(), {.color = {0.95f, 0.20f, 0.12f, 1.0f}, .width = 0.0078125f, .threshold = 0.015f});
		!result) {
		std::fprintf(stderr, "edge group configuration failed: %s\n", result.error().message.c_str());
		return 1;
	}
	eos::world::Scene edgeScene;
	edgeScene.camera = scene.camera;
	edgeScene.lights = scene.lights;
	const auto addEdgeQuad = [&](eos::render::MeshHandle mesh, float x) {
		const eos::world::Entity entity = edgeScene.create();
		edgeScene.transforms().setLocal(entity, eos::math::translationMatrix({x, 0.0f, 0.0f}));
		edgeScene.renderables().add(entity, {.mesh = mesh, .material = materialValue, .edgeGroup = edgeGroups.back()});
	};
	addEdgeQuad(*staticMesh, -0.7f);
	addEdgeQuad(*skinnedMesh, 0.7f);
	if (auto result = renderer.prepare(edgeScene, kColorFormat); !result) {
		std::fprintf(stderr, "edge scene prepare failed: %s\n", result.error().message.c_str());
		return 1;
	}
	if (!waitUntilReady(context, renderer)) {
		std::fprintf(stderr, "edge scene did not become ready\n");
		return 1;
	}
	if (auto result = renderer.render(edgeScene, renderView, view, kColorFormat, kWidth, kHeight); !result) {
		std::fprintf(stderr, "edge scene render failed: %s\n", result.error().message.c_str());
		return 1;
	}
	if (renderer.stats().prepassInstances != 2 || renderer.stats().passes != 5) {
		std::fprintf(
			stderr,
			"edge scene wiring was wrong: passes=%u prepass=%u\n",
			renderer.stats().passes,
			renderer.stats().prepassInstances);
		return 1;
	}

	// Bloom is opt-in and composites after screen-space edges and before the
	// output transform. Compare the same scene with bloom off and on so the
	// effect cannot be satisfied by an unrelated pass.
	{
		eos::render::View plainView = renderView;
		if (auto result = renderer.prepare(scene, kColorFormat); !result) {
			std::fprintf(stderr, "bloom base prepare failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!waitUntilReady(context, renderer)) {
			std::fprintf(stderr, "bloom base scene did not become ready\n");
			return 1;
		}
		if (auto result = renderer.render(scene, plainView, view, kColorFormat, kWidth, kHeight); !result) {
			std::fprintf(stderr, "bloom base render failed: %s\n", result.error().message.c_str());
			return 1;
		}
		const uint32_t plainPasses = renderer.stats().passes;
		std::vector<uint8_t> plainPixels;
		if (!capture(context, target, png) || !decode(png, plainPixels)) {
			std::fprintf(stderr, "bloom base readback failed\n");
			return 1;
		}
		eos::render::View bloomView = renderView;
		bloomView.bloom.enabled = true;
		bloomView.bloom.threshold = 0.0f;
		bloomView.bloom.knee = 0.0f;
		bloomView.bloom.intensity = 1.0f;
		if (!waitUntilReady(context, renderer, &bloomView)) {
			std::fprintf(stderr, "bloom pipelines did not become ready\n");
			return 1;
		}
		if (auto result = renderer.render(scene, bloomView, view, kColorFormat, kWidth, kHeight); !result) {
			std::fprintf(stderr, "bloom render failed: %s\n", result.error().message.c_str());
			return 1;
		}
		const uint32_t expectedBloomPasses = plainPasses + 2u * eos::render::bloomLevelCount(kWidth, kHeight);
		if (renderer.stats().passes != expectedBloomPasses) {
			std::fprintf(
				stderr,
				"bloom pass count mismatch: actual=%u expected=%u\n",
				renderer.stats().passes,
				expectedBloomPasses);
			return 1;
		}
		std::vector<uint8_t> bloomPixels;
		if (!capture(context, target, png) || !decode(png, bloomPixels)) {
			std::fprintf(stderr, "bloom readback failed\n");
			return 1;
		}
		size_t changed = 0;
		for (size_t index = 0; index < plainPixels.size(); index += 4) {
			if (plainPixels[index] != bloomPixels[index] || plainPixels[index + 1] != bloomPixels[index + 1] ||
				plainPixels[index + 2] != bloomPixels[index + 2]) {
				++changed;
			}
		}
		if (changed < 64) {
			std::fprintf(stderr, "bloom had no visible effect (%zu pixels changed)\n", changed);
			return 1;
		}

		// With edges and bloom both active the chain still runs in order and
		// emits no validation errors.
		if (auto result = renderer.prepare(edgeScene, kColorFormat); !result) {
			std::fprintf(stderr, "edge+bloom prepare failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!waitUntilReady(context, renderer, &bloomView)) {
			std::fprintf(stderr, "edge+bloom scene did not become ready\n");
			return 1;
		}
		if (auto result = renderer.render(edgeScene, bloomView, view, kColorFormat, kWidth, kHeight); !result) {
			std::fprintf(stderr, "edge+bloom render failed: %s\n", result.error().message.c_str());
			return 1;
		}
		const uint32_t expectedCombinedPasses = 5u + 2u * eos::render::bloomLevelCount(kWidth, kHeight);
		if (renderer.stats().passes != expectedCombinedPasses || renderer.stats().prepassInstances != 2) {
			std::fprintf(
				stderr,
				"edge+bloom order wiring was wrong: passes=%u prepass=%u\n",
				renderer.stats().passes,
				renderer.stats().prepassInstances);
			return 1;
		}
	}

	// VRM asset upload and instantiation maps humanoid bones, exposes head
	// axes, assigns one edge group per character only when edges are enabled,
	// and applies skinned+morph animation clips through InstancePose.
	{
		auto asset = eos::assets::loadGltf(std::string(EOS_FIXTURE_DIR) + "/VrmDeform.vrm");
		if (!asset) {
			std::fprintf(stderr, "VRM fixture load failed: %s\n", asset.error().message.c_str());
			return 1;
		}
		auto uploaded = eos::asset_runtime::upload(renderer, *asset);
		if (!uploaded) {
			std::fprintf(stderr, "VRM fixture upload failed: %s\n", uploaded.error().message.c_str());
			return 1;
		}
		std::shared_ptr<eos::asset_runtime::AssetResources> resources =
			std::make_shared<eos::asset_runtime::AssetResources>(std::move(*uploaded));
		eos::world::Scene plainScene;
		eos::asset_runtime::InstanceOptions noEdges;
		auto plain = eos::asset_runtime::instantiate(plainScene, resources, noEdges);
		if (!plain) {
			std::fprintf(stderr, "VRM fixture instantiate failed: %s\n", plain.error().message.c_str());
			return 1;
		}
		if (!resources->vrm() || plain->edgeGroup) {
			std::fprintf(stderr, "VRM fixture flags were wrong\n");
			return 1;
		}
		const eos::world::Entity headBone = plain->humanoidBone("head");
		if (!headBone || plain->humanoidBone("hips") != plain->nodeEntities[1]) {
			std::fprintf(stderr, "VRM humanoid role mapping failed\n");
			return 1;
		}
		const eos::math::Vec3f headForwardVec = plain->headForward(plainScene);
		const eos::math::Vec3f headRightVec = plain->headRight(plainScene);
		if (headForwardVec.z < 0.99f || headRightVec.x > -0.99f ||
			std::abs(eos::math::dot(headForwardVec, headRightVec)) > 0.01f) {
			std::fprintf(stderr, "VRM head axes were wrong\n");
			return 1;
		}
		plainScene.renderables().forEach([&](eos::world::Entity, const eos::world::Renderable& renderable) {
			if (renderable.edgeGroup) {
				std::fprintf(stderr, "edges disabled still assigned a group\n");
			}
		});
		if (auto applied = plain->applyAnimation(plainScene, 0, 0.5f); !applied) {
			std::fprintf(stderr, "VRM animation apply failed: %s\n", applied.error().message.c_str());
			return 1;
		}
		bool sawMorphAnimation = false;
		plainScene.renderables().forEach([&](eos::world::Entity, const eos::world::Renderable& renderable) {
			if (!renderable.morphWeights.empty()) {
				sawMorphAnimation = true;
				if (renderable.morphWeights[0] < 0.45f || renderable.morphWeights[0] > 0.55f) {
					std::fprintf(stderr, "VRM morph weight animation was wrong\n");
				}
			}
		});
		if (!sawMorphAnimation) {
			std::fprintf(stderr, "VRM morph animation never reached the renderable\n");
			return 1;
		}
		// Expression material binds clone the source material per instance,
		// update the instance renderables and restore the base parameter when
		// the expression weight returns to zero.
		if (resources->materials().empty()) {
			std::fprintf(stderr, "VRM fixture has no material for expression binds\n");
			return 1;
		}
		const eos::world::MaterialHandle sourceMaterial = resources->materials()[0];
		auto baseColor = renderer.getMaterialParameter(sourceMaterial, "baseColor");
		if (!baseColor) {
			std::fprintf(stderr, "VRM base colour query failed: %s\n", baseColor.error().message.c_str());
			return 1;
		}
		const auto* baseVec = std::get_if<eos::math::Vec4f>(&*baseColor);
		if (baseVec == nullptr) {
			std::fprintf(stderr, "VRM base colour is not a vec4\n");
			return 1;
		}
		eos::world::ExpressionDefinition tint;
		tint.name = "materialTint";
		tint.preset = false;
		tint.materialColorBinds.push_back({0, "baseColor", {0.2f, 0.4f, 0.6f, 1.0f}, 1.0f});
		const std::array<eos::world::ExpressionDefinition, 1> tintDefinitions = {tint};
		plain->pose.setExpressions(tintDefinitions);
		plain->pose.setExpressionWeight("materialTint", 1.0f);
		if (auto applied = plain->applyPose(plainScene); !applied) {
			std::fprintf(stderr, "VRM expression pose apply failed: %s\n", applied.error().message.c_str());
			return 1;
		}
		if (plain->ownedMaterials.size() != 1u) {
			std::fprintf(stderr, "expression material bind did not create one per-instance clone\n");
			return 1;
		}
		const eos::world::MaterialHandle cloneMaterial = plain->ownedMaterials.front();
		bool cloneAssigned = false;
		plainScene.renderables().forEach([&](eos::world::Entity, const eos::world::Renderable& renderable) {
			cloneAssigned = cloneAssigned || renderable.material == cloneMaterial;
		});
		if (!cloneAssigned) {
			std::fprintf(stderr, "expression material clone was not assigned to instance renderables\n");
			return 1;
		}
		auto tinted = renderer.getMaterialParameter(cloneMaterial, "baseColor");
		if (!tinted) {
			std::fprintf(stderr, "expression material query failed: %s\n", tinted.error().message.c_str());
			return 1;
		}
		const auto* tintedVec = std::get_if<eos::math::Vec4f>(&*tinted);
		if (tintedVec == nullptr || std::abs(tintedVec->x - 0.2f) > 0.01f || std::abs(tintedVec->y - 0.4f) > 0.01f ||
			std::abs(tintedVec->z - 0.6f) > 0.01f) {
			std::fprintf(stderr, "expression material colour bind did not update the clone\n");
			return 1;
		}
		plain->pose.setExpressionWeight("materialTint", 0.0f);
		if (auto applied = plain->applyPose(plainScene); !applied) {
			std::fprintf(stderr, "VRM expression reset apply failed: %s\n", applied.error().message.c_str());
			return 1;
		}
		auto restored = renderer.getMaterialParameter(cloneMaterial, "baseColor");
		if (!restored) {
			std::fprintf(stderr, "expression material restore query failed: %s\n", restored.error().message.c_str());
			return 1;
		}
		const auto* restoredVec = std::get_if<eos::math::Vec4f>(&*restored);
		if (restoredVec == nullptr || std::abs(restoredVec->x - baseVec->x) > 0.001f ||
			std::abs(restoredVec->y - baseVec->y) > 0.001f || std::abs(restoredVec->z - baseVec->z) > 0.001f) {
			std::fprintf(stderr, "expression material bind did not restore the base colour\n");
			return 1;
		}

		eos::asset_runtime::InstanceOptions withEdges;
		withEdges.edges = true;
		eos::world::Scene vrmEdgeScene;
		auto edged = eos::asset_runtime::instantiate(vrmEdgeScene, resources, withEdges);
		if (!edged || !edged->edgeGroup) {
			std::fprintf(stderr, "VRM edge group was not allocated when enabled\n");
			return 1;
		}
		bool assigned = true;
		vrmEdgeScene.renderables().forEach([&](eos::world::Entity, const eos::world::Renderable& renderable) {
			assigned = assigned && (renderable.edgeGroup == edged->edgeGroup);
		});
		if (!assigned) {
			std::fprintf(stderr, "VRM primitives did not share one character edge group\n");
			return 1;
		}
		eos::asset_runtime::destroyInstance(plainScene, renderer, *plain);
		eos::asset_runtime::destroyInstance(vrmEdgeScene, renderer, *edged);
		resources.reset();

		// Rest head rotations are captured and cancelled: a rotated rest head
		// still reports the canonical +Z/-X axes, then follows a pose delta.
		{
			eos::assets::GltfAsset rotatedAsset = *asset;
			const eos::math::Mat4f restHead = rotatedAsset.nodeHierarchy[2].local;
			rotatedAsset.nodeHierarchy[2].local =
				restHead * eos::math::rotationMatrix(eos::math::fromEuler(0.7f, 0.2f, 0.1f));
			auto rotatedUploaded = eos::asset_runtime::upload(renderer, rotatedAsset);
			if (!rotatedUploaded) {
				std::fprintf(stderr, "rotated-head VRM upload failed: %s\n", rotatedUploaded.error().message.c_str());
				return 1;
			}
			auto rotatedResources = std::make_shared<eos::asset_runtime::AssetResources>(std::move(*rotatedUploaded));
			eos::world::Scene rotatedScene;
			auto rotated = eos::asset_runtime::instantiate(rotatedScene, rotatedResources, noEdges);
			if (!rotated) {
				std::fprintf(stderr, "rotated-head VRM instantiate failed: %s\n", rotated.error().message.c_str());
				return 1;
			}
			const eos::math::Vec3f restForward = rotated->headForward(rotatedScene);
			const eos::math::Vec3f restRight = rotated->headRight(rotatedScene);
			if (restForward.z < 0.99f || restRight.x > -0.99f) {
				std::fprintf(stderr, "rotated rest head did not cancel in head axes\n");
				return 1;
			}
			const eos::world::Entity rotatedHead = rotated->humanoidBone("head");
			const eos::math::Mat4f restLocal = rotatedAsset.nodeHierarchy[2].local;
			const eos::math::Mat4f posedLocal =
				restLocal * eos::math::rotationMatrix(eos::math::fromAxisAngle({0.0f, 1.0f, 0.0f}, 1.57079632679f));
			rotatedScene.transforms().setLocal(rotatedHead, posedLocal);
			rotatedScene.transforms().update();
			const eos::math::Vec3f posedForward = rotated->headForward(rotatedScene);
			const eos::math::Vec3f expected = eos::math::normalize(
				eos::math::transformVector(posedLocal * eos::math::inverse(restLocal), {0.0f, 0.0f, 1.0f}));
			if (eos::math::dot(posedForward, expected) < 0.999f) {
				std::fprintf(
					stderr,
					"posed head forward axis was wrong: (%f,%f,%f) expected (%f,%f,%f)\n",
					posedForward.x,
					posedForward.y,
					posedForward.z,
					expected.x,
					expected.y,
					expected.z);
				return 1;
			}
			eos::asset_runtime::destroyInstance(rotatedScene, renderer, *rotated);
		}

		// A primitive without a material lazily creates the default material
		// instead of being dropped when the asset also has material entries.
		{
			eos::assets::GltfAsset materialless = *asset;
			for (eos::assets::RenderNode& node : materialless.nodes)
				node.material = UINT32_MAX;
			auto uploadedMaterialless = eos::asset_runtime::upload(renderer, materialless);
			if (!uploadedMaterialless) {
				std::fprintf(
					stderr, "material-less VRM upload failed: %s\n", uploadedMaterialless.error().message.c_str());
				return 1;
			}
			auto materiallessResources =
				std::make_shared<eos::asset_runtime::AssetResources>(std::move(*uploadedMaterialless));
			eos::world::Scene fallbackScene;
			auto fallback = eos::asset_runtime::instantiate(fallbackScene, materiallessResources, noEdges);
			if (!fallback || fallbackScene.renderables().size() != 1u) {
				std::fprintf(stderr, "material-less primitive was not instantiated with the default material\n");
				return 1;
			}
			eos::asset_runtime::destroyInstance(fallbackScene, renderer, *fallback);
		}
	}
	// A clip-less VRM must still bind InstancePose at instantiate, so
	// expressions apply without ever playing a glTF animation clip. Also checks
	// texture-transform scale weighting, pair blending and discrete texCoord.
	{
		auto asset = eos::assets::loadGltf(std::string(EOS_FIXTURE_DIR) + "/VrmClipLess.vrm");
		if (!asset) {
			std::fprintf(stderr, "clip-less VRM fixture load failed: %s\n", asset.error().message.c_str());
			return 1;
		}
		if (!asset->animations.empty()) {
			std::fprintf(stderr, "clip-less VRM fixture unexpectedly has animation clips\n");
			return 1;
		}
		auto uploaded = eos::asset_runtime::upload(renderer, *asset);
		if (!uploaded) {
			std::fprintf(stderr, "clip-less VRM upload failed: %s\n", uploaded.error().message.c_str());
			return 1;
		}
		std::shared_ptr<eos::asset_runtime::AssetResources> resources =
			std::make_shared<eos::asset_runtime::AssetResources>(std::move(*uploaded));
		eos::world::Scene clipLessScene;
		eos::asset_runtime::InstanceOptions options;
		auto clipLessInstance = eos::asset_runtime::instantiate(clipLessScene, resources, options);
		if (!clipLessInstance || !clipLessInstance->pose.bound()) {
			std::fprintf(stderr, "clip-less VRM instance pose was not bound at instantiate\n");
			return 1;
		}
		const eos::world::MaterialHandle sourceMaterial = resources->materials()[0];
		auto baseColor = renderer.getMaterialParameter(sourceMaterial, "baseColor");
		auto baseUv = renderer.getMaterialParameter(sourceMaterial, "albedoUv");
		auto baseRotation = renderer.getMaterialParameter(sourceMaterial, "albedoUvRotSet");
		if (!baseColor || !baseUv || !baseRotation) {
			std::fprintf(stderr, "clip-less VRM base parameter query failed\n");
			return 1;
		}
		const auto* baseColorValue = std::get_if<eos::math::Vec4f>(&*baseColor);
		const auto* baseUvValue = std::get_if<eos::math::Vec4f>(&*baseUv);
		const auto* baseRotationValue = std::get_if<eos::math::Vec4f>(&*baseRotation);
		if (baseColorValue == nullptr || baseUvValue == nullptr || baseRotationValue == nullptr) {
			std::fprintf(stderr, "clip-less VRM base parameter types were wrong\n");
			return 1;
		}

		eos::world::ExpressionDefinition clipLess;
		clipLess.name = "clipLess";
		clipLess.morphBinds.push_back({0, 0, 1.0f});
		clipLess.materialColorBinds.push_back({0, "baseColor", {0.2f, 0.4f, 0.6f, 1.0f}, 1.0f});
		const std::array<eos::world::ExpressionDefinition, 1> clipLessDefinitions = {clipLess};
		clipLessInstance->pose.setExpressions(clipLessDefinitions);
		clipLessInstance->pose.setExpressionWeight("clipLess", 1.0f);
		if (auto applied = clipLessInstance->applyPose(clipLessScene); !applied) {
			std::fprintf(stderr, "clip-less expression apply failed: %s\n", applied.error().message.c_str());
			return 1;
		}
		bool sawMorph = false;
		bool sawClone = false;
		clipLessScene.renderables().forEach([&](eos::world::Entity, const eos::world::Renderable& renderable) {
			if (!renderable.morphWeights.empty() && std::abs(renderable.morphWeights[0] - 1.0f) < 0.001f)
				sawMorph = true;
			sawClone = sawClone || (!clipLessInstance->ownedMaterials.empty() &&
									renderable.material == clipLessInstance->ownedMaterials.front());
		});
		if (!sawMorph || !sawClone || clipLessInstance->ownedMaterials.size() != 1u) {
			std::fprintf(
				stderr,
				"clip-less expressions did not apply morph/clone: morph=%d clone=%d owned=%zu\n",
				sawMorph ? 1 : 0,
				sawClone ? 1 : 0,
				clipLessInstance->ownedMaterials.size());
			return 1;
		}
		const eos::world::MaterialHandle cloneMaterial = clipLessInstance->ownedMaterials.front();
		auto tinted = renderer.getMaterialParameter(cloneMaterial, "baseColor");
		if (!tinted) {
			std::fprintf(stderr, "clip-less clone colour query failed\n");
			return 1;
		}
		const auto* tintedValue = std::get_if<eos::math::Vec4f>(&*tinted);
		if (tintedValue == nullptr || std::abs(tintedValue->x - 0.2f) > 0.01f ||
			std::abs(tintedValue->y - 0.4f) > 0.01f || std::abs(tintedValue->z - 0.6f) > 0.01f) {
			std::fprintf(stderr, "clip-less expression colour bind did not reach the clone\n");
			return 1;
		}
		const uint32_t writesBefore = renderer.stats().bufferWrites;
		if (auto applied = clipLessInstance->applyPose(clipLessScene); !applied) {
			std::fprintf(stderr, "clip-less repeat apply failed: %s\n", applied.error().message.c_str());
			return 1;
		}
		if (renderer.stats().bufferWrites != writesBefore) {
			std::fprintf(stderr, "unchanged expression bind still uploaded material writes\n");
			return 1;
		}
		clipLessInstance->pose.setExpressionWeight("clipLess", 0.0f);
		if (auto applied = clipLessInstance->applyPose(clipLessScene); !applied) {
			std::fprintf(stderr, "clip-less expression reset failed: %s\n", applied.error().message.c_str());
			return 1;
		}
		bool restoredMorph = true;
		clipLessScene.renderables().forEach([&](eos::world::Entity, const eos::world::Renderable& renderable) {
			if (!renderable.morphWeights.empty() && std::abs(renderable.morphWeights[0]) > 0.001f)
				restoredMorph = false;
		});
		auto restored = renderer.getMaterialParameter(cloneMaterial, "baseColor");
		const auto* restoredValue = restored ? std::get_if<eos::math::Vec4f>(&*restored) : nullptr;
		if (!restoredMorph || restoredValue == nullptr || std::abs(restoredValue->x - baseColorValue->x) > 0.001f ||
			std::abs(restoredValue->y - baseColorValue->y) > 0.001f ||
			std::abs(restoredValue->z - baseColorValue->z) > 0.001f) {
			std::fprintf(stderr, "clip-less expression reset did not restore morph/colour\n");
			return 1;
		}

		// Scale (2,2) with total weight 0.5 through Instance: base 1 -> 1.5.
		eos::world::ExpressionDefinition uvHalf;
		uvHalf.name = "uvHalf";
		uvHalf.textureTransformBinds.push_back(
			{0, "albedoUv", "albedoUvRotSet", {0.25f, 0.0f}, {2.0f, 2.0f}, 0.5f, 2.0f, 1.0f});
		const std::array<eos::world::ExpressionDefinition, 1> uvHalfDefinitions = {uvHalf};
		clipLessInstance->pose.setExpressions(uvHalfDefinitions);
		clipLessInstance->pose.setExpressionWeight("uvHalf", 0.5f);
		if (auto applied = clipLessInstance->applyPose(clipLessScene); !applied) {
			std::fprintf(stderr, "clip-less texture transform apply failed: %s\n", applied.error().message.c_str());
			return 1;
		}
		auto uvHalfValue = renderer.getMaterialParameter(cloneMaterial, "albedoUv");
		auto rotHalfValue = renderer.getMaterialParameter(cloneMaterial, "albedoUvRotSet");
		if (!uvHalfValue || !rotHalfValue) {
			std::fprintf(stderr, "clip-less texture transform query failed\n");
			return 1;
		}
		const auto* uvHalfVec = std::get_if<eos::math::Vec4f>(&*uvHalfValue);
		const auto* rotHalfVec = std::get_if<eos::math::Vec4f>(&*rotHalfValue);
		if (uvHalfVec == nullptr || rotHalfVec == nullptr) {
			std::fprintf(stderr, "clip-less texture transform parameter types were wrong\n");
			return 1;
		}
		const float expectedScale = baseUvValue->z + (2.0f - baseUvValue->z) * 0.5f;
		const float expectedOffset = baseUvValue->x + (0.25f - baseUvValue->x) * 0.5f;
		const float expectedRotation = baseRotationValue->x + (0.5f - baseRotationValue->x) * 0.5f;
		if (std::abs(uvHalfVec->x - expectedOffset) > 0.001f || std::abs(uvHalfVec->z - expectedScale) > 0.001f ||
			std::abs(uvHalfVec->w - expectedScale) > 0.001f || std::abs(rotHalfVec->x - expectedRotation) > 0.001f ||
			std::abs(rotHalfVec->y - 2.0f) > 0.001f) {
			std::fprintf(
				stderr,
				"texture transform weighting/step mismatch: offset=%.3f scale=%.3f rotation=%.3f texCoord=%.3f\n",
				uvHalfVec->x,
				uvHalfVec->z,
				rotHalfVec->x,
				rotHalfVec->y);
			return 1;
		}

		// Two binds on one material with sum(w) <= 1: base + sum((target - base) * w).
		eos::world::ExpressionDefinition uvPair;
		uvPair.name = "uvPair";
		uvPair.textureTransformBinds.push_back(
			{0, "albedoUv", "albedoUvRotSet", {0.2f, 0.0f}, {2.0f, 2.0f}, 0.0f, 0.0f, 0.25f});
		uvPair.textureTransformBinds.push_back(
			{0, "albedoUv", "albedoUvRotSet", {0.4f, 0.0f}, {3.0f, 3.0f}, 0.0f, 0.0f, 0.25f});
		const std::array<eos::world::ExpressionDefinition, 1> uvPairDefinitions = {uvPair};
		clipLessInstance->pose.setExpressions(uvPairDefinitions);
		clipLessInstance->pose.setExpressionWeight("uvPair", 1.0f);
		if (auto applied = clipLessInstance->applyPose(clipLessScene); !applied) {
			std::fprintf(stderr, "clip-less paired texture bind apply failed: %s\n", applied.error().message.c_str());
			return 1;
		}
		auto uvPairValue = renderer.getMaterialParameter(cloneMaterial, "albedoUv");
		if (!uvPairValue) {
			std::fprintf(stderr, "clip-less paired texture query failed\n");
			return 1;
		}
		const auto* uvPairVec = std::get_if<eos::math::Vec4f>(&*uvPairValue);
		const float expectedPairOffset =
			baseUvValue->x + (0.2f - baseUvValue->x) * 0.25f + (0.4f - baseUvValue->x) * 0.25f;
		const float expectedPairScale =
			baseUvValue->z + (2.0f - baseUvValue->z) * 0.25f + (3.0f - baseUvValue->z) * 0.25f;
		if (uvPairVec == nullptr || std::abs(uvPairVec->x - expectedPairOffset) > 0.001f ||
			std::abs(uvPairVec->z - expectedPairScale) > 0.001f) {
			std::fprintf(stderr, "two-bind texture transform blending mismatch\n");
			return 1;
		}
		eos::asset_runtime::destroyInstance(clipLessScene, renderer, *clipLessInstance);
		resources.reset();
	}

	// Two Seed-san instances share one upload in a single world scene, each
	// with its own edge group and character override; destroying one instance
	// releases only its per-instance state.
	{
		std::ifstream seedProbe(std::string(EOS_ASSET_DIR) + "/Seed-san/vrm/Seed-san.vrm", std::ios::binary);
		if (seedProbe) {
			seedProbe.close();
			auto seed = eos::assets::loadGltf(std::string(EOS_ASSET_DIR) + "/Seed-san/vrm/Seed-san.vrm");
			if (!seed) {
				std::fprintf(stderr, "Seed-san load failed: %s\n", seed.error().message.c_str());
				return 1;
			}
			auto uploaded = eos::asset_runtime::upload(renderer, *seed);
			if (!uploaded) {
				std::fprintf(stderr, "Seed-san upload failed: %s\n", uploaded.error().message.c_str());
				return 1;
			}
			std::shared_ptr<eos::asset_runtime::AssetResources> resources =
				std::make_shared<eos::asset_runtime::AssetResources>(std::move(*uploaded));
			eos::world::Scene crowdScene;
			eos::samples::frameBounds(crowdScene.camera, resources->bounds());
			crowdScene.camera.ev100 = -0.2630344058f;
			crowdScene.lights.keyLight().direction = {0.3391511082f, 0.7752025330f, 0.5329517414f};
			crowdScene.lights.keyLight().color = {1.0f, 0.96f, 0.9f};
			crowdScene.lights.keyLight().illuminance = 1.0f;
			crowdScene.lights.setAmbientFraction(0.05f);

			eos::asset_runtime::InstanceOptions firstOptions;
			firstOptions.edges = true;
			firstOptions.edgeGroup = {.color = {0.95f, 0.2f, 0.12f, 1.0f}, .width = 0.004f, .threshold = 2.0f};
			eos::render::CharacterDesc firstCharacter;
			firstCharacter.overrideKeyLight = true;
			firstCharacter.lightDirection = {0.2f, 0.9f, 0.3f};
			firstCharacter.stencilReference = 4;
			firstOptions.character = firstCharacter;

			eos::asset_runtime::InstanceOptions secondOptions;
			secondOptions.edges = true;
			secondOptions.edgeGroup = {.color = {0.12f, 0.55f, 0.95f, 1.0f}, .width = 0.006f, .threshold = 3.0f};
			eos::render::CharacterDesc secondCharacter;
			secondCharacter.outlineWidthScale = 0.5f;
			secondCharacter.stencilReference = 5;
			secondOptions.character = secondCharacter;

			auto first = eos::asset_runtime::instantiate(crowdScene, resources, firstOptions);
			auto second = eos::asset_runtime::instantiate(crowdScene, resources, secondOptions);
			if (!first || !second) {
				std::fprintf(stderr, "two-instance Seed-san instantiate failed\n");
				return 1;
			}
			if (!first->edgeGroup || !second->edgeGroup || first->edgeGroup == second->edgeGroup || !first->character ||
				!second->character || first->character == second->character) {
				std::fprintf(stderr, "two Seed-san instances did not receive distinct edge/character handles\n");
				return 1;
			}
			bool sawFirst = false;
			bool sawSecond = false;
			bool sharedMesh = false;
			bool sharedMaterial = false;
			eos::world::MeshHandle firstMesh{};
			eos::world::MaterialHandle firstMaterial{};
			crowdScene.renderables().forEach([&](eos::world::Entity, const eos::world::Renderable& renderable) {
				if (renderable.edgeGroup == first->edgeGroup && renderable.character == first->character) {
					sawFirst = true;
					firstMesh = renderable.mesh;
					firstMaterial = renderable.material;
				}
				if (renderable.edgeGroup == second->edgeGroup && renderable.character == second->character) {
					sawSecond = true;
					sharedMesh = renderable.mesh == firstMesh;
					sharedMaterial = renderable.material == firstMaterial;
				}
			});
			if (!sawFirst || !sawSecond || !sharedMesh || !sharedMaterial) {
				std::fprintf(stderr, "two-instance renderable assignment or shared resources were wrong\n");
				return 1;
			}
			if (auto result = renderer.prepare(crowdScene, kColorFormat); !result) {
				std::fprintf(stderr, "two-instance prepare failed: %s\n", result.error().message.c_str());
				return 1;
			}
			if (!waitUntilReady(context, renderer)) {
				std::fprintf(stderr, "two-instance scene did not become ready\n");
				return 1;
			}
			if (auto result = renderer.render(crowdScene, renderView, view, kColorFormat, kWidth, kHeight); !result) {
				std::fprintf(stderr, "two-instance render failed: %s\n", result.error().message.c_str());
				return 1;
			}
			const size_t allCount = crowdScene.renderables().size();
			const size_t secondCount = [&] {
				size_t count = 0;
				crowdScene.renderables().forEach([&](eos::world::Entity, const eos::world::Renderable& renderable) {
					if (renderable.edgeGroup == second->edgeGroup)
						++count;
				});
				return count;
			}();
			eos::asset_runtime::destroyInstance(crowdScene, renderer, *first);
			if (crowdScene.renderables().size() != allCount - (allCount - secondCount)) {
				std::fprintf(stderr, "destroying one instance removed the wrong renderables\n");
				return 1;
			}
			if (auto result = renderer.render(crowdScene, renderView, view, kColorFormat, kWidth, kHeight); !result) {
				std::fprintf(stderr, "remaining instance render failed: %s\n", result.error().message.c_str());
				return 1;
			}
			eos::asset_runtime::destroyInstance(crowdScene, renderer, *second);
			if (crowdScene.renderables().size() != 0u) {
				std::fprintf(stderr, "destroying both instances left renderables behind\n");
				return 1;
			}
			resources.reset();
			eos::world::RenderableDesc staleDesc;
			staleDesc.mesh = firstMesh;
			staleDesc.material = firstMaterial;
			if (renderer.validateRenderable(staleDesc).has_value()) {
				std::fprintf(stderr, "released asset resources still validated\n");
				return 1;
			}
		}
	}

	// Refcounted textures and generational handles reject stale usage and
	// release resources through material/mesh destroy paths.
	{
		const uint8_t white[4] = {255, 255, 255, 255};
		const eos::render::TextureLevelView whiteLevel{white, 1, 1};
		const eos::render::MaterialTexture textureDesc{
			"albedoTex", std::span<const eos::render::TextureLevelView>(&whiteLevel, 1), true};
		auto texture = renderer.addTexture(textureDesc);
		if (!texture) {
			std::fprintf(stderr, "texture create failed: %s\n", texture.error().message.c_str());
			return 1;
		}
		if (renderer.textureRefCount(*texture) != 1) {
			std::fprintf(stderr, "new texture refcount was not one\n");
			return 1;
		}
		const eos::render::MaterialTextureBinding binding{"albedoTex", *texture};
		eos::render::MaterialDesc shared;
		shared.definition = "lit_pbcel";
		shared.textureHandles = std::span<const eos::render::MaterialTextureBinding>(&binding, 1);
		auto sharedMaterial = renderer.addMaterial(shared);
		if (!sharedMaterial) {
			std::fprintf(stderr, "shared texture material failed: %s\n", sharedMaterial.error().message.c_str());
			return 1;
		}
		if (renderer.textureRefCount(*texture) != 2) {
			std::fprintf(stderr, "material did not retain shared texture\n");
			return 1;
		}
		if (auto result = renderer.releaseTexture(*texture); !result) {
			std::fprintf(stderr, "texture release failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (renderer.textureRefCount(*texture) != 1) {
			std::fprintf(stderr, "material-owned texture reference was released early\n");
			return 1;
		}
		if (auto result = renderer.destroyMaterial(*sharedMaterial); !result) {
			std::fprintf(stderr, "material destroy failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (renderer.releaseTexture(*texture).has_value()) {
			std::fprintf(stderr, "stale texture handle was accepted after destroy\n");
			return 1;
		}
		if (renderer.destroyMaterial(*sharedMaterial).has_value()) {
			std::fprintf(stderr, "stale material handle was accepted after destroy\n");
			return 1;
		}
		if (renderer.setMaterialParameter(*sharedMaterial, "alphaCutoff", 0.5f).has_value()) {
			std::fprintf(stderr, "stale material parameter write was accepted\n");
			return 1;
		}
		auto directTexture = renderer.addTexture(textureDesc);
		if (!directTexture) {
			std::fprintf(stderr, "direct texture create failed\n");
			return 1;
		}
		if (auto result = renderer.releaseTexture(*directTexture); !result) {
			std::fprintf(stderr, "direct texture release failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (renderer.releaseTexture(*directTexture).has_value()) {
			std::fprintf(stderr, "stale direct texture release was accepted\n");
			return 1;
		}

		auto disposableMesh = renderer.addMesh(quad.vertices, quad.indices);
		if (!disposableMesh) {
			std::fprintf(stderr, "disposable mesh create failed\n");
			return 1;
		}
		const eos::render::MeshHandle oldMesh = *disposableMesh;
		if (auto result = renderer.destroyMesh(oldMesh); !result) {
			std::fprintf(stderr, "mesh destroy failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (renderer.destroyMesh(oldMesh).has_value()) {
			std::fprintf(stderr, "stale mesh destroy was accepted\n");
			return 1;
		}
		auto reusedMesh = renderer.addMesh(quad.vertices, quad.indices);
		if (!reusedMesh || reusedMesh->index != oldMesh.index || reusedMesh->generation == oldMesh.generation) {
			std::fprintf(stderr, "mesh slot reuse did not bump the generation\n");
			return 1;
		}
		if (renderer.destroyMesh(oldMesh).has_value()) {
			std::fprintf(stderr, "stale mesh handle aliased a reused slot\n");
			return 1;
		}

		// A renderable still holding the stale mesh handle must become
		// non-drawable instead of drawing the new mesh that reused the slot.
		eos::world::Scene staleScene;
		staleScene.camera = scene.camera;
		staleScene.lights = scene.lights;
		const eos::world::Entity staleEntity = staleScene.create();
		staleScene.renderables().add(staleEntity, {.mesh = oldMesh, .material = materialValue});
		const eos::world::Entity liveEntity = staleScene.create();
		staleScene.transforms().setLocal(liveEntity, eos::math::translationMatrix({0.2f, 0.0f, 0.0f}));
		staleScene.renderables().add(liveEntity, {.mesh = *reusedMesh, .material = materialValue});
		if (auto result = renderer.prepare(staleScene, kColorFormat); !result) {
			std::fprintf(stderr, "stale renderable prepare failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!waitUntilReady(context, renderer)) {
			std::fprintf(stderr, "stale renderable scene did not become ready\n");
			return 1;
		}
		if (auto result = renderer.render(staleScene, renderView, view, kColorFormat, kWidth, kHeight); !result) {
			std::fprintf(stderr, "stale renderable render failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (renderer.stats().forwardDraws != 1) {
			std::fprintf(
				stderr, "stale mesh renderable was still drawn: forward draws=%u\n", renderer.stats().forwardDraws);
			return 1;
		}
	}

	// Material queue offsets map VRM renderQueueOffsetNumber into the forward
	// sort key while preserving pass-relative ordering.
	{
		const uint8_t white[4] = {255, 255, 255, 255};
		const eos::render::TextureLevelView whiteLevel{white, 1, 1};
		const eos::render::MaterialTexture whiteTexture{
			"albedoTex", std::span<const eos::render::TextureLevelView>(&whiteLevel, 1), true};
		auto makeBlendMaterial = [&](eos::math::Vec4f color, int32_t queueOffset) {
			eos::render::MaterialDesc description;
			description.definition = "lit_pbcel";
			description.baseColor = color;
			description.overrideBlend = true;
			description.blend = eos::material::BlendMode::Alpha;
			description.queueOffset = queueOffset;
			description.textures = std::span<const eos::render::MaterialTexture>(&whiteTexture, 1);
			return renderer.addMaterial(description);
		};
		auto red = makeBlendMaterial({1.0f, 0.0f, 0.0f, 1.0f}, 5);
		auto blue = makeBlendMaterial({0.0f, 0.0f, 1.0f, 1.0f}, -5);
		if (!red || !blue) {
			std::fprintf(stderr, "queue offset materials failed\n");
			return 1;
		}
		auto offsetMesh = renderer.addMesh(quad.vertices, quad.indices);
		if (!offsetMesh) {
			std::fprintf(stderr, "queue offset mesh failed\n");
			return 1;
		}
		eos::world::Scene offsetScene;
		offsetScene.camera = scene.camera;
		offsetScene.lights = scene.lights;
		offsetScene.camera.position = {0.0f, 0.0f, 3.0f};
		offsetScene.camera.target = {0.0f, 0.0f, 0.0f};
		offsetScene.lights.keyLight().direction = {0.0f, 0.0f, 1.0f};
		const eos::world::Entity bottom = offsetScene.create();
		offsetScene.renderables().add(bottom, {.mesh = *offsetMesh, .material = *blue});
		const eos::world::Entity top = offsetScene.create();
		offsetScene.renderables().add(top, {.mesh = *offsetMesh, .material = *red});
		if (auto result = renderer.prepare(offsetScene, kColorFormat); !result) {
			std::fprintf(stderr, "queue offset prepare failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!waitUntilReady(context, renderer)) {
			std::fprintf(stderr, "queue offset scene did not become ready\n");
			return 1;
		}
		if (auto result = renderer.render(offsetScene, renderView, view, kColorFormat, kWidth, kHeight); !result) {
			std::fprintf(stderr, "queue offset render failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!capture(context, target, png) || !decode(png, pixels)) {
			std::fprintf(stderr, "queue offset readback failed\n");
			return 1;
		}
		const Pixel centre = sample(pixels, kWidth, kHeight, 128, 128);
		// Red has queue 3005 and draws after blue at 2995, so it is on top.
		if (centre.r < 180 || centre.b > 80) {
			std::fprintf(stderr, "queue offset order was not applied: (%u,%u,%u)\n", centre.r, centre.g, centre.b);
			return 1;
		}
	}

	// A successful reload with a pipeline-affecting state change must discard
	// the old cached pipelines. The replacement pipelines are pending until
	// polled; rendering in that window skips draws, and the next completed frame
	// uses the new front-face cull (leaving only the clear background).
	{
		if (auto result = renderer.prepare(scene, kColorFormat); !result) {
			std::fprintf(stderr, "reload scene prepare failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!waitUntilReady(context, renderer)) {
			std::fprintf(stderr, "reload scene did not become ready before reload\n");
			return 1;
		}
		const std::string culled = withForwardCull("front");
		if (culled.empty()) {
			std::fprintf(stderr, "could not construct cull-front material pack\n");
			return 1;
		}
		if (auto result = renderer.reloadMaterialPack(culled); !result) {
			std::fprintf(stderr, "cull-front reload failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (renderer.ready(kColorFormat)) {
			std::fprintf(stderr, "reload left old pipelines marked ready\n");
			return 1;
		}
		if (auto result = renderer.render(scene, renderView, view, kColorFormat, kWidth, kHeight); !result) {
			std::fprintf(stderr, "render during reload invalidation failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (renderer.stats().forwardDraws != 0 || renderer.stats().prepassDraws != 0 ||
			renderer.stats().shadowDraws != 0) {
			std::fprintf(
				stderr,
				"reloaded pending pipelines still drew: forward=%u prepass=%u shadow=%u\n",
				renderer.stats().forwardDraws,
				renderer.stats().prepassDraws,
				renderer.stats().shadowDraws);
			return 1;
		}
		if (!waitUntilReady(context, renderer)) {
			std::fprintf(stderr, "reloaded pipelines did not become ready\n");
			return 1;
		}
		if (auto result = renderer.render(scene, renderView, view, kColorFormat, kWidth, kHeight); !result) {
			std::fprintf(stderr, "post-reload render failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (renderer.stats().forwardDraws == 0) {
			std::fprintf(stderr, "reloaded material did not draw after invalidation\n");
			return 1;
		}
		std::vector<uint8_t> reloadPng;
		std::vector<uint8_t> reloadPixels;
		if (!capture(context, target, reloadPng) || !decode(reloadPng, reloadPixels)) {
			std::fprintf(stderr, "reload invalidation readback failed\n");
			return 1;
		}
		const Pixel center = sample(reloadPixels, kWidth, kHeight, 128, 128);
		if (!isClearBackground(center)) {
			std::fprintf(
				stderr,
				"reloaded cull-front pipeline did not take effect: (%u,%u,%u,%u)\n",
				center.r,
				center.g,
				center.b,
				center.a);
			return 1;
		}
	}

	// Mixed single/double-sided and opaque/BLEND lit_mtoon instances share
	// variants but multiply render state. This exercises the pipeline-count
	// contract where state permutations legitimately exceed declared variants.
	{
		eos::render::MaterialParameterList outlineParameters;
		outlineParameters.set("outlineWidth", 0.01f);
		auto makeMToon = [&](bool doubleSided, bool blend, bool zWrite) -> eos::Result<eos::world::MaterialHandle> {
			eos::render::MaterialDesc description;
			description.definition = "lit_mtoon";
			description.baseColor = {0.8f, 0.5f, 0.4f, 1.0f};
			description.doubleSided = doubleSided;
			description.overrideBlend = blend;
			if (blend)
				description.blend = eos::material::BlendMode::Alpha;
			description.transparentWithZWrite = zWrite;
			description.parameters = outlineParameters.span();
			return renderer.addMaterial(description);
		};
		auto singleOpaque = makeMToon(false, false, false);
		auto doubleOpaque = makeMToon(true, false, false);
		auto singleBlend = makeMToon(false, true, false);
		auto doubleBlendZWrite = makeMToon(true, true, true);
		if (!singleOpaque || !doubleOpaque || !singleBlend || !doubleBlendZWrite) {
			std::fprintf(stderr, "mixed lit_mtoon fixture material setup failed\n");
			return 1;
		}
		eos::world::Scene stateScene;
		stateScene.camera = scene.camera;
		stateScene.lights = scene.lights;
		const std::array<eos::world::MaterialHandle, 4> materials = {
			*singleOpaque, *doubleOpaque, *singleBlend, *doubleBlendZWrite};
		const std::array<eos::render::MeshHandle, 2> meshes = {*staticMesh, *skinnedMesh};
		uint32_t index = 0;
		for (const eos::render::MeshHandle mesh : meshes) {
			for (const eos::world::MaterialHandle stateMaterial : materials) {
				const eos::world::Entity entity = stateScene.create();
				stateScene.transforms().setLocal(
					entity, eos::math::translationMatrix({-1.4f + static_cast<float>(index) * 0.4f, 0.0f, 0.0f}));
				stateScene.renderables().add(entity, {.mesh = mesh, .material = stateMaterial});
				++index;
			}
		}
		if (auto result = renderer.prepare(stateScene, kColorFormat); !result) {
			std::fprintf(stderr, "mixed lit_mtoon state scene prepare failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!waitUntilReady(context, renderer)) {
			std::fprintf(stderr, "mixed lit_mtoon state scene did not become ready\n");
			return 1;
		}
		if (auto result = renderer.render(stateScene, renderView, view, kColorFormat, kWidth, kHeight); !result) {
			std::fprintf(stderr, "mixed lit_mtoon state scene render failed: %s\n", result.error().message.c_str());
			return 1;
		}
	}

	// Pipeline-count exit criterion: declarations bound distinct cached
	// variants, while state permutations are reported against a soft budget.
	{
		const std::vector<eos::render::DefinitionPipelineSummary> summaries = renderer.pipelineSummaries();
		bool sawFeature = false;
		bool sawMToonStatePressure = false;
		for (const eos::render::DefinitionPipelineSummary& summary : summaries) {
			if (summary.declaredVariants == 0 || summary.cachedVariants > summary.declaredVariants ||
				summary.statePermutations < summary.cachedVariants || summary.computeVariants != 5) {
				std::fprintf(
					stderr,
					"pipeline summary invalid for '%s': declared=%u cachedVariants=%u statePermutations=%u\n",
					summary.name.c_str(),
					summary.declaredVariants,
					summary.cachedVariants,
					summary.statePermutations);
				return 1;
			}
			EOS_LOG_INFO(
				kLogger,
				"pipeline summary '{}': declaredVariants={} cachedVariants={} statePermutations={} softBudget={}",
				summary.name,
				summary.declaredVariants,
				summary.cachedVariants,
				summary.statePermutations,
				eos::render::kPipelineStatePermutationSoftBudget);
			if (summary.statePermutations > eos::render::kPipelineStatePermutationSoftBudget) {
				EOS_LOG_WARN(
					kLogger,
					"pipeline state permutations for '{}' exceed soft budget: {} > {}",
					summary.name,
					summary.statePermutations,
					eos::render::kPipelineStatePermutationSoftBudget);
			}
			struct ExpectedDefinition {
				std::string_view name;
				uint32_t declared;
			};
			constexpr ExpectedDefinition kExpected[] = {
				{"lit_pbcel", 4},
				{"lit_unlit", 1},
				{"lit_flat", 1},
				{"lit_mtoon", 4},
				{"lit_hair", 1},
				{"lit_eyebrow", 2},
				{"feature_variants", 4},
				{"alpha_only", 2},
			};
			for (const ExpectedDefinition& expected : kExpected) {
				if (summary.name != expected.name)
					continue;
				if (summary.declaredVariants != expected.declared) {
					std::fprintf(
						stderr,
						"pipeline count mismatch for '%s': actual=%u expected=%u\n",
						summary.name.c_str(),
						summary.declaredVariants,
						expected.declared);
					return 1;
				}
				if (summary.name == "feature_variants") {
					sawFeature = true;
					if (summary.cachedVariants == 0) {
						std::fprintf(stderr, "feature_variants cached no pipelines\n");
						return 1;
					}
				}
				if (summary.name == "lit_mtoon" && summary.statePermutations > summary.declaredVariants)
					sawMToonStatePressure = true;
			}
		}
		if (!sawFeature || !sawMToonStatePressure) {
			std::fprintf(
				stderr,
				"pipeline summaries did not exercise expected contracts: feature=%d mtoonState=%d\n",
				sawFeature ? 1 : 0,
				sawMToonStatePressure ? 1 : 0);
			return 1;
		}
	}

	// A pack compiled without @invariant on the forward clip position must
	// stay usable on the normal forward path; the optional depth prepass is
	// disabled for that definition instead of risking an Equal-depth mismatch.
	{
		const std::string stale = withoutVertexInvariant();
		if (stale.empty()) {
			std::fprintf(stderr, "could not construct stale-invariant material pack\n");
			return 1;
		}
		if (auto result = renderer.reloadMaterialPack(stale); !result) {
			std::fprintf(stderr, "stale-invariant pack reload failed: %s\n", result.error().message.c_str());
			return 1;
		}
		eos::world::Scene invariantScene;
		invariantScene.camera = scene.camera;
		invariantScene.lights = scene.lights;
		const eos::world::Entity entity = invariantScene.create();
		invariantScene.renderables().add(entity, {.mesh = *staticMesh, .material = materialValue});
		eos::render::View depthView = renderView;
		depthView.depthPrepass = true;
		if (auto result = renderer.prepare(invariantScene, kColorFormat); !result) {
			std::fprintf(stderr, "stale-invariant prepare failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!waitUntilReady(context, renderer)) {
			std::fprintf(stderr, "stale-invariant pipelines did not become ready\n");
			return 1;
		}
		if (auto result = renderer.render(invariantScene, depthView, view, kColorFormat, kWidth, kHeight); !result) {
			std::fprintf(stderr, "stale-invariant render failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (renderer.stats().forwardDraws == 0 || renderer.stats().depthPrepassDraws != 0 ||
			renderer.stats().depthPrepassInstances != 0) {
			std::fprintf(
				stderr,
				"stale-invariant depth prepass was not disabled: forward=%u prepass=%u/%u\n",
				renderer.stats().forwardDraws,
				renderer.stats().depthPrepassDraws,
				renderer.stats().depthPrepassInstances);
			return 1;
		}
	}

	// GPU pre-deform compute matches the CPU reference for VrmDeform at t=0.65.
	{
		auto asset = eos::assets::loadGltf(std::string(EOS_FIXTURE_DIR) + "/VrmDeform.vrm");
		if (!asset) {
			std::fprintf(stderr, "deform compute fixture load failed: %s\n", asset.error().message.c_str());
			return 1;
		}
		auto uploaded = eos::asset_runtime::upload(renderer, *asset);
		if (!uploaded) {
			std::fprintf(stderr, "deform compute fixture upload failed: %s\n", uploaded.error().message.c_str());
			return 1;
		}
		auto resources = std::make_shared<eos::asset_runtime::AssetResources>(std::move(*uploaded));
		eos::world::Scene computeScene;
		auto computeInstance = eos::asset_runtime::instantiate(computeScene, resources);
		if (!computeInstance) {
			std::fprintf(
				stderr, "deform compute fixture instantiate failed: %s\n", computeInstance.error().message.c_str());
			return 1;
		}
		if (auto applied = computeInstance->applyAnimation(computeScene, 0, 0.65f); !applied) {
			std::fprintf(stderr, "deform compute animation failed: %s\n", applied.error().message.c_str());
			return 1;
		}
		uint32_t objectId = 0;
		std::vector<float> renderableWeights;
		computeScene.renderables().forEach([&](eos::world::Entity entity, const eos::world::Renderable& renderable) {
			if (objectId == 0) {
				objectId = entity.index + 1;
				renderableWeights = renderable.morphWeights;
			}
		});
		eos::render::View computeView = renderView;
		computeView.shadows = false;
		if (auto result = renderer.prepare(computeScene, kColorFormat); !result) {
			std::fprintf(stderr, "deform compute prepare failed: %s\n", result.error().message.c_str());
			return 1;
		}
		if (!waitUntilReady(context, renderer, &computeView)) {
			std::fprintf(stderr, "deform compute pipelines did not become ready\n");
			return 1;
		}
		if (auto result = renderer.render(computeScene, computeView, view, kColorFormat, kWidth, kHeight); !result) {
			std::fprintf(stderr, "deform compute render failed: %s\n", result.error().message.c_str());
			return 1;
		}
		const auto debug = renderer.deformStreamDebug(objectId);
		if (!debug) {
			std::fprintf(stderr, "deform compute stream debug location missing\n");
			return 1;
		}
		std::vector<uint8_t> positionBytes;
		std::vector<uint8_t> normalBytes;
		if (!readBufferRegion(
				context,
				debug->arena,
				debug->positionByteOffset,
				static_cast<uint64_t>(debug->vertexCount) * 12u,
				positionBytes) ||
			!readBufferRegion(
				context,
				debug->arena,
				debug->normalByteOffset,
				static_cast<uint64_t>(debug->vertexCount) * 28u,
				normalBytes)) {
			std::fprintf(stderr, "deform compute arena readback failed\n");
			return 1;
		}
		const eos::assets::Mesh& mesh = asset->meshes[0];
		const eos::assets::Skin& skin = asset->skins[0];
		std::vector<eos::math::Mat4f> palette;
		palette.reserve(skin.joints.size());
		for (size_t joint = 0; joint < skin.joints.size(); ++joint) {
			const eos::world::Entity entity = computeInstance->nodeEntities[skin.joints[joint]];
			palette.push_back(computeScene.transforms().world(entity) * skin.inverseBindMatrices[joint]);
		}
		const float morphWeight = renderableWeights.empty() ? 0.0f : renderableWeights[0];
		float maxPositionError = 0.0f;
		float maxNormalError = 0.0f;
		float maxTangentError = 0.0f;
		for (uint32_t vertex = 0; vertex < debug->vertexCount; ++vertex) {
			eos::math::Vec3f position = mesh.positions[vertex];
			eos::math::Vec3f normal = mesh.normals.empty() ? eos::math::Vec3f{0.0f, 1.0f, 0.0f} : mesh.normals[vertex];
			eos::math::Vec4f tangent =
				mesh.tangents.empty() ? eos::math::Vec4f{0.0f, 0.0f, 0.0f, 1.0f} : mesh.tangents[vertex];
			if (!mesh.morphTargets.empty()) {
				const eos::assets::MorphTarget& morphTarget = mesh.morphTargets[0];
				position = position + morphTarget.positions[vertex] * morphWeight;
				if (vertex < morphTarget.normals.size())
					normal = normal + morphTarget.normals[vertex] * morphWeight;
				if (vertex < morphTarget.tangents.size()) {
					const eos::math::Vec3f delta = morphTarget.tangents[vertex] * morphWeight;
					tangent = {tangent.x + delta.x, tangent.y + delta.y, tangent.z + delta.z, tangent.w};
				}
				const float length = eos::math::length(normal);
				if (length > 1.0e-8f)
					normal = normal / length;
			}
			const auto& joints = mesh.joints[vertex];
			const auto& weights = mesh.weights[vertex];
			float weightSum = 0.0f;
			std::array<float, 4> normalized{};
			for (size_t component = 0; component < 4; ++component) {
				normalized[component] = static_cast<float>(weights[component]) / 65535.0f;
				weightSum += normalized[component];
			}
			if (weightSum > 1.0e-8f) {
				for (float& component : normalized)
					component /= weightSum;
				eos::math::Mat4f skinMatrix{};
				for (size_t component = 0; component < 4; ++component) {
					if (normalized[component] == 0.0f)
						continue;
					const eos::math::Mat4f& joint = palette[joints[component]];
					for (size_t element = 0; element < 16; ++element)
						skinMatrix.data[element] += joint.data[element] * normalized[component];
				}
				const eos::math::Vec4f transformedPosition =
					skinMatrix * eos::math::Vec4f{position.x, position.y, position.z, 1.0f};
				const eos::math::Vec4f transformedNormal =
					skinMatrix * eos::math::Vec4f{normal.x, normal.y, normal.z, 0.0f};
				const eos::math::Vec4f transformedTangent =
					skinMatrix * eos::math::Vec4f{tangent.x, tangent.y, tangent.z, 0.0f};
				position = transformedPosition.xyz();
				normal = transformedNormal.xyz();
				tangent = {transformedTangent.x, transformedTangent.y, transformedTangent.z, tangent.w};
			}
			float gpuPosition[3]{};
			float gpuNormal[3]{};
			float gpuTangent[4]{};
			std::memcpy(gpuPosition, positionBytes.data() + static_cast<size_t>(vertex) * 12u, 12u);
			const uint8_t* normalBase = normalBytes.data() + static_cast<size_t>(vertex) * 28u;
			std::memcpy(gpuNormal, normalBase, 12u);
			std::memcpy(gpuTangent, normalBase + 12u, 16u);
			maxPositionError = std::max(
				maxPositionError,
				eos::math::length(eos::math::Vec3f{gpuPosition[0], gpuPosition[1], gpuPosition[2]} - position));
			maxNormalError = std::max(
				maxNormalError, eos::math::length(eos::math::Vec3f{gpuNormal[0], gpuNormal[1], gpuNormal[2]} - normal));
			maxTangentError = std::max(
				maxTangentError,
				eos::math::length(
					eos::math::Vec3f{gpuTangent[0], gpuTangent[1], gpuTangent[2]} -
					eos::math::Vec3f{tangent.x, tangent.y, tangent.z}));
			if (std::abs(gpuTangent[3] - tangent.w) > 1.0e-4f)
				maxTangentError = std::max(maxTangentError, std::abs(gpuTangent[3] - tangent.w));
		}
		if (maxPositionError > 1.0e-4f || maxNormalError > 1.0e-4f || maxTangentError > 1.0e-4f) {
			std::fprintf(
				stderr,
				"deform compute mismatch: position=%.6f normal=%.6f tangent=%.6f\n",
				maxPositionError,
				maxNormalError,
				maxTangentError);
			return 1;
		}
	}

	// The deformed-bounds readback drives culling after frame zero. The
	// conservative frame-zero fallback unions the bind pose with every joint
	// matrix, so an unused identity joint keeps the bind pose visible until the
	// GPU reduction lands.
	{
		auto boundsSkin = renderer.createSkin();
		if (!boundsSkin) {
			std::fprintf(stderr, "bounds skin allocation failed\n");
			return 1;
		}
		const std::array<eos::math::Mat4f, 2> farPalette = {
			eos::math::Mat4f::identity(), eos::math::translationMatrix({100.0f, 0.0f, 0.0f})};
		if (auto result = renderer.setSkinPalette(*boundsSkin, farPalette); !result) {
			std::fprintf(stderr, "bounds far palette failed: %s\n", result.error().message.c_str());
			return 1;
		}
		const auto boundsMesh = makeSkinnedQuad(renderer, quad, 1);
		if (!boundsMesh) {
			std::fprintf(stderr, "bounds mesh failed: %s\n", boundsMesh.error().message.c_str());
			return 1;
		}
		eos::world::Scene boundsScene;
		boundsScene.camera = scene.camera;
		boundsScene.lights = scene.lights;
		const eos::world::Entity boundsEntity = boundsScene.create();
		boundsScene.renderables().add(
			boundsEntity, {.mesh = *boundsMesh, .material = materialValue, .skin = *boundsSkin});
		eos::render::View boundsView = renderView;
		boundsView.shadows = false;
		const auto renderBounds = [&]() -> bool {
			if (auto result = renderer.prepare(boundsScene, kColorFormat); !result) {
				std::fprintf(stderr, "bounds prepare failed: %s\n", result.error().message.c_str());
				return false;
			}
			if (!waitUntilReady(context, renderer, &boundsView))
				return false;
			if (auto result = renderer.render(boundsScene, boundsView, view, kColorFormat, kWidth, kHeight); !result) {
				std::fprintf(stderr, "bounds render failed: %s\n", result.error().message.c_str());
				return false;
			}
			return true;
		};
		if (!renderBounds()) {
			std::fprintf(stderr, "frame-zero bounds render failed\n");
			return 1;
		}
		uint64_t generation = renderer.deformedBoundsGeneration();
		const auto waitForBounds = [&]() {
			const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
			while (std::chrono::steady_clock::now() < deadline) {
				context.poll();
				if (auto result = renderer.prepare(boundsScene, kColorFormat);
					result && renderer.deformedBoundsGeneration() > generation)
					return true;
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			return false;
		};
		if (!waitForBounds()) {
			std::fprintf(stderr, "deformed bounds readback did not arrive\n");
			return 1;
		}
		if (!renderBounds()) {
			std::fprintf(stderr, "culled bounds render failed\n");
			return 1;
		}
		if (renderer.stats().forwardInstances != 0 || renderer.stats().culledItems == 0) {
			std::fprintf(
				stderr,
				"deformed bounds culling mismatch: forward=%u culled=%u\n",
				renderer.stats().forwardInstances,
				renderer.stats().culledItems);
			return 1;
		}
		const std::array<eos::math::Mat4f, 2> nearPalette = {
			eos::math::Mat4f::identity(), eos::math::Mat4f::identity()};
		if (auto result = renderer.setSkinPalette(*boundsSkin, nearPalette); !result) {
			std::fprintf(stderr, "bounds near palette failed: %s\n", result.error().message.c_str());
			return 1;
		}
		bool restoredVisible = false;
		const auto visibleDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
		while (std::chrono::steady_clock::now() < visibleDeadline) {
			if (!renderBounds()) {
				std::fprintf(stderr, "restored bounds render failed\n");
				return 1;
			}
			if (renderer.stats().forwardInstances == 1) {
				restoredVisible = true;
				break;
			}
			for (int poll = 0; poll < 20; ++poll) {
				context.poll();
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
		}
		if (!restoredVisible) {
			std::fprintf(stderr, "restored deformed bounds stayed culled: %u\n", renderer.stats().forwardInstances);
			return 1;
		}
	}

	if (context.errorCount() != 0) {
		std::fprintf(stderr, "WebGPU reported %u error(s)\n", context.errorCount());
		return 1;
	}
	std::printf("feature variant integration checks passed\n");
	return 0;
}
