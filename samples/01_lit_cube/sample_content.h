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
	std::string_view shadowJson;
	std::string_view edgeJson;
	std::string_view edgeMaskJson;
};

[[nodiscard]] MaterialAssets materialAssets();

// Unit cube with per-face normals and UVs.
[[nodiscard]] MeshData makeCubeMesh();

// Unit quad in the XY plane facing +Z.
[[nodiscard]] MeshData makeQuadMesh();

// Quad with U mirrored, for tangent-handedness coverage.
[[nodiscard]] MeshData makeMirroredQuadMesh();

// UV sphere with smooth normals, used by the toon shading cards.
[[nodiscard]] MeshData makeSphereMesh(uint32_t segments = 32, uint32_t rings = 16);

// Uploads a MeshData through the streamed MeshDesc path. Outline normals fall
// back to the shading normals so inverted-hull tests have data in stream 3.
[[nodiscard]] eos::Result<eos::render::MeshHandle> addSampleMesh(eos::render::Renderer& renderer, const MeshData& mesh);

// 16x16 grayscale checker, RGBA8.
[[nodiscard]] std::vector<uint8_t> makeCheckerTexture();

// 16x16 checker with alpha holes for the alpha-mask material.
[[nodiscard]] std::vector<uint8_t> makeAlphaCheckerTexture();

// 16x16 horizontal alpha gradient for a blended (non-casting) plane.
[[nodiscard]] std::vector<uint8_t> makeGradientAlphaTexture();

// Toon map/ramp card textures.
[[nodiscard]] std::vector<uint8_t> makeRampTexture();
[[nodiscard]] std::vector<uint8_t> makeNormalTexture();
[[nodiscard]] std::vector<uint8_t> makeOcclusionTexture();
[[nodiscard]] std::vector<uint8_t> makeEmissiveTexture();
[[nodiscard]] std::vector<uint8_t> makeMatcapTexture();

// Creates the MToon parameter cards. The renderer must already be initialized
// and have loaded the lit_mtoon definition.
[[nodiscard]] eos::Result<std::vector<eos::render::MaterialHandle>> createMToonCards(eos::render::Renderer& renderer);

// Arranges the card materials in a 4x2 grid for capture.
void configureMToonCardsScene(
	eos::render::Scene& scene,
	eos::render::MeshHandle mesh,
	std::span<const eos::render::MaterialHandle> materials,
	eos::render::MeshHandle mirroredMesh);

// A single centred sphere, used by the key-light normalization test.
void configureSphereScene(
	eos::render::Scene& scene,
	eos::render::MeshHandle mesh,
	eos::render::MaterialHandle material,
	float illuminance = 100000.0f,
	float ambientFraction = 0.05f);

// Ground plane, a solid caster and an alpha-masked caster, used by the shadow
// goldens.
void configureShadowScene(
	eos::render::Scene& scene,
	eos::render::MeshHandle quadMesh,
	eos::render::MeshHandle cubeMesh,
	eos::render::MaterialHandle groundMaterial,
	eos::render::MaterialHandle cubeMaterial,
	eos::render::MaterialHandle alphaMaterial,
	eos::render::MaterialHandle blendedMaterial,
	bool lowSun = false);

// Builds the lit-cube demo scene (fixed camera/light, one rotated cube).
void configureCubeScene(eos::render::Scene& scene, eos::render::MeshHandle mesh, eos::render::MaterialHandle material);

// Builds a two-mesh, two-material scene: opaque instanced cubes and a
// double-sided alpha-masked quad.
void configureMultiMaterialScene(
	eos::render::Scene& scene,
	eos::render::MeshHandle cubeMesh,
	eos::render::MeshHandle quadMesh,
	eos::render::MaterialHandle opaqueMaterial,
	eos::render::MaterialHandle alphaMaterial);

// Builds a two-cube scene that uses two distinct material definitions.
void configureMultiDefinitionScene(
	eos::render::Scene& scene,
	eos::render::MeshHandle cubeMesh,
	eos::render::MaterialHandle defaultMaterial,
	eos::render::MaterialHandle flatMaterial);

// Inverted-hull test: one sphere. screenMode selects clip-space extrusion.
void configureOutlineScene(
	eos::render::Scene& scene,
	eos::render::MeshHandle mesh,
	eos::render::MaterialHandle material,
	bool screenMode);

// Lit-outline test: two spheres with outlineLightingMix 0 and 1.
void configureOutlineLitScene(
	eos::render::Scene& scene,
	eos::render::MeshHandle mesh,
	eos::render::MaterialHandle unlitMaterial,
	eos::render::MaterialHandle litMaterial);

// Blended-outline test: left sphere is BLEND without depth write, right sphere
// is transparentWithZWrite. Both use screen-space outlines.
void configureBlendOutlineScene(
	eos::render::Scene& scene,
	eos::render::MeshHandle mesh,
	eos::render::MaterialHandle blendedMaterial,
	eos::render::MaterialHandle zWriteMaterial);

// Screen-space edge test: two overlapping cubes with different edge groups.
void configureEdgeScene(
	eos::render::Scene& scene,
	eos::render::MeshHandle mesh,
	eos::render::MaterialHandle material,
	eos::render::EdgeGroupHandle firstGroup,
	eos::render::EdgeGroupHandle secondGroup);

// One visibly skinned and morphed sphere with an inverted-hull outline, an
// edge group and a ground shadow receiver.
[[nodiscard]] eos::Result<void> configureDeformScene(eos::render::Renderer& renderer, eos::render::Scene& scene);

// Stencil layering test: a large hair quad writes stencil, a small eyebrow quad
// behind it draws only through the eyebrow pass.
void configureEyebrowScene(
	eos::render::Scene& scene,
	eos::render::MeshHandle quadMesh,
	eos::render::MaterialHandle hairMaterial,
	eos::render::MaterialHandle eyebrowMaterial,
	eos::render::MaterialHandle secondOccluderMaterial,
	bool deepSameReference = false);

} // namespace eos::samples
