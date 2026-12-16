#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "eos/assets/gltf.h"
#include "eos/core/error.h"
#include "eos/core/math.h"
#include "eos/render/renderer.h"
#include "eos/world/animation.h"
#include "eos/world/handles.h"
#include "eos/world/humanoid.h"
#include "eos/world/pose.h"
#include "eos/world/spring_bone.h"

namespace eos::asset_runtime {

struct NodeTemplate {
	std::string name;
	uint32_t parent = UINT32_MAX;
	eos::math::Mat4f local = eos::math::Mat4f::identity();
};

struct SkinTemplate {
	std::string name;
	std::vector<uint32_t> joints;
	std::vector<eos::math::Mat4f> inverseBindMatrices;
};

struct RenderTemplate {
	std::string name;
	uint32_t node = UINT32_MAX;
	eos::world::MeshHandle mesh{};
	eos::world::MaterialHandle material{};
	uint32_t skin = UINT32_MAX;
	std::vector<float> morphWeights;
};

struct HumanoidBoneTemplate {
	std::string name;
	uint32_t node = UINT32_MAX;
};

// RAII owner of the GPU resources and instance templates for one uploaded
// asset. Movable and intended to be shared via shared_ptr; instances reference
// it and must not outlive it.
class AssetResources {
public:
	AssetResources() = default;
	~AssetResources();
	AssetResources(const AssetResources&) = delete;
	AssetResources& operator=(const AssetResources&) = delete;
	AssetResources(AssetResources&& other) noexcept;
	AssetResources& operator=(AssetResources&& other) noexcept;

	void release() noexcept;

	[[nodiscard]] eos::render::Renderer* renderer() const noexcept { return renderer_; }
	[[nodiscard]] std::span<const eos::world::MeshHandle> meshes() const noexcept { return meshes_; }
	[[nodiscard]] std::span<const eos::world::MaterialHandle> materials() const noexcept { return materials_; }
	[[nodiscard]] std::span<const eos::world::TextureHandle> textures() const noexcept { return textures_; }
	[[nodiscard]] const eos::world::MaterialHandle& defaultMaterial() const noexcept { return defaultMaterial_; }
	[[nodiscard]] const std::vector<NodeTemplate>& nodes() const noexcept { return nodes_; }
	[[nodiscard]] const std::vector<SkinTemplate>& skins() const noexcept { return skins_; }
	[[nodiscard]] const std::vector<RenderTemplate>& renderNodes() const noexcept { return renderNodes_; }
	// Base morph-target weights derived once from render templates at upload.
	[[nodiscard]] std::span<const eos::world::MorphTargetBase> morphTargets() const noexcept { return morphTargets_; }
	[[nodiscard]] const std::vector<eos::world::AnimationClip>& animations() const noexcept { return animations_; }
	[[nodiscard]] const std::vector<HumanoidBoneTemplate>& humanoidBones() const noexcept { return humanoidBones_; }
	[[nodiscard]] uint32_t headNode() const noexcept { return headNode_; }
	[[nodiscard]] const eos::world::SpringBone& springBone() const noexcept { return springBone_; }
	[[nodiscard]] bool vrm() const noexcept { return vrm_; }
	[[nodiscard]] const eos::math::AABB& bounds() const noexcept { return bounds_; }

private:
	friend Result<AssetResources> upload(eos::render::Renderer& renderer, const eos::assets::GltfAsset& asset);

	eos::render::Renderer* renderer_ = nullptr;
	std::vector<eos::world::MeshHandle> meshes_;
	std::vector<eos::world::MaterialHandle> materials_;
	std::vector<eos::world::TextureHandle> textures_;
	eos::world::MaterialHandle defaultMaterial_{};
	std::vector<NodeTemplate> nodes_;
	std::vector<SkinTemplate> skins_;
	std::vector<RenderTemplate> renderNodes_;
	std::vector<eos::world::MorphTargetBase> morphTargets_;
	std::vector<eos::world::AnimationClip> animations_;
	std::vector<HumanoidBoneTemplate> humanoidBones_;
	uint32_t headNode_ = UINT32_MAX;
	eos::world::SpringBone springBone_;
	eos::math::AABB bounds_ = eos::math::AABB::empty();
	bool vrm_ = false;
};

// VRM renderQueueOffsetNumber range clamp. Opaque and mask materials ignore
// the offset; blend uses -9..0 and blend-with-Z-write uses 0..+9.
[[nodiscard]] int32_t
vrmQueueOffset(eos::assets::AlphaMode alphaMode, bool transparentWithZWrite, int32_t renderQueueOffsetNumber) noexcept;

// Uploads meshes, materials and textures once and records the templates needed
// to instantiate the asset many times. Failure rolls back every handle created
// so far through AssetResources' destructor.
[[nodiscard]] Result<AssetResources> upload(eos::render::Renderer& renderer, const eos::assets::GltfAsset& asset);

} // namespace eos::asset_runtime
