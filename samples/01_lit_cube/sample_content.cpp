#include "sample_content.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "lit_edge_mask_material.h"
#include "lit_edges_material.h"
#include "lit_eyebrow_material.h"
#include "lit_flat_material.h"
#include "lit_hair_material.h"
#include "lit_mtoon_material.h"
#include "lit_output_material.h"
#include "lit_pbcel_material.h"
#include "lit_prepass_material.h"
#include "lit_shadow_material.h"
#include "lit_unlit_material.h"
#include "mtoon_material.h"
#include "toon_material.h"

namespace eos::samples {
namespace {

constexpr eos::render::Vertex kCubeVertices[] = {
	// +Z
	{{-0.5f, -0.5f, 0.5f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}},
	{{0.5f, -0.5f, 0.5f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}},
	{{0.5f, 0.5f, 0.5f}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}},
	{{-0.5f, 0.5f, 0.5f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}},
	// -Z
	{{0.5f, -0.5f, -0.5f}, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f}},
	{{-0.5f, -0.5f, -0.5f}, {0.0f, 0.0f, -1.0f}, {1.0f, 0.0f}},
	{{-0.5f, 0.5f, -0.5f}, {0.0f, 0.0f, -1.0f}, {1.0f, 1.0f}},
	{{0.5f, 0.5f, -0.5f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f}},
	// +X
	{{0.5f, -0.5f, 0.5f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}},
	{{0.5f, -0.5f, -0.5f}, {1.0f, 0.0f, 0.0f}, {1.0f, 0.0f}},
	{{0.5f, 0.5f, -0.5f}, {1.0f, 0.0f, 0.0f}, {1.0f, 1.0f}},
	{{0.5f, 0.5f, 0.5f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f}},
	// -X
	{{-0.5f, -0.5f, -0.5f}, {-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f}},
	{{-0.5f, -0.5f, 0.5f}, {-1.0f, 0.0f, 0.0f}, {1.0f, 0.0f}},
	{{-0.5f, 0.5f, 0.5f}, {-1.0f, 0.0f, 0.0f}, {1.0f, 1.0f}},
	{{-0.5f, 0.5f, -0.5f}, {-1.0f, 0.0f, 0.0f}, {0.0f, 1.0f}},
	// +Y
	{{-0.5f, 0.5f, 0.5f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}},
	{{0.5f, 0.5f, 0.5f}, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f}},
	{{0.5f, 0.5f, -0.5f}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f}},
	{{-0.5f, 0.5f, -0.5f}, {0.0f, 1.0f, 0.0f}, {0.0f, 1.0f}},
	// -Y
	{{-0.5f, -0.5f, -0.5f}, {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f}},
	{{0.5f, -0.5f, -0.5f}, {0.0f, -1.0f, 0.0f}, {1.0f, 0.0f}},
	{{0.5f, -0.5f, 0.5f}, {0.0f, -1.0f, 0.0f}, {1.0f, 1.0f}},
	{{-0.5f, -0.5f, 0.5f}, {0.0f, -1.0f, 0.0f}, {0.0f, 1.0f}},
};

constexpr uint16_t kCubeIndices[] = {
	0,	1,	2,	0,	2,	3,	4,	5,	6,	4,	6,	7,	8,	9,	10, 8,	10, 11,
	12, 13, 14, 12, 14, 15, 16, 17, 18, 16, 18, 19, 20, 21, 22, 20, 22, 23,
};

} // namespace

namespace {

const MaterialPack kMaterialPacks[] = {
	{"lit_pbcel", eos::generated::kLitPbcelMaterialJson()},
	{"lit_unlit", eos::generated::kLitUnlitMaterialJson()},
	{"lit_flat", eos::generated::kLitFlatMaterialJson()},
	{"lit_mtoon", eos::generated::kLitMtoonMaterialJson()},
	{"lit_hair", eos::generated::kLitHairMaterialJson()},
	{"lit_eyebrow", eos::generated::kLitEyebrowMaterialJson()},
};

} // namespace

MaterialAssets materialAssets() {
	return {
		kMaterialPacks,
		eos::generated::kLitOutputMaterialJson(),
		eos::generated::kLitPrepassMaterialJson(),
		eos::generated::kLitShadowMaterialJson(),
		eos::generated::kLitEdgesMaterialJson(),
		eos::generated::kLitEdgeMaskMaterialJson(),
	};
}

MeshData makeCubeMesh() {
	MeshData mesh;
	mesh.vertices.assign(std::begin(kCubeVertices), std::end(kCubeVertices));
	mesh.indices.assign(std::begin(kCubeIndices), std::end(kCubeIndices));
	return mesh;
}

MeshData makeQuadMesh() {
	MeshData mesh;
	mesh.vertices = {
		{{-0.5f, -0.5f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}},
		{{0.5f, -0.5f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}},
		{{0.5f, 0.5f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}},
		{{-0.5f, 0.5f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}},
	};
	mesh.indices = {0, 1, 2, 0, 2, 3};
	return mesh;
}

MeshData makeMirroredQuadMesh() {
	MeshData mesh = makeQuadMesh();
	mesh.vertices[0].uv = {1.0f, 1.0f};
	mesh.vertices[1].uv = {0.0f, 1.0f};
	mesh.vertices[2].uv = {0.0f, 0.0f};
	mesh.vertices[3].uv = {1.0f, 0.0f};
	return mesh;
}

MeshData makeSphereMesh(uint32_t segments, uint32_t rings) {
	constexpr float kPi = 3.14159265358979323846f;
	segments = std::max(segments, 3u);
	rings = std::max(rings, 2u);
	MeshData mesh;
	mesh.vertices.reserve(static_cast<size_t>(rings + 1) * (segments + 1));
	for (uint32_t ring = 0; ring <= rings; ++ring) {
		const float v = static_cast<float>(ring) / static_cast<float>(rings);
		const float theta = v * kPi;
		const float y = std::cos(theta);
		const float radius = std::sin(theta);
		for (uint32_t segment = 0; segment <= segments; ++segment) {
			const float u = static_cast<float>(segment) / static_cast<float>(segments);
			const float phi = u * 2.0f * kPi;
			const eos::math::Vec3f normal{radius * std::cos(phi), y, radius * std::sin(phi)};
			mesh.vertices.push_back({normal, normal, {u, v}});
		}
	}
	mesh.indices.reserve(static_cast<size_t>(rings) * segments * 6);
	for (uint32_t ring = 0; ring < rings; ++ring) {
		for (uint32_t segment = 0; segment < segments; ++segment) {
			const uint32_t a = ring * (segments + 1) + segment;
			const uint32_t b = a + 1;
			const uint32_t c = a + segments + 1;
			const uint32_t d = c + 1;
			mesh.indices.push_back(a);
			mesh.indices.push_back(b);
			mesh.indices.push_back(c);
			mesh.indices.push_back(b);
			mesh.indices.push_back(d);
			mesh.indices.push_back(c);
		}
	}
	return mesh;
}

eos::Result<eos::render::MeshHandle> addSampleMesh(eos::render::Renderer& renderer, const MeshData& mesh) {
	std::vector<eos::math::Vec3f> positions;
	std::vector<eos::math::Vec3f> normals;
	std::vector<eos::math::Vec4f> tangents;
	std::vector<eos::math::Vec2f> uvs;
	std::vector<eos::math::Vec3f> outlineNormals;
	positions.reserve(mesh.vertices.size());
	normals.reserve(mesh.vertices.size());
	tangents.reserve(mesh.vertices.size());
	uvs.reserve(mesh.vertices.size());
	outlineNormals.reserve(mesh.vertices.size());
	for (const eos::render::Vertex& vertex : mesh.vertices) {
		positions.push_back(vertex.position);
		normals.push_back(vertex.normal);
		tangents.push_back(vertex.tangent);
		uvs.push_back(vertex.uv);
		outlineNormals.push_back(vertex.normal);
	}
	eos::render::MeshDesc desc;
	desc.positions = positions;
	desc.normals = normals;
	desc.tangents = tangents;
	desc.uvs = uvs;
	desc.outlineNormals = outlineNormals;
	desc.indices = mesh.indices;
	return renderer.addMesh(desc);
}

std::vector<uint8_t> makeCheckerTexture() {
	constexpr uint32_t kSize = 16;
	std::vector<uint8_t> pixels(static_cast<size_t>(kSize) * kSize * 4);
	for (uint32_t y = 0; y < kSize; ++y) {
		for (uint32_t x = 0; x < kSize; ++x) {
			const bool light = ((x / 2) + (y / 2)) % 2 == 0;
			const uint8_t value = light ? 220 : 120;
			const size_t index = (static_cast<size_t>(y) * kSize + x) * 4;
			pixels[index + 0] = value;
			pixels[index + 1] = value;
			pixels[index + 2] = value;
			pixels[index + 3] = 255;
		}
	}
	return pixels;
}

std::vector<uint8_t> makeAlphaCheckerTexture() {
	constexpr uint32_t kSize = 16;
	std::vector<uint8_t> pixels(static_cast<size_t>(kSize) * kSize * 4);
	for (uint32_t y = 0; y < kSize; ++y) {
		for (uint32_t x = 0; x < kSize; ++x) {
			const bool hole = ((x / 4) + (y / 4)) % 2 == 0;
			const size_t index = (static_cast<size_t>(y) * kSize + x) * 4;
			pixels[index + 0] = hole ? 80 : 220;
			pixels[index + 1] = hole ? 140 : 200;
			pixels[index + 2] = hole ? 240 : 255;
			pixels[index + 3] = hole ? 0 : 255;
		}
	}
	return pixels;
}

std::vector<uint8_t> makeGradientAlphaTexture() {
	constexpr uint32_t kSize = 16;
	std::vector<uint8_t> pixels(static_cast<size_t>(kSize) * kSize * 4);
	for (uint32_t y = 0; y < kSize; ++y) {
		for (uint32_t x = 0; x < kSize; ++x) {
			const size_t index = (static_cast<size_t>(y) * kSize + x) * 4;
			pixels[index + 0] = 180;
			pixels[index + 1] = 120;
			pixels[index + 2] = 235;
			pixels[index + 3] = static_cast<uint8_t>(x * 255 / (kSize - 1));
		}
	}
	return pixels;
}

std::vector<uint8_t> makeRampTexture() {
	constexpr uint32_t kWidth = 64;
	std::vector<uint8_t> pixels(static_cast<size_t>(kWidth) * 4);
	for (uint32_t x = 0; x < kWidth; ++x) {
		const uint8_t value = x < kWidth / 3 ? 16 : (x < 2 * kWidth / 3 ? 128 : 255);
		const size_t index = static_cast<size_t>(x) * 4;
		pixels[index + 0] = value;
		pixels[index + 1] = value;
		pixels[index + 2] = value;
		pixels[index + 3] = 255;
	}
	return pixels;
}

std::vector<uint8_t> makeNormalTexture() {
	constexpr uint32_t kSize = 64;
	constexpr float kPi = 3.14159265358979323846f;
	const auto height = [](float x, float y) {
		return 0.35f * std::sin(x * 2.0f * kPi / 8.0f) * std::sin(y * 2.0f * kPi / 8.0f);
	};
	std::vector<uint8_t> pixels(static_cast<size_t>(kSize) * kSize * 4);
	for (uint32_t y = 0; y < kSize; ++y) {
		for (uint32_t x = 0; x < kSize; ++x) {
			const float dx = (height(static_cast<float>(x) + 1.0f, static_cast<float>(y)) -
							  height(static_cast<float>(x) - 1.0f, static_cast<float>(y))) *
							 0.5f;
			const float dy = (height(static_cast<float>(x), static_cast<float>(y) + 1.0f) -
							  height(static_cast<float>(x), static_cast<float>(y) - 1.0f)) *
							 0.5f;
			const eos::math::Vec3f normal = eos::math::normalize(eos::math::Vec3f{-dx, -dy, 1.0f});
			const size_t index = (static_cast<size_t>(y) * kSize + x) * 4;
			pixels[index + 0] = static_cast<uint8_t>((normal.x * 0.5f + 0.5f) * 255.0f);
			pixels[index + 1] = static_cast<uint8_t>((normal.y * 0.5f + 0.5f) * 255.0f);
			pixels[index + 2] = static_cast<uint8_t>((normal.z * 0.5f + 0.5f) * 255.0f);
			pixels[index + 3] = 255;
		}
	}
	return pixels;
}

std::vector<uint8_t> makeOcclusionTexture() {
	constexpr uint32_t kSize = 64;
	constexpr float kPi = 3.14159265358979323846f;
	std::vector<uint8_t> pixels(static_cast<size_t>(kSize) * kSize * 4);
	for (uint32_t y = 0; y < kSize; ++y) {
		for (uint32_t x = 0; x < kSize; ++x) {
			const float wave = 0.5f + 0.5f * std::sin((static_cast<float>(x + y)) * 2.0f * kPi / 16.0f);
			const uint8_t value = static_cast<uint8_t>((0.2f + 0.8f * wave) * 255.0f);
			const size_t index = (static_cast<size_t>(y) * kSize + x) * 4;
			pixels[index + 0] = value;
			pixels[index + 1] = value;
			pixels[index + 2] = value;
			pixels[index + 3] = 255;
		}
	}
	return pixels;
}

std::vector<uint8_t> makeEmissiveTexture() {
	constexpr uint32_t kSize = 64;
	std::vector<uint8_t> pixels(static_cast<size_t>(kSize) * kSize * 4);
	for (uint32_t y = 0; y < kSize; ++y) {
		for (uint32_t x = 0; x < kSize; ++x) {
			const bool warm = ((x / 8) + (y / 8)) % 2 == 0;
			const size_t index = (static_cast<size_t>(y) * kSize + x) * 4;
			pixels[index + 0] = warm ? 255 : 24;
			pixels[index + 1] = warm ? 130 : 80;
			pixels[index + 2] = warm ? 24 : 230;
			pixels[index + 3] = 255;
		}
	}
	return pixels;
}

std::vector<uint8_t> makeMatcapTexture() {
	constexpr uint32_t kSize = 64;
	std::vector<uint8_t> pixels(static_cast<size_t>(kSize) * kSize * 4);
	for (uint32_t y = 0; y < kSize; ++y) {
		for (uint32_t x = 0; x < kSize; ++x) {
			const float px = (static_cast<float>(x) + 0.5f) / static_cast<float>(kSize) * 2.0f - 1.0f;
			const float py = (static_cast<float>(y) + 0.5f) / static_cast<float>(kSize) * 2.0f - 1.0f;
			const float d = std::min(std::sqrt(px * px + py * py), 1.0f);
			const size_t index = (static_cast<size_t>(y) * kSize + x) * 4;
			pixels[index + 0] = static_cast<uint8_t>((0.95f - 0.45f * d) * 255.0f);
			pixels[index + 1] = static_cast<uint8_t>((0.75f - 0.35f * d) * 255.0f);
			pixels[index + 2] = static_cast<uint8_t>((0.35f + 0.55f * d) * 255.0f);
			pixels[index + 3] = 255;
		}
	}
	return pixels;
}

eos::Result<std::vector<eos::render::MaterialHandle>> createMToonCards(eos::render::Renderer& renderer) {
	const std::vector<uint8_t> albedo = {255, 255, 255, 255};
	const std::vector<uint8_t> ramp = makeRampTexture();
	const std::vector<uint8_t> normal = makeNormalTexture();
	const std::vector<uint8_t> occlusion = makeOcclusionTexture();
	const std::vector<uint8_t> emissive = makeEmissiveTexture();
	const std::vector<uint8_t> matcap = makeMatcapTexture();

	std::vector<eos::render::MaterialHandle> handles;
	handles.reserve(9);
	const auto addCard = [&](eos::render::MaterialParameterList parameters,
							 bool normalMap,
							 bool emissiveMap,
							 bool occlusionMap,
							 bool rampMap,
							 bool matcapMap,
							 std::string_view definition) -> eos::Result<void> {
		std::vector<eos::render::TextureLevelView> levels;
		levels.reserve(6);
		std::vector<eos::render::MaterialTexture> textures;
		textures.reserve(6);
		const auto addTexture =
			[&](std::string_view name, const std::vector<uint8_t>& pixels, uint32_t width, uint32_t height, bool srgb) {
				levels.push_back({pixels.data(), width, height});
				textures.push_back({name, std::span<const eos::render::TextureLevelView>(&levels.back(), 1), srgb});
			};

		addTexture("albedoTex", albedo, 1, 1, true);
		if (normalMap)
			addTexture("normalTex", normal, 64, 64, false);
		if (emissiveMap)
			addTexture("emissiveTex", emissive, 64, 64, true);
		if (occlusionMap)
			addTexture("occlusionTex", occlusion, 64, 64, false);
		if (rampMap)
			addTexture("rampTex", ramp, 64, 1, false);
		if (matcapMap)
			addTexture("matcapTex", matcap, 64, 64, true);

		std::vector<eos::render::MaterialSampler> samplers;
		if (rampMap) {
			eos::render::MaterialSampler rampSampler;
			rampSampler.name = "rampSampler";
			rampSampler.addressU = wgpu::AddressMode::ClampToEdge;
			rampSampler.addressV = wgpu::AddressMode::ClampToEdge;
			rampSampler.addressW = wgpu::AddressMode::ClampToEdge;
			rampSampler.magFilter = wgpu::FilterMode::Nearest;
			rampSampler.minFilter = wgpu::FilterMode::Nearest;
			rampSampler.mipmapFilter = wgpu::MipmapFilterMode::Nearest;
			samplers.push_back(rampSampler);
		}

		eos::render::MaterialDesc description;
		description.definition = definition;
		description.baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
		description.parameters = parameters.span();
		description.textures = textures;
		description.samplers = samplers;
		auto handle = renderer.addMaterial(description);
		if (!handle)
			return eos::makeError(handle.error().message, handle.error().code);
		handles.push_back(*handle);
		return {};
	};

	MToonSettings card;
	card.shadeColor = {0.12f, 0.04f, 0.22f, 1.0f};
	card.shadingToony = 1.0f;
	card.rimFresnelPower = 3.0f;
	card.normalScale = 1.0f;
	card.occlusionStrength = 1.0f;

	if (auto result = addCard(mtoonParameters(card), false, false, false, false, false, "lit_mtoon"); !result)
		return eos::makeError(result.error().message, result.error().code);

	card.shadingShift = 0.25f;
	if (auto result = addCard(mtoonParameters(card), false, false, false, false, false, "lit_mtoon"); !result)
		return eos::makeError(result.error().message, result.error().code);

	card.shadingShift = 0.0f;
	card.shadingToony = 0.0f;
	if (auto result = addCard(mtoonParameters(card), false, false, false, false, false, "lit_mtoon"); !result)
		return eos::makeError(result.error().message, result.error().code);

	card = {};
	card.shadeColor = {0.3f, 0.08f, 0.02f, 1.0f};
	card.shadingToony = 1.0f;
	card.nonPhysical = true;
	if (auto result = addCard(mtoonParameters(card), false, false, false, false, false, "lit_mtoon"); !result)
		return eos::makeError(result.error().message, result.error().code);

	// Specular/hair extension card uses the eos-native PBCel definition.
	ToonSettings specular;
	specular.shadeColor = {0.03f, 0.05f, 0.15f, 1.0f};
	specular.shadingToony = 1.0f;
	specular.specularColor = {1.0f, 0.95f, 0.8f, 1.0f};
	specular.specularIntensity = 1.0f;
	specular.specularShininess = 48.0f;
	specular.specularThreshold = 0.5f;
	specular.hairColor = {1.0f, 0.7f, 0.2f, 1.0f};
	specular.hairIntensity = 1.0f;
	specular.hairShift = 16.0f;
	if (auto result = addCard(toonParameters(specular), false, false, false, false, false, "lit_pbcel"); !result)
		return eos::makeError(result.error().message, result.error().code);

	card = {};
	card.shadeColor = {0.02f, 0.12f, 0.14f, 1.0f};
	card.shadingToony = 1.0f;
	card.rimColor = {0.4f, 1.0f, 1.0f, 1.0f};
	card.rimFresnelPower = 2.5f;
	card.rimLift = 0.0f;
	card.rimLightingMix = 0.0f;
	card.matcapColor = {1.0f, 1.0f, 1.0f, 1.0f};
	card.matcapIntensity = 1.0f;
	if (auto result = addCard(mtoonParameters(card), false, false, false, false, true, "lit_mtoon"); !result)
		return eos::makeError(result.error().message, result.error().code);

	card = {};
	card.shadeColor = {0.12f, 0.12f, 0.15f, 1.0f};
	card.shadingToony = 1.0f;
	card.emissive = {1.0f, 0.35f, 0.1f, 1.0f};
	card.occlusionStrength = 0.9f;
	if (auto result = addCard(mtoonParameters(card), false, true, true, false, false, "lit_mtoon"); !result)
		return eos::makeError(result.error().message, result.error().code);

	card = {};
	card.shadeColor = {0.05f, 0.18f, 0.05f, 1.0f};
	card.shadingToony = 1.0f;
	card.normalScale = 2.5f;
	card.keyLightNormalization = true;
	if (auto result = addCard(mtoonParameters(card), true, false, false, false, false, "lit_mtoon"); !result)
		return eos::makeError(result.error().message, result.error().code);

	// Extra card: a mirrored-UV quad with a detail normal map, covering the
	// derived tangent handedness path.
	ToonSettings mirrored;
	mirrored.normalScale = 2.0f;
	mirrored.shadingToony = 0.0f;
	if (auto result = addCard(toonParameters(mirrored), true, false, false, false, false, "lit_pbcel"); !result)
		return eos::makeError(result.error().message, result.error().code);

	return handles;
}

void configureMToonCardsScene(
	eos::render::Scene& scene,
	eos::render::MeshHandle mesh,
	std::span<const eos::render::MaterialHandle> materials,
	eos::render::MeshHandle mirroredMesh) {
	scene.clear();
	scene.camera.position = {0.0f, 0.0f, 7.2f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	scene.camera.fovYRadians = eos::math::radians(45.0f);
	scene.camera.ev100 = 14.0f;
	scene.lights.keyLight().direction = {0.35f, 0.8f, 0.55f};
	scene.lights.keyLight().color = {1.0f, 0.96f, 0.9f};
	scene.lights.keyLight().illuminance = 100000.0f;

	constexpr float kSpacingX = 1.5f;
	constexpr float kSpacingY = 1.3f;
	constexpr float kScale = 0.55f;
	const size_t gridCount = materials.size() > 8 ? 8 : materials.size();
	for (size_t index = 0; index < gridCount; ++index) {
		const uint32_t row = static_cast<uint32_t>(index / 4);
		const uint32_t column = static_cast<uint32_t>(index % 4);
		const eos::render::Entity entity = scene.create();
		const eos::math::Vec3f position{
			(static_cast<float>(column) - 1.5f) * kSpacingX,
			(1.0f - static_cast<float>(row)) * kSpacingY,
			0.0f,
		};
		scene.transforms().setLocal(
			entity,
			eos::math::translationMatrix(position) *
				eos::math::rotationMatrix(eos::math::fromEuler(0.0f, 0.35f * static_cast<float>(index), 0.0f)) *
				eos::math::scaleMatrix({kScale, kScale, kScale}));
		scene.renderables().add(entity, {.mesh = mesh, .material = materials[index]});
	}

	if (materials.size() > 8) {
		const eos::render::Entity entity = scene.create();
		scene.transforms().setLocal(
			entity, eos::math::translationMatrix({-2.25f, -1.55f, 0.0f}) * eos::math::scaleMatrix({1.8f, 1.8f, 1.8f}));
		scene.renderables().add(entity, {.mesh = mirroredMesh, .material = materials[8]});
	}
}

void configureShadowScene(
	eos::render::Scene& scene,
	eos::render::MeshHandle quadMesh,
	eos::render::MeshHandle cubeMesh,
	eos::render::MaterialHandle groundMaterial,
	eos::render::MaterialHandle cubeMaterial,
	eos::render::MaterialHandle alphaMaterial,
	eos::render::MaterialHandle blendedMaterial,
	bool lowSun) {
	scene.clear();
	scene.camera.position = {4.2f, 4.0f, 6.0f};
	scene.camera.target = {0.0f, 0.2f, 0.0f};
	scene.camera.fovYRadians = eos::math::radians(45.0f);
	scene.camera.ev100 = 14.0f;
	// The default scene keeps a mid-height sun so the ground receiver stays in
	// the lit band and cast shadows are visible. The low-sun variant is for the
	// grazing-angle receiver-bias and cascade-depth probe.
	scene.lights.keyLight().direction =
		lowSun ? eos::math::Vec3f{0.88f, 0.18f, 0.44f} : eos::math::Vec3f{0.45f, 0.8f, 0.45f};
	scene.lights.keyLight().color = {1.0f, 0.96f, 0.9f};
	scene.lights.keyLight().illuminance = 100000.0f;

	const auto addEntity =
		[&](eos::render::MeshHandle mesh, eos::render::MaterialHandle material, const eos::math::Mat4f& transform) {
			const eos::render::Entity entity = scene.create();
			scene.transforms().setLocal(entity, transform);
			scene.renderables().add(entity, {.mesh = mesh, .material = material});
		};

	// Large flat ground box.
	addEntity(
		cubeMesh,
		groundMaterial,
		eos::math::translationMatrix({0.0f, -1.05f, 0.0f}) * eos::math::scaleMatrix({9.0f, 0.1f, 9.0f}));

	// Solid caster resting on the ground.
	addEntity(
		cubeMesh,
		cubeMaterial,
		eos::math::translationMatrix({-1.1f, -0.45f, 0.2f}) *
			eos::math::rotationMatrix(eos::math::fromEuler(0.0f, 0.45f, 0.0f)));

	// Character-sized caster close to the camera: 1.6 m tall, standing on the
	// ground. Its long low-sun shadow crosses the foreground and exercises the
	// contact-shadow range that an 8-texel normal offset erased.
	addEntity(
		cubeMesh,
		cubeMaterial,
		eos::math::translationMatrix({1.35f, -0.2f, 1.5f}) * eos::math::scaleMatrix({0.45f, 1.6f, 0.45f}));

	// L-shaped self-shadowing caster.
	addEntity(
		cubeMesh,
		cubeMaterial,
		eos::math::translationMatrix({-2.4f, -0.1f, -1.2f}) * eos::math::scaleMatrix({0.45f, 1.8f, 0.45f}));
	addEntity(
		cubeMesh,
		cubeMaterial,
		eos::math::translationMatrix({-1.85f, 0.7f, -1.2f}) * eos::math::scaleMatrix({1.5f, 0.35f, 0.45f}));

	// Alpha-masked caster floating above the ground.
	addEntity(
		quadMesh,
		alphaMaterial,
		eos::math::translationMatrix({1.0f, 0.55f, -0.2f}) *
			eos::math::rotationMatrix(eos::math::fromEuler(-1.57079632679f, 0.35f, 0.0f)) *
			eos::math::scaleMatrix({1.6f, 1.6f, 1.0f}));

	// Content-driven BLEND plane: visible, but it must not cast an opaque shadow.
	addEntity(
		quadMesh,
		blendedMaterial,
		eos::math::translationMatrix({2.4f, -0.1f, 0.8f}) *
			eos::math::rotationMatrix(eos::math::fromEuler(-0.6f, 0.3f, 0.0f)) *
			eos::math::scaleMatrix({2.0f, 2.0f, 1.0f}));
}

void configureSphereScene(
	eos::render::Scene& scene,
	eos::render::MeshHandle mesh,
	eos::render::MaterialHandle material,
	float illuminance,
	float ambientFraction) {
	scene.clear();
	scene.camera.position = {0.0f, 0.0f, 5.2f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	scene.camera.fovYRadians = eos::math::radians(45.0f);
	scene.camera.ev100 = 14.0f;
	scene.lights.keyLight().direction = {0.35f, 0.8f, 0.55f};
	scene.lights.keyLight().color = {1.0f, 0.96f, 0.9f};
	scene.lights.keyLight().illuminance = illuminance;
	scene.lights.setAmbientFraction(ambientFraction);

	const eos::render::Entity entity = scene.create();
	scene.transforms().setLocal(entity, eos::math::scaleMatrix({1.4f, 1.4f, 1.4f}));
	scene.renderables().add(entity, {.mesh = mesh, .material = material});
}

void configureCubeScene(eos::render::Scene& scene, eos::render::MeshHandle mesh, eos::render::MaterialHandle material) {
	scene.clear();
	scene.camera.position = {1.9f, 1.3f, 2.4f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	scene.camera.fovYRadians = eos::math::radians(60.0f);
	scene.camera.ev100 = 14.0f;
	scene.lights.keyLight().direction = {0.6f, 0.8f, 0.5f};
	scene.lights.keyLight().color = {1.0f, 0.96f, 0.9f};
	scene.lights.keyLight().illuminance = 100000.0f;

	const eos::render::Entity cube = scene.create();
	scene.transforms().setLocal(cube, eos::math::rotationMatrix(eos::math::fromEuler(0.55f, 0.25f, 0.0f)));
	scene.renderables().add(cube, {.mesh = mesh, .material = material});
}

void configureMultiMaterialScene(
	eos::render::Scene& scene,
	eos::render::MeshHandle cubeMesh,
	eos::render::MeshHandle quadMesh,
	eos::render::MaterialHandle opaqueMaterial,
	eos::render::MaterialHandle alphaMaterial) {
	scene.clear();
	scene.camera.position = {5.5f, 4.0f, 7.0f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	scene.camera.fovYRadians = eos::math::radians(45.0f);
	scene.camera.ev100 = 14.0f;
	scene.lights.keyLight().direction = {0.5f, 0.8f, 0.5f};
	scene.lights.keyLight().color = {1.0f, 0.96f, 0.9f};
	scene.lights.keyLight().illuminance = 100000.0f;

	const auto addCube = [&](const eos::math::Vec3f& position, float angle) {
		const eos::render::Entity entity = scene.create();
		scene.transforms().setLocal(
			entity,
			eos::math::translationMatrix(position) *
				eos::math::rotationMatrix(eos::math::fromEuler(0.0f, angle, 0.0f)));
		scene.renderables().add(entity, {.mesh = cubeMesh, .material = opaqueMaterial});
	};
	const auto addQuad = [&](const eos::math::Vec3f& position, float angle) {
		const eos::render::Entity entity = scene.create();
		scene.transforms().setLocal(
			entity,
			eos::math::translationMatrix(position) *
				eos::math::rotationMatrix(eos::math::fromEuler(0.0f, angle, 0.0f)));
		scene.renderables().add(entity, {.mesh = quadMesh, .material = alphaMaterial});
	};

	addCube({-1.6f, 0.0f, 0.8f}, 0.5f);
	addCube({-1.6f, 0.0f, -1.4f}, 0.9f);
	addQuad({1.5f, 0.0f, 0.6f}, -0.35f);
	// Turn this one past 90 degrees so the double-sided back face is visible and
	// exercises both the cull pipeline key and the flipped shading normal.
	addQuad({1.5f, 0.0f, -1.5f}, 2.2f);
}

void configureMultiDefinitionScene(
	eos::render::Scene& scene,
	eos::render::MeshHandle cubeMesh,
	eos::render::MaterialHandle defaultMaterial,
	eos::render::MaterialHandle flatMaterial) {
	scene.clear();
	scene.camera.position = {3.4f, 2.6f, 5.0f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	scene.camera.fovYRadians = eos::math::radians(45.0f);
	scene.camera.ev100 = 14.0f;
	scene.lights.keyLight().direction = {0.5f, 0.8f, 0.5f};
	scene.lights.keyLight().color = {1.0f, 0.96f, 0.9f};
	scene.lights.keyLight().illuminance = 100000.0f;

	const auto addCube = [&](const eos::math::Vec3f& position, float angle, eos::render::MaterialHandle material) {
		const eos::render::Entity entity = scene.create();
		scene.transforms().setLocal(
			entity,
			eos::math::translationMatrix(position) *
				eos::math::rotationMatrix(eos::math::fromEuler(0.0f, angle, 0.0f)));
		scene.renderables().add(entity, {.mesh = cubeMesh, .material = material});
	};

	addCube({-1.1f, 0.0f, 0.0f}, 0.45f, defaultMaterial);
	addCube({1.1f, 0.0f, 0.0f}, -0.45f, flatMaterial);
}

void configureOutlineScene(
	eos::render::Scene& scene,
	eos::render::MeshHandle mesh,
	eos::render::MaterialHandle material,
	bool screenMode) {
	scene.clear();
	scene.camera.position = {0.0f, 0.0f, 5.0f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	scene.camera.fovYRadians = eos::math::radians(45.0f);
	scene.camera.ev100 = 14.0f;
	scene.lights.keyLight().direction = {0.35f, 0.8f, 0.55f};
	scene.lights.keyLight().color = {1.0f, 0.96f, 0.9f};
	scene.lights.keyLight().illuminance = 100000.0f;

	const eos::render::Entity entity = scene.create();
	scene.transforms().setLocal(
		entity,
		eos::math::rotationMatrix(eos::math::fromEuler(0.1f, screenMode ? -0.25f : 0.35f, 0.0f)) *
			eos::math::scaleMatrix({1.5f, 1.5f, 1.5f}));
	scene.renderables().add(entity, {.mesh = mesh, .material = material});
}

void configureOutlineLitScene(
	eos::render::Scene& scene,
	eos::render::MeshHandle mesh,
	eos::render::MaterialHandle unlitMaterial,
	eos::render::MaterialHandle litMaterial) {
	scene.clear();
	scene.camera.position = {0.0f, 0.0f, 6.0f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	scene.camera.fovYRadians = eos::math::radians(45.0f);
	scene.camera.ev100 = 14.0f;
	scene.lights.keyLight().direction = {0.45f, 0.75f, 0.5f};
	scene.lights.keyLight().color = {1.0f, 0.96f, 0.9f};
	scene.lights.keyLight().illuminance = 100000.0f;

	const auto add = [&](eos::render::MaterialHandle material, float x) {
		const eos::render::Entity entity = scene.create();
		scene.transforms().setLocal(
			entity, eos::math::translationMatrix({x, 0.0f, 0.0f}) * eos::math::scaleMatrix({1.25f, 1.25f, 1.25f}));
		scene.renderables().add(entity, {.mesh = mesh, .material = material});
	};
	add(unlitMaterial, -1.15f);
	add(litMaterial, 1.15f);
}

void configureBlendOutlineScene(
	eos::render::Scene& scene,
	eos::render::MeshHandle mesh,
	eos::render::MaterialHandle blendedMaterial,
	eos::render::MaterialHandle zWriteMaterial) {
	scene.clear();
	scene.camera.position = {0.0f, 0.0f, 6.0f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	scene.camera.fovYRadians = eos::math::radians(45.0f);
	scene.camera.ev100 = 14.0f;
	scene.lights.keyLight().direction = {0.35f, 0.75f, 0.55f};
	scene.lights.keyLight().color = {1.0f, 0.96f, 0.9f};
	scene.lights.keyLight().illuminance = 100000.0f;

	const auto add = [&](eos::render::MaterialHandle material, float x) {
		const eos::render::Entity entity = scene.create();
		scene.transforms().setLocal(
			entity, eos::math::translationMatrix({x, 0.0f, 0.0f}) * eos::math::scaleMatrix({1.25f, 1.25f, 1.25f}));
		scene.renderables().add(entity, {.mesh = mesh, .material = material});
	};
	add(blendedMaterial, -1.2f);
	add(zWriteMaterial, 1.2f);
}

void configureEdgeScene(
	eos::render::Scene& scene,
	eos::render::MeshHandle mesh,
	eos::render::MaterialHandle material,
	eos::render::EdgeGroupHandle firstGroup,
	eos::render::EdgeGroupHandle secondGroup) {
	scene.clear();
	scene.camera.position = {0.0f, 0.0f, 5.5f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	scene.camera.fovYRadians = eos::math::radians(45.0f);
	scene.camera.ev100 = 14.0f;
	scene.lights.keyLight().direction = {0.35f, 0.8f, 0.55f};
	scene.lights.keyLight().color = {1.0f, 0.96f, 0.9f};
	scene.lights.keyLight().illuminance = 100000.0f;

	const auto add = [&](float x, float z, float scale, eos::render::EdgeGroupHandle group) {
		const eos::render::Entity entity = scene.create();
		scene.transforms().setLocal(
			entity, eos::math::translationMatrix({x, 0.0f, z}) * eos::math::scaleMatrix({scale, scale, scale}));
		scene.renderables().add(entity, {.mesh = mesh, .material = material, .edgeGroup = group});
	};
	add(-0.38f, 0.08f, 1.15f, firstGroup);
	add(0.38f, 0.0f, 1.15f, secondGroup);
}

void configureEyebrowScene(
	eos::render::Scene& scene,
	eos::render::MeshHandle quadMesh,
	eos::render::MaterialHandle hairMaterial,
	eos::render::MaterialHandle eyebrowMaterial,
	eos::render::MaterialHandle secondOccluderMaterial,
	bool deepSameReference) {
	scene.clear();
	scene.camera.position = {0.0f, 0.0f, 3.4f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	scene.camera.fovYRadians = eos::math::radians(45.0f);
	scene.camera.ev100 = 14.0f;
	scene.lights.keyLight().direction = {0.3f, 0.8f, 0.6f};
	scene.lights.keyLight().color = {1.0f, 0.96f, 0.9f};
	scene.lights.keyLight().illuminance = 100000.0f;

	const eos::render::Entity hair = scene.create();
	scene.transforms().setLocal(
		hair, eos::math::translationMatrix({0.0f, 0.1f, 0.0f}) * eos::math::scaleMatrix({2.4f, 1.5f, 1.0f}));
	scene.renderables().add(hair, {.mesh = quadMesh, .material = hairMaterial, .stencilReference = 2});

	const eos::render::Entity eyebrow = scene.create();
	scene.transforms().setLocal(
		eyebrow, eos::math::translationMatrix({0.25f, -0.22f, -0.02f}) * eos::math::scaleMatrix({0.9f, 0.18f, 1.0f}));
	scene.renderables().add(eyebrow, {.mesh = quadMesh, .material = eyebrowMaterial, .stencilReference = 2});

	// A different stencil reference on a second occluder proves the eyebrow only
	// tests its own character's hair. It sits in front of the pushed eyebrow, so
	// depth alone would let the eyebrow draw; the mismatched stencil blocks it.
	const eos::render::Entity occluder = scene.create();
	scene.transforms().setLocal(
		occluder, eos::math::translationMatrix({0.38f, -0.22f, 0.02f}) * eos::math::scaleMatrix({0.55f, 0.42f, 1.0f}));
	scene.renderables().add(occluder, {.mesh = quadMesh, .material = secondOccluderMaterial, .stencilReference = 3});

	if (deepSameReference) {
		// A deep occluder that shares the eyebrow's stencil reference. Stencil
		// alone would let the eyebrow through, so the depth test must block it.
		const eos::render::Entity deep = scene.create();
		scene.transforms().setLocal(
			deep, eos::math::translationMatrix({-0.05f, -0.20f, 0.18f}) * eos::math::scaleMatrix({0.45f, 0.28f, 1.0f}));
		scene.renderables().add(deep, {.mesh = quadMesh, .material = secondOccluderMaterial, .stencilReference = 2});
	}
}

eos::Result<void> configureDeformScene(eos::render::Renderer& renderer, eos::render::Scene& scene) {
	scene.clear();
	scene.camera.position = {3.1f, 2.5f, 4.8f};
	scene.camera.target = {0.0f, -0.05f, 0.0f};
	scene.camera.fovYRadians = eos::math::radians(45.0f);
	scene.camera.ev100 = 14.0f;
	scene.lights.keyLight().direction = {0.55f, 0.75f, 0.45f};
	scene.lights.keyLight().color = {1.0f, 0.96f, 0.9f};
	scene.lights.keyLight().illuminance = 100000.0f;

	auto cube = makeCubeMesh();
	auto groundMesh = addSampleMesh(renderer, cube);
	if (!groundMesh)
		return eos::makeError(groundMesh.error().message, groundMesh.error().code);
	auto sphere = makeSphereMesh(24, 12);
	std::vector<eos::math::Vec3f> positions;
	std::vector<eos::math::Vec3f> normals;
	std::vector<eos::math::Vec4f> tangents;
	std::vector<eos::math::Vec2f> uvs;
	std::vector<eos::math::Vec3f> outlineNormals;
	std::vector<std::array<uint16_t, 4>> joints;
	std::vector<std::array<uint16_t, 4>> weights;
	positions.reserve(sphere.vertices.size());
	normals.reserve(sphere.vertices.size());
	tangents.reserve(sphere.vertices.size());
	uvs.reserve(sphere.vertices.size());
	outlineNormals.reserve(sphere.vertices.size());
	joints.reserve(sphere.vertices.size());
	weights.reserve(sphere.vertices.size());
	for (const eos::render::Vertex& vertex : sphere.vertices) {
		positions.push_back(vertex.position);
		normals.push_back(vertex.normal);
		tangents.push_back(vertex.tangent);
		uvs.push_back(vertex.uv);
		outlineNormals.push_back(vertex.normal);
		joints.push_back({1, 0, 0, 0});
		weights.push_back({65535, 0, 0, 0});
	}
	const std::vector<eos::math::Vec3f> morphOffsets(positions.size(), {0.55f, 0.0f, 0.0f});
	const std::array<eos::render::MorphTargetDesc, 1> morphTargets = {{{morphOffsets, {}, {}}}};
	const std::array<float, 1> morphWeights = {1.0f};
	eos::render::MeshDesc deformDesc;
	deformDesc.positions = positions;
	deformDesc.normals = normals;
	deformDesc.tangents = tangents;
	deformDesc.uvs = uvs;
	deformDesc.outlineNormals = outlineNormals;
	deformDesc.joints = joints;
	deformDesc.weights = weights;
	deformDesc.morphTargets = morphTargets;
	deformDesc.morphWeights = morphWeights;
	deformDesc.indices = sphere.indices;
	deformDesc.name = "deform_sphere";
	auto deformMesh = renderer.addMesh(deformDesc);
	if (!deformMesh)
		return eos::makeError(deformMesh.error().message, deformMesh.error().code);

	auto skin = renderer.createSkin();
	if (!skin)
		return eos::makeError(skin.error().message, skin.error().code);
	const eos::math::Mat4f jointMatrix = eos::math::translationMatrix({0.0f, 0.2f, 0.0f}) *
										 eos::math::rotationMatrix(eos::math::fromAxisAngle({0.0f, 0.0f, 1.0f}, 0.7f)) *
										 eos::math::scaleMatrix({0.85f, 0.85f, 0.85f});
	const std::array<eos::math::Mat4f, 2> palette = {eos::math::Mat4f::identity(), jointMatrix};
	if (auto result = renderer.setSkinPalette(*skin, palette); !result)
		return result;

	auto edgeGroup = renderer.createEdgeGroup();
	if (!edgeGroup)
		return eos::makeError(edgeGroup.error().message, edgeGroup.error().code);
	if (auto result = renderer.configureEdgeGroup(
			*edgeGroup, {.color = {0.10f, 0.75f, 0.95f, 1.0f}, .width = 0.010f, .threshold = 0.35f});
		!result) {
		return result;
	}

	eos::render::MaterialDesc groundDescription;
	groundDescription.definition = "lit_pbcel";
	groundDescription.baseColor = {0.34f, 0.38f, 0.46f, 1.0f};
	groundDescription.castShadow = false;
	eos::samples::ToonSettings groundSettings;
	groundSettings.shadeColor = {0.12f, 0.14f, 0.18f, 1.0f};
	auto groundParameters = eos::samples::toonParameters(groundSettings);
	groundDescription.parameters = groundParameters.span();
	auto groundMaterial = renderer.addMaterial(groundDescription);
	if (!groundMaterial)
		return eos::makeError(groundMaterial.error().message, groundMaterial.error().code);

	eos::samples::ToonSettings casterSettings;
	casterSettings.shadeColor = {0.20f, 0.08f, 0.10f, 1.0f};
	casterSettings.outlineColor = {0.02f, 0.02f, 0.02f, 1.0f};
	casterSettings.outlineWidth = 0.026f;
	casterSettings.outlineWidthMode = 1.0f;
	auto casterParameters = eos::samples::toonParameters(casterSettings);
	eos::render::MaterialDesc casterDescription;
	casterDescription.definition = "lit_pbcel";
	casterDescription.baseColor = {0.86f, 0.48f, 0.32f, 1.0f};
	casterDescription.parameters = casterParameters.span();
	auto casterMaterial = renderer.addMaterial(casterDescription);
	if (!casterMaterial)
		return eos::makeError(casterMaterial.error().message, casterMaterial.error().code);

	const eos::render::Entity ground = scene.create();
	scene.transforms().setLocal(
		ground, eos::math::translationMatrix({0.0f, -1.0f, 0.0f}) * eos::math::scaleMatrix({8.0f, 0.1f, 8.0f}));
	scene.renderables().add(ground, {.mesh = *groundMesh, .material = *groundMaterial});

	const eos::render::Entity caster = scene.create();
	scene.renderables().add(
		caster,
		{.mesh = *deformMesh,
		 .material = *casterMaterial,
		 .edgeGroup = *edgeGroup,
		 .skin = *skin,
		 .morphWeights = morphWeights});
	return {};
}

} // namespace eos::samples
