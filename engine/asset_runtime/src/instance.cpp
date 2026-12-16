#include "eos/asset_runtime/instance.h"

#include <algorithm>
#include <map>
#include <utility>

namespace eos::asset_runtime {
namespace {

std::vector<eos::world::MorphTargetBase> collectMorphTargets(const AssetResources& resources, size_t nodeCount) {
	std::vector<eos::world::MorphTargetBase> morphTargets;
	std::map<uint32_t, std::vector<float>> baseWeights;
	for (const RenderTemplate& renderNode : resources.renderNodes()) {
		if (renderNode.node >= nodeCount)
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
	return morphTargets;
}

} // namespace

Instance::~Instance() { release(); }

Instance::Instance(Instance&& other) noexcept
	: root(other.root)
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
	, scene_(other.scene_)
	, renderer_(other.renderer_)
	, resources_(std::move(other.resources_))
	, materialOverrides_(std::move(other.materialOverrides_))
	, baseMaterialParameters_(std::move(other.baseMaterialParameters_))
	, cachedParameters_(std::move(other.cachedParameters_))
	, player_(std::move(other.player_))
	, activeClip_(other.activeClip_)
	, bound_(other.bound_)
	, springBones_(std::move(other.springBones_)) {
	other.scene_ = nullptr;
	other.renderer_ = nullptr;
	other.root = {};
	other.character = {};
	other.edgeGroup = {};
	other.activeClip_ = UINT32_MAX;
}

Instance& Instance::operator=(Instance&& other) noexcept {
	if (this == &other)
		return *this;
	release();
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
	scene_ = other.scene_;
	renderer_ = other.renderer_;
	resources_ = std::move(other.resources_);
	materialOverrides_ = std::move(other.materialOverrides_);
	baseMaterialParameters_ = std::move(other.baseMaterialParameters_);
	cachedParameters_ = std::move(other.cachedParameters_);
	player_ = std::move(other.player_);
	activeClip_ = other.activeClip_;
	bound_ = other.bound_;
	springBones_ = std::move(other.springBones_);
	other.scene_ = nullptr;
	other.renderer_ = nullptr;
	other.root = {};
	other.character = {};
	other.edgeGroup = {};
	other.activeClip_ = UINT32_MAX;
	return *this;
}

void Instance::release() noexcept {
	if (scene_ != nullptr) {
		for (auto it = entities.rbegin(); it != entities.rend(); ++it)
			scene_->destroy(*it);
	}
	if (renderer_ != nullptr) {
		for (const auto skin : skins)
			(void)renderer_->destroySkin(skin);
		for (const auto material : ownedMaterials)
			(void)renderer_->destroyMaterial(material);
		if (character)
			(void)renderer_->destroyCharacter(character);
		if (edgeGroup)
			(void)renderer_->destroyEdgeGroup(edgeGroup);
	}
	entities.clear();
	root = {};
	nodeEntities.clear();
	nodeRenderables.clear();
	skins.clear();
	skeletonOwners.clear();
	materials.clear();
	ownedMaterials.clear();
	character = {};
	edgeGroup = {};
	humanoid = {};
	springBones_.clear();
	pose = {};
	player_ = {};
	activeClip_ = UINT32_MAX;
	bound_ = false;
	scene_ = nullptr;
	renderer_ = nullptr;
	resources_.reset();
	materialOverrides_.clear();
	baseMaterialParameters_.clear();
	cachedParameters_.clear();
}

Result<void> Instance::applyPose(eos::world::Scene& scene) {
	if (auto result = pose.apply(scene, this); !result)
		return result;
	scene.transforms().update();
	return {};
}

Result<void> Instance::applyAnimation(eos::world::Scene& scene, size_t clipIndex, float time) {
	const AssetResources* resources = resources_.get();
	if (resources == nullptr || clipIndex >= resources->animations().size())
		return makeError("glTF animation index is out of range", "eos.asset_runtime");
	if (!pose.bound()) {
		pose.bind(scene, nodeEntities, nodeRenderables, collectMorphTargets(*resources, nodeRenderables.size()));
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

Result<eos::world::MaterialHandle> Instance::expressionMaterialHandle(uint32_t sourceIndex) {
	if (resources_ == nullptr || renderer_ == nullptr || scene_ == nullptr)
		return makeError("instance is not bound to resources", "eos.asset_runtime");
	if (sourceIndex >= resources_->materials().size())
		return makeError("expression references an unknown material index", "eos.asset_runtime");
	for (auto it = materialOverrides_.rbegin(); it != materialOverrides_.rend(); ++it) {
		if (it->first == sourceIndex)
			return it->second;
	}
	const eos::world::MaterialHandle source = resources_->materials()[sourceIndex];
	auto cloned = renderer_->cloneMaterial(source);
	if (!cloned)
		return makeError(cloned.error().message, cloned.error().code);
	ownedMaterials.push_back(*cloned);
	materialOverrides_.emplace_back(sourceIndex, *cloned);
	materials.push_back(*cloned);
	for (const eos::world::Entity entity : entities) {
		eos::world::Renderable* renderable = scene_->renderables().get(entity);
		if (renderable != nullptr && renderable->material == source)
			renderable->material = *cloned;
	}
	return *cloned;
}

Result<eos::render::MaterialParameterValue>
Instance::baseMaterialParameter(eos::world::MaterialHandle handle, std::string_view name) {
	const auto key = std::make_pair(handle.index, std::string(name));
	const auto found = baseMaterialParameters_.find(key);
	if (found != baseMaterialParameters_.end())
		return found->second;
	if (renderer_ == nullptr)
		return makeError("instance has no renderer", "eos.asset_runtime");
	auto value = renderer_->getMaterialParameter(handle, name);
	if (!value)
		return makeError(value.error().message, value.error().code);
	baseMaterialParameters_.emplace(key, *value);
	return *value;
}

Result<void> Instance::setCachedMaterialParameter(
	eos::world::MaterialHandle handle,
	std::string_view parameter,
	const eos::render::MaterialParameterValue& value) {
	if (renderer_ == nullptr)
		return makeError("instance has no renderer", "eos.asset_runtime");
	const auto key = std::make_pair(handle.index, std::string(parameter));
	auto found = cachedParameters_.find(key);
	if (found == cachedParameters_.end()) {
		auto address = renderer_->resolveMaterialParameter(handle, parameter);
		if (!address)
			return makeError(address.error().message, address.error().code);
		CachedParameter entry;
		entry.address = *address;
		found = cachedParameters_.emplace(std::move(key), entry).first;
	}
	CachedParameter& cached = found->second;
	if (cached.hasLastValue && cached.lastValue == value)
		return {};
	if (auto result = renderer_->setMaterialParameter(handle, cached.address, value); !result)
		return makeError(result.error().message, result.error().code);
	cached.lastValue = value;
	cached.hasLastValue = true;
	return {};
}

Result<void> Instance::applyMaterialColor(const eos::world::ResolvedMaterialColorBinding& binding) {
	if (binding.weight <= 0.0f) {
		bool hasOverride = false;
		for (const auto& entry : materialOverrides_)
			hasOverride = hasOverride || entry.first == binding.material;
		if (!hasOverride)
			return {};
	}
	auto handle = expressionMaterialHandle(binding.material);
	if (!handle)
		return makeError(handle.error().message, handle.error().code);
	auto base = baseMaterialParameter(*handle, binding.parameter);
	if (!base)
		return makeError(base.error().message, base.error().code);
	const auto* baseColor = std::get_if<eos::math::Vec4f>(&*base);
	if (baseColor == nullptr)
		return makeError(
			"expression colour bind parameter '" + binding.parameter + "' is not a vec4", "eos.asset_runtime");
	const eos::math::Vec4f target =
		binding.weight <= 0.0f ? *baseColor : *baseColor + (binding.color - *baseColor) * binding.weight;
	return setCachedMaterialParameter(*handle, binding.parameter, target);
}

Result<void>
Instance::applyMaterialTextureTransform(const eos::world::ResolvedMaterialTextureTransformBinding& binding) {
	if (binding.weight <= 0.0f) {
		bool hasOverride = false;
		for (const auto& entry : materialOverrides_)
			hasOverride = hasOverride || entry.first == binding.material;
		if (!hasOverride)
			return {};
	}
	auto handle = expressionMaterialHandle(binding.material);
	if (!handle)
		return makeError(handle.error().message, handle.error().code);
	if (!binding.uvParameter.empty()) {
		auto base = baseMaterialParameter(*handle, binding.uvParameter);
		if (!base)
			return makeError(base.error().message, base.error().code);
		const auto* baseUv = std::get_if<eos::math::Vec4f>(&*base);
		if (baseUv == nullptr) {
			return makeError(
				"expression texture bind parameter '" + binding.uvParameter + "' is not a vec4", "eos.asset_runtime");
		}
		const eos::math::Vec4f targetUv =
			binding.weight <= 0.0f
				? *baseUv
				: *baseUv + (eos::math::Vec4f{binding.offset.x, binding.offset.y, binding.scale.x, binding.scale.y} -
							 *baseUv) *
								binding.weight;
		if (auto result = setCachedMaterialParameter(*handle, binding.uvParameter, targetUv); !result)
			return result;
	}
	if (!binding.rotationParameter.empty()) {
		auto base = baseMaterialParameter(*handle, binding.rotationParameter);
		if (!base)
			return makeError(base.error().message, base.error().code);
		const auto* baseRotation = std::get_if<eos::math::Vec4f>(&*base);
		if (baseRotation == nullptr) {
			return makeError(
				"expression texture bind parameter '" + binding.rotationParameter + "' is not a vec4",
				"eos.asset_runtime");
		}
		eos::math::Vec4f targetRotation = *baseRotation;
		if (binding.weight > 0.0f) {
			targetRotation.x = baseRotation->x + (binding.rotation - baseRotation->x) * binding.weight;
			// UV set selection is discrete; do not interpolate it as a float.
			targetRotation.y = binding.texCoord;
		}
		if (auto result = setCachedMaterialParameter(*handle, binding.rotationParameter, targetRotation); !result)
			return result;
	}
	return {};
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
	Instance& instance;
	bool committed = false;
	~InstanceGuard() {
		if (!committed)
			instance.release();
	}
	void commit() noexcept { committed = true; }
};

} // namespace

Result<Instance>
instantiate(eos::world::Scene& scene, std::shared_ptr<const AssetResources> resources, const InstanceOptions& options) {
	if (resources == nullptr || resources->renderer() == nullptr)
		return makeError("asset resources have no renderer", "eos.asset_runtime");
	eos::render::Renderer* renderer = resources->renderer();
	Instance result;
	result.scene_ = &scene;
	result.renderer_ = renderer;
	result.resources_ = std::move(resources);
	InstanceGuard guard{result};
	const AssetResources& assetResources = *result.resources_;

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
		result.materialOverrides_.emplace_back(overrideDesc.sourceMaterial, *handle);
	}
	const auto resourceMaterials = assetResources.materials();
	result.materials.assign(resourceMaterials.begin(), resourceMaterials.end());
	for (const auto handle : result.ownedMaterials)
		result.materials.push_back(handle);

	result.root = createEntity();
	result.nodeEntities.resize(assetResources.nodes().size());
	result.nodeRenderables.resize(assetResources.nodes().size());
	for (size_t index = 0; index < assetResources.nodes().size(); ++index) {
		result.nodeEntities[index] = createEntity();
		scene.transforms().setLocal(result.nodeEntities[index], assetResources.nodes()[index].local);
	}
	for (size_t index = 0; index < assetResources.nodes().size(); ++index) {
		const uint32_t parent = assetResources.nodes()[index].parent;
		const eos::world::Entity parentEntity =
			parent < result.nodeEntities.size() ? result.nodeEntities[parent] : result.root;
		scene.transforms().setParent(result.nodeEntities[index], parentEntity);
	}

	result.humanoid.bones.reserve(assetResources.humanoidBones().size());
	for (const HumanoidBoneTemplate& bone : assetResources.humanoidBones()) {
		if (bone.node >= result.nodeEntities.size())
			continue;
		result.humanoid.bones.push_back({bone.name, result.nodeEntities[bone.node]});
		if (bone.name == "head")
			result.humanoid.headEntity = result.nodeEntities[bone.node];
	}
	scene.transforms().update();
	if (result.humanoid.headEntity) {
		result.humanoid.restHeadWorldRotation =
			eos::math::decomposeTrs(scene.transforms().world(result.humanoid.headEntity)).rotation;
	}

	result.skins.reserve(assetResources.skins().size());
	result.skeletonOwners.reserve(assetResources.skins().size());
	for (const SkinTemplate& skin : assetResources.skins()) {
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
		for (size_t index = 0; index < assetResources.materials().size(); ++index) {
			if (assetResources.materials()[index] != source)
				continue;
			for (auto it = result.materialOverrides_.rbegin(); it != result.materialOverrides_.rend(); ++it) {
				if (it->first == index)
					return it->second;
			}
		}
		return source;
	};

	for (const RenderTemplate& node : assetResources.renderNodes()) {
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

	result.pose.bind(
		scene,
		result.nodeEntities,
		result.nodeRenderables,
		collectMorphTargets(assetResources, result.nodeRenderables.size()));
	result.springBones_.bind(scene, result.nodeEntities, assetResources.springBone());
	guard.commit();
	return result;
}

void destroyInstance(eos::world::Scene& scene, eos::render::Renderer& renderer, Instance& instance) {
	(void)scene;
	(void)renderer;
	instance.release();
}
} // namespace eos::asset_runtime
