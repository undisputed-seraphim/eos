#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "eos/assets/texture.h"
#include "eos/core/error.h"
#include "eos/core/math.h"

namespace eos::assets {

struct MeshVertex {
	eos::math::Vec3f position{};
	eos::math::Vec3f normal{0.0f, 1.0f, 0.0f};
	eos::math::Vec2f uv{};
	// xyz: tangent, w: bitangent sign. Zero xyz means derive from UVs.
	eos::math::Vec4f tangent{0.0f, 0.0f, 0.0f, 1.0f};
	// Object-space normal used for inverted-hull extrusion. Authored custom
	// attributes win; the loader computes a welded fallback when absent.
	eos::math::Vec3f outlineNormal{};
	bool authoredOutlineNormal = false;
	bool hasNormal = false;
	eos::math::Vec4f color{1.0f, 1.0f, 1.0f, 1.0f};
};

struct Mesh {
	std::vector<MeshVertex> vertices;
	std::vector<uint32_t> indices;
	eos::math::AABB bounds = eos::math::AABB::empty();
};

// Welds vertices by quantized position and averages adjacent face normals,
// weighted by the corner angle. Used for inverted-hull outline normals.
[[nodiscard]] std::vector<eos::math::Vec3f>
computeSmoothedNormals(std::span<const eos::math::Vec3f> positions, std::span<const uint32_t> indices);

enum class AlphaMode {
	Opaque,
	Mask,
	Blend,
};

struct Material {
	eos::math::Vec4f baseColor{1.0f, 1.0f, 1.0f, 1.0f};
	eos::math::Vec3f emissive{0.0f, 0.0f, 0.0f};
	uint32_t baseColorTexture = UINT32_MAX;
	uint32_t emissiveTexture = UINT32_MAX;
	uint32_t normalTexture = UINT32_MAX;
	uint32_t occlusionTexture = UINT32_MAX;
	float normalScale = 1.0f;
	float occlusionStrength = 1.0f;
	bool doubleSided = false;
	AlphaMode alphaMode = AlphaMode::Opaque;
	float alphaCutoff = 0.5f;
};

// One drawable primitive instance. A glTF node with a multi-primitive mesh
// produces several RenderNodes that share the node transform.
struct RenderNode {
	eos::math::Mat4f transform = eos::math::Mat4f::identity();
	uint32_t mesh = 0;
	uint32_t material = UINT32_MAX;
	std::string name;
};

struct GltfAsset {
	std::vector<Mesh> meshes;
	std::vector<Material> materials;
	std::vector<Texture> textures;
	std::vector<RenderNode> nodes;
	eos::math::AABB bounds = eos::math::AABB::empty();
};

[[nodiscard]] Result<GltfAsset> loadGltf(std::string_view path);

} // namespace eos::assets
