#include "sample_content.h"

#include <array>

#include "lit_default_material.h"
#include "lit_flat_material.h"
#include "lit_output_material.h"
#include "lit_prepass_material.h"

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

constexpr MaterialPack kMaterialPacks[] = {
	{"lit_default", eos::generated::kLitDefaultMaterialJson},
	{"lit_flat", eos::generated::kLitFlatMaterialJson},
};

} // namespace

MaterialAssets materialAssets() {
	return {
		kMaterialPacks,
		eos::generated::kLitOutputMaterialJson,
		eos::generated::kLitPrepassMaterialJson,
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

void configureCubeScene(eos::render::Scene& scene, uint32_t mesh, uint32_t material) {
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
	uint32_t cubeMesh,
	uint32_t quadMesh,
	uint32_t opaqueMaterial,
	uint32_t alphaMaterial) {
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
	uint32_t cubeMesh,
	uint32_t defaultMaterial,
	uint32_t flatMaterial) {
	scene.clear();
	scene.camera.position = {3.4f, 2.6f, 5.0f};
	scene.camera.target = {0.0f, 0.0f, 0.0f};
	scene.camera.fovYRadians = eos::math::radians(45.0f);
	scene.camera.ev100 = 14.0f;
	scene.lights.keyLight().direction = {0.5f, 0.8f, 0.5f};
	scene.lights.keyLight().color = {1.0f, 0.96f, 0.9f};
	scene.lights.keyLight().illuminance = 100000.0f;

	const auto addCube = [&](const eos::math::Vec3f& position, float angle, uint32_t material) {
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

} // namespace eos::samples
