#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "eos/core/math.h"
#include "eos/render/renderer.h"
#include "eos/render/scene.h"

namespace eos::samples {

struct MeshData {
	std::vector<eos::render::Vertex> vertices;
	std::vector<uint32_t> indices;
};

struct MaterialPack {
	std::string_view name;
	std::string_view json;
};

struct MaterialAssets {
	std::span<const MaterialPack> materialPacks;
	std::string_view outputJson;
	std::string_view prepassJson;
};

[[nodiscard]] MaterialAssets materialAssets();

// Unit cube with per-face normals and UVs.
[[nodiscard]] MeshData makeCubeMesh();

// Unit quad in the XY plane facing +Z.
[[nodiscard]] MeshData makeQuadMesh();

// 16x16 grayscale checker, RGBA8.
[[nodiscard]] std::vector<uint8_t> makeCheckerTexture();

// 16x16 checker with alpha holes for the alpha-mask material.
[[nodiscard]] std::vector<uint8_t> makeAlphaCheckerTexture();

// Builds the lit-cube demo scene (fixed camera/light, one rotated cube).
void configureCubeScene(eos::render::Scene& scene, uint32_t mesh, uint32_t material);

// Builds a two-mesh, two-material scene: opaque instanced cubes and a
// double-sided alpha-masked quad.
void configureMultiMaterialScene(
	eos::render::Scene& scene,
	uint32_t cubeMesh,
	uint32_t quadMesh,
	uint32_t opaqueMaterial,
	uint32_t alphaMaterial);

// Builds a two-cube scene that uses two distinct material definitions.
void configureMultiDefinitionScene(
	eos::render::Scene& scene,
	uint32_t cubeMesh,
	uint32_t defaultMaterial,
	uint32_t flatMaterial);

} // namespace eos::samples
