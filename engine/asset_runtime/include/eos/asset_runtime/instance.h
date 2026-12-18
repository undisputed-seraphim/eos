#pragma once

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "eos/asset_runtime/asset_resources.h"
#include "eos/core/error.h"
#include "eos/core/math.h"
#include "eos/render/renderer.h"
#include "eos/world/animation.h"
#include "eos/world/handles.h"
#include "eos/world/humanoid.h"
#include "eos/world/pose.h"
#include "eos/world/scene.h"
#include "eos/world/spring_bone.h"

namespace eos::asset_runtime {

struct MaterialOverride {
	uint32_t sourceMaterial = 0;
	eos::render::MaterialDesc description;
};

struct InstanceOptions {
	// Allocate one screen-space edge group for this instance and attach it to
	// every primitive. No group is allocated when false.
	bool edges = false;
	eos::render::EdgeGroupDesc edgeGroup{};
	// Create a per-instance character record next to the edge group.
	std::optional<eos::render::CharacterDesc> character;
	// Optional per-instance material clones keyed by the asset material index.
	std::vector<MaterialOverride> materialOverrides;
};

// One instantiated character/asset inside a shared world::Scene. The instance
// owns its entities, skins, optional character and edge group, animation pose
// and spring-bone state; GPU asset data stays shared in AssetResources.
class Instance : private eos::world::ExpressionMaterialBinder {
public:
	Instance() = default;
	~Instance();
	Instance(const Instance&) = delete;
	Instance& operator=(const Instance&) = delete;
	Instance(Instance&& other) noexcept;
	Instance& operator=(Instance&& other) noexcept;

	[[nodiscard]] const AssetResources* resources() const noexcept { return resources_.get(); }
	// Explicit early destruction; the destructor calls this automatically.
	void release() noexcept;
	eos::world::Entity root{};
	std::vector<eos::world::Entity> nodeEntities;
	std::vector<std::vector<eos::world::Entity>> nodeRenderables;
	std::vector<eos::world::SkinHandle> skins;
	std::vector<eos::world::Entity> skeletonOwners;
	// Every entity created for this instance, in creation order.
	std::vector<eos::world::Entity> entities;
	std::vector<eos::world::MaterialHandle> materials;
	// Materials created only for this instance (A6 expression binds later).
	std::vector<eos::world::MaterialHandle> ownedMaterials;
	eos::world::CharacterHandle character{};
	eos::world::EdgeGroupHandle edgeGroup{};
	eos::world::Humanoid humanoid;
	eos::world::InstancePose pose;

	// Applies an animation clip into the clip source of the instance pose and
	// writes the resulting local TRS and morph weights.
	eos::Result<void> applyAnimation(eos::world::Scene& scene, size_t clipIndex, float time);
	// Samples a clip into the instance pose without touching the scene. Batch
	// playback uses this on the job system, one job per instance.
	eos::Result<void> sampleAnimation(size_t clipIndex, float time);
	eos::Result<void> applyPose(eos::world::Scene& scene);

	[[nodiscard]] eos::world::Entity humanoidBone(std::string_view name) const noexcept;
	[[nodiscard]] eos::math::Vec3f headForward(const eos::world::Scene& scene) const noexcept;
	[[nodiscard]] eos::math::Vec3f headRight(const eos::world::Scene& scene) const noexcept;

	void stepSpringBones(eos::world::Scene& scene, float deltaSeconds) { springBones_.step(scene, deltaSeconds); }
	[[nodiscard]] bool hasSpringBones() const noexcept { return !springBones_.empty(); }

private:
	eos::Result<void> applyMaterialColor(const eos::world::ResolvedMaterialColorBinding& binding) override;
	eos::Result<void>
	applyMaterialTextureTransform(const eos::world::ResolvedMaterialTextureTransformBinding& binding) override;
	eos::Result<uint32_t> resolveMaterialColorTarget(const eos::world::ResolvedMaterialColorBinding& binding) override;
	eos::Result<uint32_t>
	resolveMaterialTextureTransformTarget(const eos::world::ResolvedMaterialTextureTransformBinding& binding) override;
	eos::Result<eos::world::MaterialHandle> expressionMaterialHandle(uint32_t sourceIndex);
	[[nodiscard]] bool materialOverrideExists(uint32_t sourceIndex) const noexcept;
	struct ColorTarget {
		uint32_t sourceMaterial = UINT32_MAX;
		eos::world::MaterialHandle sourceHandle{};
		eos::world::MaterialHandle handle{};
		eos::render::MaterialParameterAddress address;
		eos::math::Vec4f baseColor{1.0f, 1.0f, 1.0f, 1.0f};
		eos::math::Vec4f lastColor{1.0f, 1.0f, 1.0f, 1.0f};
		bool hasLastColor = false;
	};
	struct TransformTarget {
		struct Parameter {
			eos::render::MaterialParameterAddress address;
			eos::math::Vec4f base{1.0f, 1.0f, 1.0f, 1.0f};
			eos::math::Vec4f last{1.0f, 1.0f, 1.0f, 1.0f};
			bool present = false;
			bool hasLast = false;
		};
		uint32_t sourceMaterial = UINT32_MAX;
		eos::world::MaterialHandle sourceHandle{};
		eos::world::MaterialHandle handle{};
		Parameter uv;
		Parameter rotation;
	};

	friend Result<Instance> instantiate(
		eos::world::Scene& scene,
		std::shared_ptr<const AssetResources> resources,
		const InstanceOptions& options);

	eos::world::Scene* scene_ = nullptr;
	eos::render::Renderer* renderer_ = nullptr;
	std::shared_ptr<const AssetResources> resources_;
	std::vector<std::pair<uint32_t, eos::world::MaterialHandle>> materialOverrides_;
	std::vector<ColorTarget> colorTargets_;
	std::vector<TransformTarget> transformTargets_;
	std::map<std::pair<uint32_t, std::string>, uint32_t> colorTargetIndex_;
	std::map<std::tuple<uint32_t, std::string, std::string>, uint32_t> transformTargetIndex_;
	eos::world::AnimationPlayer player_;
	size_t activeClip_ = UINT32_MAX;
	bool bound_ = false;
	eos::world::SpringBoneSolver springBones_;
};

[[nodiscard]] Result<Instance> instantiate(
	eos::world::Scene& scene,
	std::shared_ptr<const AssetResources> resources,
	const InstanceOptions& options = {});

void destroyInstance(eos::world::Scene& scene, eos::render::Renderer& renderer, Instance& instance);

// Native builds sample clips and step spring bones on the job system (one job
// per instance); wasm stays on the inline single-thread fallback.
void sampleAnimations(eos::world::Scene& scene, std::span<Instance*> instances, size_t clipIndex, float time);
void stepSpringBones(eos::world::Scene& scene, std::span<Instance*> instances, float deltaSeconds);

} // namespace eos::asset_runtime
