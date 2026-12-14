#include "eos/asset_runtime/instance.h"

#include <algorithm>
#include <map>
#include <utility>

namespace eos::asset_runtime {

Instance::Instance(Instance&& other) noexcept
	: resources(other.resources)
	, root(other.root)
	, nodeEntities(std::move(other.nodeEntities))
	, nodeRenderables(std::move(other.nodeRenderables))
	, skins(std::move(other.skins))
	, skeletonOwners(std::move(other.skeletonOwners))
	, entities(std::move(other.entities))
	, materials(std::move(other.materials))
	, ownedMaterials(std::move(other.ownedMaterials))
	, character(other.character)
	, edgeGroup(other.edgeGroup)
	, humanoid(std::move(other.humanoid))
	, pose(std::move(other.pose))
	, player_(std::move(other.player_))
	, activeClip_(other.activeClip_)
	, bound_(other.bound_)
	, springBones_(std::move(other.springBones_)) {
	other.resources = nullptr;
	other.root = {};
	other.character = {};
	other.edgeGroup = {};
	other.activeClip_ = UINT32_MAX;
}

Instance& Instance::operator=(Instance&& other) noexcept {
	if (this == &other)
		return *this;
	resources = other.resources;
	root = other.root;
	nodeEntities = std::move(other.nodeEntities);
	nodeRenderables = std::move(other.nodeRenderables);
	skins = std::move(other.skins);
	skeletonOwners = std::move(other.skeletonOwners);
	entities = std::move(other.entities);
	materials = std::move(other.materials);
	ownedMaterials = std::move(other.ownedMaterials);
	character = other.character;
	edgeGroup = other.edgeGroup;
	humanoid = std::move(other.humanoid);
	pose = std::move(other.pose);
	player_ = std::move(other.player_);
	activeClip_ = other.activeClip_;
	bound_ = other.bound_;
	springBones_ = std::move(other.springBones_);
	other.resources = nullptr;
	other.root = {};
	other.character = {};
	other.edgeGroup = {};
	other.activeClip_ = UINT32_MAX;
	return *this;
}

Result<void> Instance::applyPose(eos::world::Scene& scene) {
	pose.apply(scene);
	scene.transforms().update();
	return {};
}

Result<void> Instance::applyAnimation(eos::world::Scene& scene, size_t clipIndex, float time) {
	if (resources == nullptr || clipIndex >= resources->animations().size())
		return makeError("glTF animation index is out of range", "eos.asset_runtime");
	if (!pose.bound()) {
		std::vector<eos::world::MorphTargetBase> morphTargets;
		std::map<uint32_t, std::vector<float>> baseWeights;
		for (const RenderTemplate& renderNode : resources->renderNodes()) {
			if (renderNode.node >= nodeRenderables.size())
				continue;
			const size_t count = renderNode.morphWeights.size();
			if (count == 0)
				continue;
			auto& weights = baseWeights[renderNode.node];
			if (weights.size() < count) {
				weights.resize(count, 0.0f);
				for (size_t target = 0; target < count; ++target)
					weights[target] = renderNode.morphWeights[target];
			}
		}
		for (const auto& [node, weights] : baseWeights)
			for (size_t target = 0; target < weights.size(); ++target)
				morphTargets.push_back({node, static_cast<uint32_t>(target), weights[target]});
		pose.bind(scene, nodeEntities, nodeRenderables, morphTargets);
	}
	if (activeClip_ != clipIndex) {
		player_.setClip(resources->animations()[clipIndex]);
		activeClip_ = clipIndex;
	}
	player_.setTime(time);
	const auto samples = player_.sample();
	pose.setClipSamples(samples, player_.weights());
	return applyPose(scene);
}

eos::world::Entity Instance::humanoidBone(std::string_view name) const noexcept { return humanoid.find(name); }

eos::math::Vec3f Instance::headForward(const eos::world::Scene& scene) const noexcept {
	return humanoid.headForward(scene);
}

eos::math::Vec3f Instance::headRight(const eos::world::Scene& scene) const noexcept {
	return humanoid.headRight(scene);
}

namespace {

struct InstanceGuard {
	eos::world::Scene& scene;
	eos::render::Renderer& renderer;
	Instance& instance;
	bool committed = false;
	~InstanceGuard() {
		if (!committed)
			destroyInstance(scene, renderer, instance);
	}
	void commit() noexcept { committed = true; }
};

} // namespace

Result<Instance>
instantiate(eos::world::Scene& scene, const AssetResources& resources, const InstanceOptions& options) {
	eos::render::Renderer* renderer = resources.renderer();
	if (renderer == nullptr)
		return makeError("asset resources have no renderer", "eos.asset_runtime");
	Instance result;
	result.resources = &resources;
	InstanceGuard guard{scene, *renderer, result};

	const auto createEntity = [&]() {
		const eos::world::Entity entity = scene.create();
		result.entities.push_back(entity);
		return entity;
	};

	if (options.edges) {
		auto group = renderer->createEdgeGroup();
		if (!group)
			return makeError(group.error().message, group.error().code);
		result.edgeGroup = *group;
		if (auto configured = renderer->configureEdgeGroup(*group, options.edgeGroup); !configured)
			return makeError(configured.error().message, configured.error().code);
	}
	if (options.character) {
		auto character = renderer->createCharacter();
		if (!character)
			return makeError(character.error().message, character.error().code);
		result.character = *character;
		if (auto configured = renderer->configureCharacter(*character, *options.character); !configured)
			return makeError(configured.error().message, configured.error().code);
	}
	for (const MaterialOverride& overrideDesc : options.materialOverrides) {
		auto handle = renderer->addMaterial(overrideDesc.description);
		if (!handle)
			return makeError(handle.error().message, handle.error().code);
		result.ownedMaterials.push_back(*handle);
	}
	const auto resourceMaterials = resources.materials();
	result.materials.assign(resourceMaterials.begin(), resourceMaterials.end());
	for (const auto handle : result.ownedMaterials)
		result.materials.push_back(handle);

	result.root = createEntity();
	result.nodeEntities.resize(resources.nodes().size());
	result.nodeRenderables.resize(resources.nodes().size());
	for (size_t index = 0; index < resources.nodes().size(); ++index) {
		result.nodeEntities[index] = createEntity();
		scene.transforms().setLocal(result.nodeEntities[index], resources.nodes()[index].local);
	}
	for (size_t index = 0; index < resources.nodes().size(); ++index) {
		const uint32_t parent = resources.nodes()[index].parent;
		const eos::world::Entity parentEntity =
			parent < result.nodeEntities.size() ? result.nodeEntities[parent] : result.root;
		scene.transforms().setParent(result.nodeEntities[index], parentEntity);
	}

	result.humanoid.bones.reserve(resources.humanoidBones().size());
	for (const HumanoidBoneTemplate& bone : resources.humanoidBones()) {
		if (bone.node >= result.nodeEntities.size())
			continue;
		result.humanoid.bones.push_back({bone.name, result.nodeEntities[bone.node]});
		if (bone.name == "head")
			result.humanoid.headEntity = result.nodeEntities[bone.node];
	}
	scene.transforms().update();
	if (result.humanoid.headEntity) {
		result.humanoid.restHeadWorldRotation =
			eos::world::Humanoid::decomposeRotation(scene.transforms().world(result.humanoid.headEntity));
	}

	result.skins.reserve(resources.skins().size());
	result.skeletonOwners.reserve(resources.skins().size());
	for (const SkinTemplate& skin : resources.skins()) {
		auto handle = renderer->createSkin();
		if (!handle)
			return makeError(handle.error().message, handle.error().code);
		result.skins.push_back(*handle);
		if (skin.joints.size() != skin.inverseBindMatrices.size())
			return makeError("glTF skin joint count does not match inverse bind matrices", "eos.asset_runtime");
		std::vector<eos::world::SkinJoint> joints;
		joints.reserve(skin.joints.size());
		for (size_t joint = 0; joint < skin.joints.size(); ++joint) {
			const uint32_t node = skin.joints[joint];
			if (node >= result.nodeEntities.size())
				return makeError("glTF skin references an invalid joint", "eos.asset_runtime");
			joints.push_back({result.nodeEntities[node], skin.inverseBindMatrices[joint]});
		}
		const eos::world::Entity owner = createEntity();
		scene.transforms().setParent(owner, result.root);
		result.skeletonOwners.push_back(owner);
		scene.skeletons().add(owner, *handle, joints);
	}

	const auto overriddenMaterial = [&](eos::world::MaterialHandle source) -> eos::world::MaterialHandle {
		for (size_t index = 0; index < options.materialOverrides.size(); ++index) {
			const size_t sourceIndex = options.materialOverrides[index].sourceMaterial;
			if (sourceIndex < resources.materials().size() && resources.materials()[sourceIndex] == source &&
				index < result.ownedMaterials.size()) {
				return result.ownedMaterials[index];
			}
		}
		return source;
	};

	for (const RenderTemplate& node : resources.renderNodes()) {
		const bool needsSkin = node.skin < result.skins.size();
		eos::world::RenderableDesc desc;
		desc.mesh = node.mesh;
		desc.material = overriddenMaterial(node.material);
		desc.edgeGroup = result.edgeGroup;
		desc.character = result.character;
		desc.skin = needsSkin ? result.skins[node.skin] : eos::world::SkinHandle{};
		desc.morphWeights = node.morphWeights;
		if (auto valid = renderer->validateRenderable(desc); !valid)
			return makeError(valid.error().message, valid.error().code);
		const eos::world::Entity entity = createEntity();
		const uint32_t nodeIndex = node.node;
		if (needsSkin || nodeIndex >= result.nodeEntities.size())
			scene.transforms().setParent(entity, result.root);
		else
			scene.transforms().setParent(entity, result.nodeEntities[nodeIndex]);
		scene.renderables().add(entity, desc);
		if (nodeIndex < result.nodeRenderables.size())
			result.nodeRenderables[nodeIndex].push_back(entity);
	}

	result.springBones_.bind(scene, result.nodeEntities, resources.springBone());
	guard.commit();
	return result;
}

void destroyInstance(eos::world::Scene& scene, eos::render::Renderer& renderer, Instance& instance) {
	for (auto it = instance.entities.rbegin(); it != instance.entities.rend(); ++it)
		scene.destroy(*it);
	for (const auto skin : instance.skins)
		(void)renderer.destroySkin(skin);
	for (const auto material : instance.ownedMaterials)
		(void)renderer.destroyMaterial(material);
	if (instance.character)
		(void)renderer.destroyCharacter(instance.character);
	if (instance.edgeGroup)
		(void)renderer.destroyEdgeGroup(instance.edgeGroup);
	instance.entities.clear();
	instance.root = {};
	instance.nodeEntities.clear();
	instance.nodeRenderables.clear();
	instance.skins.clear();
	instance.skeletonOwners.clear();
	instance.materials.clear();
	instance.ownedMaterials.clear();
	instance.character = {};
	instance.edgeGroup = {};
	instance.humanoid = {};
	instance.resources = nullptr;
	instance.springBones_.clear();
}

} // namespace eos::asset_runtime
