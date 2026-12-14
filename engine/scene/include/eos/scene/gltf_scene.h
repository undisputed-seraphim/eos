#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "eos/assets/gltf.h"
#include "eos/core/error.h"
#include "eos/render/animation.h"
#include "eos/render/renderer.h"
#include "eos/render/scene.h"
#include "eos/scene/spring_bone.h"

namespace eos::scene {

struct GltfInstantiateOptions {
	float ev100 = 14.0f;
	// Allocate one screen-space edge group per character and attach it to every
	// primitive. No group is allocated when false.
	bool edges = false;
	eos::render::EdgeGroupDesc edgeGroup{};
};

// One instantiated glTF/VRM asset. Top-level nodes hang off root, rigid
// primitives are children of their node entity, and skinned primitives follow
// their joint entities. Animation clips are the engine clip type directly.
struct GltfScene {
	eos::render::Scene scene;
	eos::render::View view;
	eos::render::Entity root{};
	std::vector<eos::render::Entity> nodeEntities;
	std::vector<std::vector<eos::render::Entity>> nodeRenderables;
	std::vector<eos::AnimationClip> animations;
	std::vector<std::pair<std::string, eos::render::Entity>> humanoidBones;
	// Allocated only when GltfInstantiateOptions::edges is true.
	eos::render::EdgeGroupHandle edgeGroup{};
	// True when the source carried VRMC_vrm.
	bool vrm = false;

	// Applies node TRS and morph-weight channels at a fixed clip time. The
	// authored local pose is captured on first use.
	eos::Result<void> applyAnimation(size_t clipIndex, float time);

	[[nodiscard]] eos::render::Entity humanoidBone(std::string_view name) const noexcept;
	// Head-bone world axes relative to the captured rest world rotation. VRM 1.0
	// faces +Z; anatomical right is -X (left is +X). Returns the identity axes
	// when no head bone is mapped. Reads cached world transforms; callers that
	// changed transforms should update the scene first.
	[[nodiscard]] eos::math::Vec3f headForward() const;
	[[nodiscard]] eos::math::Vec3f headRight() const;

	void stepSpringBones(float deltaSeconds) { springBones_.step(scene, deltaSeconds); }
	[[nodiscard]] bool hasSpringBones() const noexcept { return !springBones_.empty(); }

private:
	friend eos::Result<GltfScene> instantiateGltf(
		eos::render::Renderer& renderer,
		const eos::assets::GltfAsset& asset,
		const GltfInstantiateOptions& options);

	eos::render::AnimationPlayer player_;
	size_t activeClip_ = UINT32_MAX;
	bool bound_ = false;
	eos::render::Entity headEntity_{};
	eos::math::Quat headRestWorldRotation_ = eos::math::Quat::identity();
	SpringBoneSolver springBones_;
};

// VRM renderQueueOffsetNumber range clamp. Opaque and mask materials ignore
// the offset; blend uses -9..0 and blend-with-Z-write uses 0..+9.
[[nodiscard]] int32_t
vrmQueueOffset(eos::assets::AlphaMode alphaMode, bool transparentWithZWrite, int32_t renderQueueOffsetNumber) noexcept;

[[nodiscard]] eos::Result<GltfScene>
instantiateGltf(eos::render::Renderer& renderer, const eos::assets::GltfAsset& asset, float ev100);
[[nodiscard]] eos::Result<GltfScene> instantiateGltf(
	eos::render::Renderer& renderer,
	const eos::assets::GltfAsset& asset,
	const GltfInstantiateOptions& options);

} // namespace eos::scene
