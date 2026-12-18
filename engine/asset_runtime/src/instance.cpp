#include "eos/asset_runtime/instance.h"

#include <algorithm>
#include <map>
#include <tuple>
#include <utility>

#include "eos/core/jobs.h"

namespace eos::asset_runtime {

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
	, colorTargets_(std::move(other.colorTargets_))
	, transformTargets_(std::move(other.transformTargets_))
	, colorTargetIndex_(std::move(other.colorTargetIndex_))
	, transformTargetIndex_(std::move(other.transformTargetIndex_))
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
	colorTargets_ = std::move(other.colorTargets_);
	transformTargets_ = std::move(other.transformTargets_);
	colorTargetIndex_ = std::move(other.colorTargetIndex_);
	transformTargetIndex_ = std::move(other.transformTargetIndex_);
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
	if (renderer_ != nullptr) {
		renderer_->debugAdjustInstanceResources(
			-static_cast<int32_t>(ownedMaterials.size()),
			-static_cast<int32_t>(skins.size()),
			character ? -1 : 0,
			edgeGroup ? -1 : 0);
	}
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
	colorTargets_.clear();
	transformTargets_.clear();
	colorTargetIndex_.clear();
	transformTargetIndex_.clear();
}

Result<void> Instance::applyPose(eos::world::Scene& scene) {
	if (auto result = pose.apply(scene, this); !result)
		return result;
	scene.transforms().update();
	return {};
}

Result<void> Instance::sampleAnimation(size_t clipIndex, float time) {
	const AssetResources* resources = resources_.get();
	if (resources == nullptr || clipIndex >= resources->animations().size())
		return makeError("glTF animation index is out of range", "eos.asset_runtime");
	if (scene_ != nullptr && !pose.bound()) {
		pose.bind(*scene_, nodeEntities, nodeRenderables, resources->morphTargets());
	}
	if (activeClip_ != clipIndex) {
		player_.setClip(resources->animations()[clipIndex]);
		activeClip_ = clipIndex;
	}
	player_.setTime(time);
	const auto samples = player_.sample();
	pose.setClipSamples(samples, player_.weights());
	return {};
}

Result<void> Instance::applyAnimation(eos::world::Scene& scene, size_t clipIndex, float time) {
	if (!pose.bound()) {
		const AssetResources* resources = resources_.get();
		if (resources == nullptr || clipIndex >= resources->animations().size())
			return makeError("glTF animation index is out of range", "eos.asset_runtime");
		pose.bind(scene, nodeEntities, nodeRenderables, resources->morphTargets());
	}
	if (auto result = sampleAnimation(clipIndex, time); !result)
		return result;
	return applyPose(scene);
}

bool Instance::materialOverrideExists(uint32_t sourceIndex) const noexcept {
	for (const auto& entry : materialOverrides_) {
		if (entry.first == sourceIndex)
			return true;
	}
	return false;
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
	renderer_->debugAdjustInstanceResources(1, 0, 0, 0);
	materialOverrides_.emplace_back(sourceIndex, *cloned);
	materials.push_back(*cloned);
	for (const eos::world::Entity entity : entities) {
		eos::world::Renderable* renderable = scene_->renderables().get(entity);
		if (renderable != nullptr && renderable->material == source)
			renderable->material = *cloned;
	}
	return *cloned;
}

Result<uint32_t> Instance::resolveMaterialColorTarget(const eos::world::ResolvedMaterialColorBinding& binding) {
	if (resources_ == nullptr || renderer_ == nullptr)
		return makeError("instance is not bound to resources", "eos.asset_runtime");
	if (binding.material >= resources_->materials().size())
		return makeError("expression references an unknown material index", "eos.asset_runtime");
	const auto key = std::make_pair(binding.material, binding.parameter);
	if (const auto found = colorTargetIndex_.find(key); found != colorTargetIndex_.end())
		return found->second;

	ColorTarget target;
	target.sourceMaterial = binding.material;
	target.sourceHandle = resources_->materials()[binding.material];
	target.handle = target.sourceHandle;
	for (auto it = materialOverrides_.rbegin(); it != materialOverrides_.rend(); ++it) {
		if (it->first == binding.material) {
			target.handle = it->second;
			break;
		}
	}
	auto base = renderer_->getMaterialParameter(target.handle, binding.parameter);
	if (!base)
		return makeError(base.error().message, base.error().code);
	const auto* baseColor = std::get_if<eos::math::Vec4f>(&*base);
	if (baseColor == nullptr) {
		return makeError(
			"expression colour bind parameter '" + binding.parameter + "' is not a vec4", "eos.asset_runtime");
	}
	auto address = renderer_->resolveMaterialParameter(target.handle, binding.parameter);
	if (!address)
		return makeError(address.error().message, address.error().code);
	target.address = *address;
	target.baseColor = *baseColor;
	target.lastColor = *baseColor;
	target.hasLastColor = false;
	const uint32_t token = static_cast<uint32_t>(colorTargets_.size());
	colorTargets_.push_back(target);
	colorTargetIndex_.emplace(key, token);
	return token;
}

Result<uint32_t>
Instance::resolveMaterialTextureTransformTarget(const eos::world::ResolvedMaterialTextureTransformBinding& binding) {
	if (resources_ == nullptr || renderer_ == nullptr)
		return makeError("instance is not bound to resources", "eos.asset_runtime");
	if (binding.material >= resources_->materials().size())
		return makeError("expression references an unknown material index", "eos.asset_runtime");
	const auto key = std::make_tuple(binding.material, binding.uvParameter, binding.rotationParameter);
	if (const auto found = transformTargetIndex_.find(key); found != transformTargetIndex_.end())
		return found->second;

	TransformTarget target;
	target.sourceMaterial = binding.material;
	target.sourceHandle = resources_->materials()[binding.material];
	target.handle = target.sourceHandle;
	for (auto it = materialOverrides_.rbegin(); it != materialOverrides_.rend(); ++it) {
		if (it->first == binding.material) {
			target.handle = it->second;
			break;
		}
	}
	const auto resolveParameter = [&](std::string_view name, TransformTarget::Parameter& parameter) -> Result<void> {
		if (name.empty())
			return {};
		auto base = renderer_->getMaterialParameter(target.handle, name);
		if (!base)
			return makeError(base.error().message, base.error().code);
		const auto* baseValue = std::get_if<eos::math::Vec4f>(&*base);
		if (baseValue == nullptr) {
			return makeError(
				"expression texture bind parameter '" + std::string(name) + "' is not a vec4", "eos.asset_runtime");
		}
		auto address = renderer_->resolveMaterialParameter(target.handle, name);
		if (!address)
			return makeError(address.error().message, address.error().code);
		parameter.address = *address;
		parameter.base = *baseValue;
		parameter.last = *baseValue;
		parameter.present = true;
		parameter.hasLast = false;
		return {};
	};
	if (auto result = resolveParameter(binding.uvParameter, target.uv); !result)
		return makeError(result.error().message, result.error().code);
	if (auto result = resolveParameter(binding.rotationParameter, target.rotation); !result)
		return makeError(result.error().message, result.error().code);
	const uint32_t token = static_cast<uint32_t>(transformTargets_.size());
	transformTargets_.push_back(target);
	transformTargetIndex_.emplace(key, token);
	return token;
}

Result<void> Instance::applyMaterialColor(const eos::world::ResolvedMaterialColorBinding& binding) {
	if (binding.target >= colorTargets_.size())
		return makeError("expression colour binding has no resolved target", "eos.asset_runtime");
	ColorTarget& target = colorTargets_[binding.target];
	if (target.handle == target.sourceHandle) {
		if (binding.weight <= 0.0f && !materialOverrideExists(target.sourceMaterial))
			return {};
		auto handle = expressionMaterialHandle(target.sourceMaterial);
		if (!handle)
			return makeError(handle.error().message, handle.error().code);
		target.handle = *handle;
	}
	const eos::math::Vec4f color = binding.weight <= 0.0f
									   ? target.baseColor
									   : target.baseColor + (binding.color - target.baseColor) * binding.weight;
	if (target.hasLastColor && target.lastColor == color)
		return {};
	if (auto result = renderer_->setMaterialParameter(target.handle, target.address, color); !result)
		return makeError(result.error().message, result.error().code);
	target.lastColor = color;
	target.hasLastColor = true;
	return {};
}

Result<void>
Instance::applyMaterialTextureTransform(const eos::world::ResolvedMaterialTextureTransformBinding& binding) {
	if (binding.target >= transformTargets_.size())
		return makeError("expression texture binding has no resolved target", "eos.asset_runtime");
	TransformTarget& target = transformTargets_[binding.target];
	if (target.handle == target.sourceHandle) {
		if (binding.weight <= 0.0f && !materialOverrideExists(target.sourceMaterial))
			return {};
		auto handle = expressionMaterialHandle(target.sourceMaterial);
		if (!handle)
			return makeError(handle.error().message, handle.error().code);
		target.handle = *handle;
	}
	if (target.uv.present) {
		const eos::math::Vec4f targetUv =
			binding.weight <= 0.0f
				? target.uv.base
				: target.uv.base +
					  (eos::math::Vec4f{binding.offset.x, binding.offset.y, binding.scale.x, binding.scale.y} -
					   target.uv.base) *
						  binding.weight;
		if (!target.uv.hasLast || target.uv.last != targetUv) {
			if (auto result = renderer_->setMaterialParameter(target.handle, target.uv.address, targetUv); !result)
				return makeError(result.error().message, result.error().code);
			target.uv.last = targetUv;
			target.uv.hasLast = true;
		}
	}
	if (target.rotation.present) {
		eos::math::Vec4f targetRotation = target.rotation.base;
		if (binding.weight > 0.0f) {
			targetRotation.x = target.rotation.base.x + (binding.rotation - target.rotation.base.x) * binding.weight;
			// UV set selection is discrete; do not interpolate it as a float.
			targetRotation.y = binding.texCoord;
		}
		if (!target.rotation.hasLast || target.rotation.last != targetRotation) {
			if (auto result = renderer_->setMaterialParameter(target.handle, target.rotation.address, targetRotation);
				!result) {
				return makeError(result.error().message, result.error().code);
			}
			target.rotation.last = targetRotation;
			target.rotation.hasLast = true;
		}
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
		renderer->debugAdjustInstanceResources(0, 0, 0, 1);
		if (auto configured = renderer->configureEdgeGroup(*group, options.edgeGroup); !configured)
			return makeError(configured.error().message, configured.error().code);
	}
	if (options.character) {
		auto character = renderer->createCharacter();
		if (!character)
			return makeError(character.error().message, character.error().code);
		result.character = *character;
		renderer->debugAdjustInstanceResources(0, 0, 1, 0);
		if (auto configured = renderer->configureCharacter(*character, *options.character); !configured)
			return makeError(configured.error().message, configured.error().code);
	}
	for (const MaterialOverride& overrideDesc : options.materialOverrides) {
		auto handle = renderer->addMaterial(overrideDesc.description);
		if (!handle)
			return makeError(handle.error().message, handle.error().code);
		result.ownedMaterials.push_back(*handle);
		renderer->debugAdjustInstanceResources(1, 0, 0, 0);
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
		renderer->debugAdjustInstanceResources(0, 1, 0, 0);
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

	result.pose.bind(scene, result.nodeEntities, result.nodeRenderables, assetResources.morphTargets());
	result.springBones_.bind(scene, result.nodeEntities, assetResources.springBone());
	guard.commit();
	return result;
}

void destroyInstance(eos::world::Scene& scene, eos::render::Renderer& renderer, Instance& instance) {
	(void)scene;
	(void)renderer;
	instance.release();
}

void sampleAnimations(eos::world::Scene& scene, std::span<Instance*> instances, size_t clipIndex, float time) {
	if (instances.empty())
		return;
	for (Instance* instance : instances) {
		if (!instance->pose.bound() && instance->resources() != nullptr)
			instance->pose.bind(
				scene, instance->nodeEntities, instance->nodeRenderables, instance->resources()->morphTargets());
	}
	static eos::jobs::System jobs(eos::jobs::defaultThreadCount());
	std::vector<eos::Result<void>> results(instances.size());
	jobs.parallelFor(instances.size(), 1, [&](size_t begin, size_t end) {
		for (size_t index = begin; index < end; ++index)
			results[index] = instances[index]->sampleAnimation(clipIndex, time);
	});
	(void)results;
	for (Instance* instance : instances)
		(void)instance->applyPose(scene);
}

void stepSpringBones(eos::world::Scene& scene, std::span<Instance*> instances, float deltaSeconds) {
	if (instances.empty())
		return;
	static eos::jobs::System jobs(eos::jobs::defaultThreadCount());
	jobs.parallelFor(instances.size(), 1, [&](size_t begin, size_t end) {
		for (size_t index = begin; index < end; ++index) {
			if (instances[index]->hasSpringBones())
				instances[index]->stepSpringBones(scene, deltaSeconds);
		}
	});
}
} // namespace eos::asset_runtime
