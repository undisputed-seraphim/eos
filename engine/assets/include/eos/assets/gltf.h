#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "eos/assets/texture.h"
#include "eos/core/error.h"
#include "eos/core/math.h"

namespace eos::assets {

struct MorphTarget {
	// Object-space deltas.
	std::vector<eos::math::Vec3f> positions;
	std::vector<eos::math::Vec3f> normals;
	std::vector<eos::math::Vec3f> tangents;
};

struct Mesh {
	std::vector<eos::math::Vec3f> positions;
	std::vector<eos::math::Vec3f> normals;
	std::vector<eos::math::Vec4f> tangents;
	std::vector<eos::math::Vec2f> uvs;
	std::vector<eos::math::Vec3f> outlineNormals;
	std::vector<eos::math::Vec4f> colors;
	// JOINTS_0/WEIGHTS_0, already converted to the renderer's Uint16x4 and
	// Unorm16x4 streams. The joint values index the owning skin's joint list.
	std::vector<std::array<uint16_t, 4>> joints;
	std::vector<std::array<uint16_t, 4>> weights;
	std::vector<MorphTarget> morphTargets;
	std::vector<float> morphWeights;
	bool hasNormals = false;
	bool authoredOutlineNormals = false;
	std::vector<uint32_t> indices;
	eos::math::AABB bounds = eos::math::AABB::empty();
};

// One glTF skin. joints holds node indices into GltfAsset::nodeHierarchy.
struct Skin {
	std::string name;
	std::vector<uint32_t> joints;
	std::vector<eos::math::Mat4f> inverseBindMatrices;
};

enum class AnimationInterpolation {
	Step,
	Linear,
	CubicSpline,
};

enum class AnimationPath {
	Translation,
	Rotation,
	Scale,
	Weights,
};

struct AnimationSampler {
	std::vector<float> times;
	// TRS values are components-wide; weight values are flat key * weight.
	std::vector<float> values;
	uint32_t components = 0;
	uint32_t weightCount = 0;
	AnimationInterpolation interpolation = AnimationInterpolation::Linear;
};

struct AnimationChannel {
	uint32_t node = UINT32_MAX;
	uint32_t sampler = 0;
	AnimationPath path = AnimationPath::Translation;
};

struct Animation {
	std::string name;
	std::vector<AnimationSampler> samplers;
	std::vector<AnimationChannel> channels;
	float duration = 0.0f;
};

// glTF node hierarchy, retained for joint traversal and future humanoid
// mapping. RenderNode stays flattened per primitive for the renderer.
struct Node {
	std::string name;
	uint32_t parent = UINT32_MAX;
	eos::math::Mat4f local = eos::math::Mat4f::identity();
	eos::math::Mat4f world = eos::math::Mat4f::identity();
};

// Welds vertices by quantized position and averages adjacent face normals,
// weighted by the corner angle. Used for inverted-hull outline normals.
[[nodiscard]] std::vector<eos::math::Vec3f>
computeSmoothedNormals(std::span<const eos::math::Vec3f> positions, std::span<const uint32_t> indices);

// Per-primitive input for edited face normals when the source has no
// `_FACE_NORMAL` attribute. The callback returns one normal per vertex, or an
// empty vector to keep the source normals.
struct FaceNormalInput {
	std::span<const eos::math::Vec3f> positions;
	std::span<const uint32_t> indices;
	uint32_t meshIndex = 0;
	uint32_t primitiveIndex = 0;
	uint32_t materialIndex = UINT32_MAX;
	std::string_view meshName;
	std::string_view materialName;
};

using FaceNormalProvider = eos::Result<std::vector<eos::math::Vec3f>> (*)(void* context, const FaceNormalInput& input);

struct GltfLoadOptions {
	FaceNormalProvider faceNormalProvider = nullptr;
	void* faceNormalContext = nullptr;
};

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
	// UINT32_MAX means the primitive is not skinned.
	uint32_t skin = UINT32_MAX;
	// Node weights override the mesh weights when non-empty.
	std::vector<float> morphWeights;
	std::string name;
};

struct GltfAsset {
	std::vector<Mesh> meshes;
	std::vector<Material> materials;
	std::vector<Texture> textures;
	std::vector<Node> nodeHierarchy;
	std::vector<Skin> skins;
	std::vector<Animation> animations;
	std::vector<RenderNode> nodes;
	eos::math::AABB bounds = eos::math::AABB::empty();
};

[[nodiscard]] Result<GltfAsset> loadGltf(std::string_view path);
[[nodiscard]] Result<GltfAsset> loadGltf(std::string_view path, const GltfLoadOptions& options);

} // namespace eos::assets
