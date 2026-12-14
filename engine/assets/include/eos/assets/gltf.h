#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "eos/assets/texture.h"
#include "eos/core/animation.h"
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
	std::vector<eos::math::Vec2f> uv1s;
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

using eos::AnimationChannel;
using eos::AnimationClip;
using eos::AnimationInterpolation;
using eos::AnimationPath;
using eos::AnimationSampler;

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

struct TextureTransform {
	eos::math::Vec2f offset{0.0f, 0.0f};
	float rotation = 0.0f;
	eos::math::Vec2f scale{1.0f, 1.0f};
};

// One texture reference with its UV set and optional KHR_texture_transform.
struct TextureSlot {
	uint32_t texture = UINT32_MAX;
	uint32_t texCoord = 0;
	TextureTransform transform{};
};

enum class OutlineWidthMode {
	None,
	WorldCoordinates,
	ScreenCoordinates,
};

// VRMC_materials_mtoon 1.0 fields. Material-level glTF values (base colour,
// normal/emissive/occlusion maps, alpha mode, double sided) stay on Material.
struct MToonMaterial {
	bool present = false;
	bool transparentWithZWrite = false;
	int32_t renderQueueOffsetNumber = 0;
	eos::math::Vec4f baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};
	eos::math::Vec4f shadeColorFactor{0.0f, 0.0f, 0.0f, 1.0f};
	float shadingShiftFactor = 0.0f;
	float shadingShiftTextureScale = 1.0f;
	float shadingToonyFactor = 0.9f;
	float giEqualizationFactor = 0.9f;
	eos::math::Vec4f matcapFactor{1.0f, 1.0f, 1.0f, 1.0f};
	eos::math::Vec4f parametricRimColorFactor{0.0f, 0.0f, 0.0f, 1.0f};
	float parametricRimFresnelPowerFactor = 5.0f;
	float parametricRimLiftFactor = 0.0f;
	float rimLightingMixFactor = 1.0f;
	eos::math::Vec4f outlineColorFactor{0.0f, 0.0f, 0.0f, 1.0f};
	float outlineWidthFactor = 0.0f;
	OutlineWidthMode outlineWidthMode = OutlineWidthMode::None;
	float outlineLightingMixFactor = 1.0f;
	float uvAnimationScrollXSpeedFactor = 0.0f;
	float uvAnimationScrollYSpeedFactor = 0.0f;
	float uvAnimationRotationSpeedFactor = 0.0f;
	TextureSlot shadeMultiplyTexture;
	TextureSlot shadingShiftTexture;
	TextureSlot matcapTexture;
	TextureSlot rimMultiplyTexture;
	TextureSlot outlineWidthMultiplyTexture;
	TextureSlot uvAnimationMaskTexture;
};

struct Material {
	eos::math::Vec4f baseColor{1.0f, 1.0f, 1.0f, 1.0f};
	eos::math::Vec3f emissive{0.0f, 0.0f, 0.0f};
	uint32_t baseColorTexture = UINT32_MAX;
	uint32_t emissiveTexture = UINT32_MAX;
	uint32_t normalTexture = UINT32_MAX;
	uint32_t occlusionTexture = UINT32_MAX;
	TextureSlot baseColorSlot;
	TextureSlot emissiveSlot;
	TextureSlot normalSlot;
	TextureSlot occlusionSlot;
	float normalScale = 1.0f;
	float occlusionStrength = 1.0f;
	bool doubleSided = false;
	bool unlit = false;
	AlphaMode alphaMode = AlphaMode::Opaque;
	float alphaCutoff = 0.5f;
	MToonMaterial mtoon;
};

// One drawable primitive instance. A glTF node with a multi-primitive mesh
// produces several RenderNodes that share the node transform.
struct RenderNode {
	eos::math::Mat4f transform = eos::math::Mat4f::identity();
	uint32_t node = UINT32_MAX;
	uint32_t mesh = 0;
	uint32_t material = UINT32_MAX;
	// UINT32_MAX means the primitive is not skinned.
	uint32_t skin = UINT32_MAX;
	// Node weights override the mesh weights when non-empty.
	std::vector<float> morphWeights;
	std::string name;
};

struct VrmMeta {
	std::string name;
	std::vector<std::string> authors;
	std::string licenseUrl;
	std::string avatarPermission;
	std::string commercialUsage;
	std::string modification;
	bool allowRedistribution = false;
};

struct VrmHumanBone {
	std::string name;
	uint32_t node = UINT32_MAX;
};

struct VrmHumanoid {
	std::vector<VrmHumanBone> bones;

	[[nodiscard]] uint32_t find(std::string_view name) const noexcept {
		for (const VrmHumanBone& bone : bones)
			if (bone.name == name)
				return bone.node;
		return UINT32_MAX;
	}
};

enum class VrmColliderShape {
	Sphere,
	Capsule,
};

struct VrmSpringCollider {
	uint32_t node = UINT32_MAX;
	VrmColliderShape shape = VrmColliderShape::Sphere;
	eos::math::Vec3f offset{};
	eos::math::Vec3f tail{};
	float radius = 0.0f;
};

struct VrmSpringColliderGroup {
	std::vector<uint32_t> colliders;
};

struct VrmSpringJoint {
	uint32_t node = UINT32_MAX;
	float hitRadius = 0.0f;
	float stiffness = 1.0f;
	float gravityPower = 0.0f;
	eos::math::Vec3f gravityDir{0.0f, -1.0f, 0.0f};
	float dragForce = 0.5f;
};

struct VrmSpring {
	std::string name;
	uint32_t center = UINT32_MAX;
	std::vector<uint32_t> colliderGroups;
	std::vector<VrmSpringJoint> joints;
};

struct VrmSpringBone {
	std::vector<VrmSpringCollider> colliders;
	std::vector<VrmSpringColliderGroup> colliderGroups;
	std::vector<VrmSpring> springs;
};

struct VrmData {
	bool present = false;
	std::string specVersion;
	VrmMeta meta;
	VrmHumanoid humanoid;
	VrmSpringBone springBone;
};

struct GltfAsset {
	std::vector<Mesh> meshes;
	std::vector<Material> materials;
	std::vector<Texture> textures;
	std::vector<Node> nodeHierarchy;
	std::vector<Skin> skins;
	std::vector<AnimationClip> animations;
	std::vector<RenderNode> nodes;
	VrmData vrm;
	eos::math::AABB bounds = eos::math::AABB::empty();
};

[[nodiscard]] Result<GltfAsset> loadGltf(std::string_view path);
[[nodiscard]] Result<GltfAsset> loadGltf(std::string_view path, const GltfLoadOptions& options);

} // namespace eos::assets
