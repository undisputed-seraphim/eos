#include "eos/world/pose.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

namespace eos::world {
namespace {

ExpressionOverride overrideFor(const ExpressionDefinition& definition, ExpressionCategory category) noexcept {
	switch (category) {
	case ExpressionCategory::Blink:
		return definition.overrideBlink;
	case ExpressionCategory::LookAt:
		return definition.overrideLookAt;
	case ExpressionCategory::Mouth:
		return definition.overrideMouth;
	case ExpressionCategory::None:
		return ExpressionOverride::None;
	}
	return ExpressionOverride::None;
}

} // namespace

ExpressionCategory InstancePose::categoryFor(const ExpressionDefinition& definition) noexcept {
	if (definition.category != ExpressionCategory::None || !definition.preset)
		return definition.category;
	if (definition.name == "blink" || definition.name == "blinkLeft" || definition.name == "blinkRight")
		return ExpressionCategory::Blink;
	if (definition.name == "lookLeft" || definition.name == "lookRight" || definition.name == "lookUp" ||
		definition.name == "lookDown") {
		return ExpressionCategory::LookAt;
	}
	if (definition.name == "aa" || definition.name == "ih" || definition.name == "ou" || definition.name == "ee" ||
		definition.name == "oh") {
		return ExpressionCategory::Mouth;
	}
	return ExpressionCategory::None;
}

void InstancePose::bind(
	const Scene& scene,
	std::span<const Entity> nodes,
	std::span<const std::vector<Entity>> nodeRenderables,
	std::span<const MorphTargetBase> morphTargets) {
	nodes_.assign(nodes.begin(), nodes.end());
	nodeRenderables_.clear();
	nodeRenderables_.reserve(nodeRenderables.size());
	for (const auto& list : nodeRenderables)
		nodeRenderables_.push_back(list);
	basePose_.resize(nodes_.size());
	for (size_t index = 0; index < nodes_.size(); ++index) {
		const eos::math::Transform base = eos::math::decomposeTrs(scene.transforms().local(nodes_[index]));
		basePose_[index] = {base.translation, base.rotation, base.scale};
	}
	for (LocalSource& source : localSources_)
		source.overrides.clear();
	morphChannels_.clear();
	std::map<uint64_t, size_t> indexByKey;
	for (const MorphTargetBase& target : morphTargets) {
		const uint64_t key = morphKey(target.node, target.target);
		if (indexByKey.contains(key))
			continue;
		indexByKey.emplace(key, morphChannels_.size());
		MorphChannel channel;
		channel.node = target.node;
		channel.target = target.target;
		channel.base = target.baseWeight;
		morphChannels_.push_back(channel);
	}
	resolvedMorph_.clear();
	appliedLocalNodes_.assign(nodes_.size(), 0);
	appliedMorphNodes_.assign(nodes_.size(), 0);
	// Expression definitions and weights are independent of the node set;
	// callers may configure them before or after binding.
	resolvedExpressionWeights_.assign(expressions_.size(), 0.0f);
	if (expressionWeights_.size() != expressions_.size())
		expressionWeights_.resize(expressions_.size(), 0.0f);
	resolvedMaterialColors_.clear();
	resolvedMaterialTransforms_.clear();
	bound_ = true;
}

void InstancePose::clearSource(PoseSource source) {
	const size_t index = static_cast<size_t>(source);
	localSources_[index].overrides.clear();
	for (MorphChannel& channel : morphChannels_)
		channel.modes[index] = 0;
	if (source == PoseSource::Expression) {
		expressionWeights_.assign(expressions_.size(), 0.0f);
		resolvedExpressionWeights_.assign(expressions_.size(), 0.0f);
	}
}

void InstancePose::setLocal(PoseSource source, uint32_t node, const AnimationBasePose& pose) {
	if (node >= nodes_.size())
		return;
	const size_t index = static_cast<size_t>(source);
	auto& overrides = localSources_[index].overrides;
	if (overrides.size() != nodes_.size())
		overrides.resize(nodes_.size());
	overrides[node] = pose;
}

InstancePose::MorphChannel& InstancePose::ensureMorphChannel(uint32_t node, uint32_t target) {
	const uint64_t key = morphKey(node, target);
	for (MorphChannel& channel : morphChannels_) {
		if (morphKey(channel.node, channel.target) == key)
			return channel;
	}
	MorphChannel channel;
	channel.node = node;
	channel.target = target;
	morphChannels_.push_back(channel);
	return morphChannels_.back();
}

void InstancePose::setMorph(PoseSource source, uint32_t node, uint32_t target, float value, bool additive) {
	MorphChannel& channel = ensureMorphChannel(node, target);
	const size_t index = static_cast<size_t>(source);
	channel.values[index] = value;
	channel.modes[index] = additive ? 2 : 1;
}

void InstancePose::setClipSamples(std::span<const AnimationSample> samples, std::span<const float> weights) {
	clearSource(PoseSource::Clip);
	const size_t sourceIndex = static_cast<size_t>(PoseSource::Clip);
	auto& overrides = localSources_[sourceIndex].overrides;
	overrides.resize(nodes_.size());
	for (const AnimationSample& sample : samples) {
		if (sample.node >= nodes_.size())
			continue;
		if (sample.path == AnimationPath::Weights) {
			for (uint32_t target = 0; target < sample.weightCount; ++target) {
				const size_t weightIndex = sample.weightOffset + target;
				if (weightIndex < weights.size())
					setMorph(PoseSource::Clip, sample.node, target, weights[weightIndex]);
			}
			continue;
		}
		if (!overrides[sample.node])
			overrides[sample.node] = basePose_[sample.node];
		AnimationBasePose& value = *overrides[sample.node];
		switch (sample.path) {
		case AnimationPath::Translation:
			value.translation = {sample.value.x, sample.value.y, sample.value.z};
			break;
		case AnimationPath::Rotation:
			value.rotation = eos::math::normalize({sample.value.x, sample.value.y, sample.value.z, sample.value.w});
			break;
		case AnimationPath::Scale:
			value.scale = {sample.value.x, sample.value.y, sample.value.z};
			break;
		case AnimationPath::Weights:
			break;
		}
	}
}

void InstancePose::setExpressions(std::span<const ExpressionDefinition> definitions) {
	expressions_.assign(definitions.begin(), definitions.end());
	expressionWeights_.assign(expressions_.size(), 0.0f);
	resolvedExpressionWeights_.assign(expressions_.size(), 0.0f);
}

void InstancePose::setExpressionWeight(std::string_view name, float weight) {
	for (size_t index = 0; index < expressions_.size(); ++index) {
		if (expressions_[index].name == name) {
			expressionWeights_[index] = weight;
			return;
		}
	}
}

void InstancePose::clearExpressionWeights() { expressionWeights_.assign(expressions_.size(), 0.0f); }

float InstancePose::expressionWeight(std::string_view name) const noexcept {
	for (size_t index = 0; index < expressions_.size(); ++index) {
		if (expressions_[index].name == name)
			return index < expressionWeights_.size() ? expressionWeights_[index] : 0.0f;
	}
	return 0.0f;
}

void InstancePose::resolveExpressionWeights() {
	resolvedExpressionWeights_.assign(expressions_.size(), 0.0f);
	for (size_t index = 0; index < expressions_.size(); ++index) {
		float weight = index < expressionWeights_.size() ? std::clamp(expressionWeights_[index], 0.0f, 1.0f) : 0.0f;
		if (expressions_[index].binary)
			weight = weight > 0.5f ? 1.0f : 0.0f;
		resolvedExpressionWeights_[index] = weight;
	}
	const std::vector<float> baseWeights = resolvedExpressionWeights_;
	constexpr ExpressionCategory kCategories[] = {
		ExpressionCategory::Blink,
		ExpressionCategory::LookAt,
		ExpressionCategory::Mouth,
	};
	for (const ExpressionCategory category : kCategories) {
		float overrideAmount = 0.0f;
		for (size_t source = 0; source < expressions_.size(); ++source) {
			const ExpressionOverride rule = overrideFor(expressions_[source], category);
			if (rule == ExpressionOverride::Block) {
				// three-vrm treats a non-zero binary/output weight as a full block.
				if (baseWeights[source] > 0.0f)
					overrideAmount += 1.0f;
			} else if (rule == ExpressionOverride::Blend) {
				overrideAmount += baseWeights[source];
			}
		}
		const float multiplier = std::max(0.0f, 1.0f - overrideAmount);
		for (size_t target = 0; target < expressions_.size(); ++target) {
			if (categoryFor(expressions_[target]) == category)
				resolvedExpressionWeights_[target] *= multiplier;
		}
	}
}

Result<void> InstancePose::resolveMaterialBindings(ExpressionMaterialBinder* materialBinder) {
	resolvedMaterialColors_.clear();
	resolvedMaterialTransforms_.clear();
	std::map<std::pair<uint32_t, std::string>, size_t> colorIndex;
	std::map<std::tuple<uint32_t, std::string, std::string>, size_t> transformIndex;
	for (size_t expression = 0; expression < expressions_.size(); ++expression) {
		const float expressionWeight =
			expression < resolvedExpressionWeights_.size() ? resolvedExpressionWeights_[expression] : 0.0f;
		const ExpressionDefinition& definition = expressions_[expression];
		for (const ExpressionMaterialColorBind& bind : definition.materialColorBinds) {
			if (bind.material == UINT32_MAX)
				continue;
			const auto key = std::make_pair(bind.material, bind.parameter);
			auto found = colorIndex.find(key);
			if (found == colorIndex.end()) {
				ResolvedMaterialColorBinding resolved;
				resolved.material = bind.material;
				resolved.parameter = bind.parameter;
				resolved.color = {0.0f, 0.0f, 0.0f, 0.0f};
				resolved.weight = 0.0f;
				resolvedMaterialColors_.push_back(std::move(resolved));
				found = colorIndex.emplace(std::move(key), resolvedMaterialColors_.size() - 1).first;
			}
			ResolvedMaterialColorBinding& resolved = resolvedMaterialColors_[found->second];
			const float contribution = std::max(0.0f, expressionWeight * bind.weight);
			resolved.color = resolved.color + bind.color * contribution;
			resolved.weight += contribution;
		}
		for (const ExpressionMaterialTextureTransformBind& bind : definition.textureTransformBinds) {
			if (bind.material == UINT32_MAX)
				continue;
			const auto key = std::make_tuple(bind.material, bind.uvParameter, bind.rotationParameter);
			auto found = transformIndex.find(key);
			if (found == transformIndex.end()) {
				ResolvedMaterialTextureTransformBinding resolved;
				resolved.material = bind.material;
				resolved.uvParameter = bind.uvParameter;
				resolved.rotationParameter = bind.rotationParameter;
				resolved.offset = {0.0f, 0.0f};
				resolved.scale = {0.0f, 0.0f};
				resolved.rotation = 0.0f;
				resolved.texCoord = 0.0f;
				resolved.weight = 0.0f;
				resolvedMaterialTransforms_.push_back(std::move(resolved));
				found = transformIndex.emplace(std::move(key), resolvedMaterialTransforms_.size() - 1).first;
			}
			ResolvedMaterialTextureTransformBinding& resolved = resolvedMaterialTransforms_[found->second];
			const float contribution = std::max(0.0f, expressionWeight * bind.weight);
			resolved.offset = resolved.offset + bind.offset * contribution;
			resolved.scale = resolved.scale + bind.scale * contribution;
			resolved.rotation += bind.rotation * contribution;
			// UV set selection is discrete; the active target wins as a step.
			if (contribution > 0.0f)
				resolved.texCoord = bind.texCoord;
			resolved.weight += contribution;
		}
	}
	for (ResolvedMaterialColorBinding& binding : resolvedMaterialColors_) {
		if (binding.weight > 0.0f)
			binding.color = binding.color / binding.weight;
		binding.weight = std::clamp(binding.weight, 0.0f, 1.0f);
	}
	for (ResolvedMaterialTextureTransformBinding& binding : resolvedMaterialTransforms_) {
		if (binding.weight > 0.0f) {
			binding.offset = binding.offset / binding.weight;
			binding.scale = binding.scale / binding.weight;
			binding.rotation /= binding.weight;
		}
		binding.weight = std::clamp(binding.weight, 0.0f, 1.0f);
	}
	if (materialBinder == nullptr)
		return {};
	for (const ResolvedMaterialColorBinding& binding : resolvedMaterialColors_) {
		if (auto result = materialBinder->applyMaterialColor(binding); !result)
			return result;
	}
	for (const ResolvedMaterialTextureTransformBinding& binding : resolvedMaterialTransforms_) {
		if (auto result = materialBinder->applyMaterialTextureTransform(binding); !result)
			return result;
	}
	return {};
}

Result<void> InstancePose::apply(Scene& scene, ExpressionMaterialBinder* materialBinder) {
	if (!bound_)
		return {};

	resolveExpressionWeights();

	// Expression morph binds accumulate into the Expression source before the
	// fixed-order source resolution below. Every target referenced by an
	// expression bind is zeroed first, matching three-vrm's clear-then-add
	// semantics for glTF defaults and clips.
	for (MorphChannel& channel : morphChannels_) {
		channel.values[static_cast<size_t>(PoseSource::Expression)] = 0.0f;
		channel.modes[static_cast<size_t>(PoseSource::Expression)] = 0;
	}
	std::map<uint64_t, float> expressionMorph;
	std::map<uint64_t, bool> expressionBound;
	for (size_t expression = 0; expression < expressions_.size(); ++expression) {
		for (const ExpressionMorphBind& bind : expressions_[expression].morphBinds) {
			if (bind.node >= nodes_.size())
				continue;
			const uint64_t key = morphKey(bind.node, bind.target);
			expressionBound[key] = true;
			const float expressionWeight =
				expression < resolvedExpressionWeights_.size() ? resolvedExpressionWeights_[expression] : 0.0f;
			if (expressionWeight <= 0.0f)
				continue;
			const float value = expressionWeight * bind.weight;
			if (value != 0.0f)
				expressionMorph[key] += value;
		}
	}
	for (const auto& [key, bound] : expressionBound) {
		(void)bound;
		const uint32_t node = static_cast<uint32_t>(key >> 32);
		const uint32_t target = static_cast<uint32_t>(key & 0xFFFFFFFFu);
		MorphChannel& channel = ensureMorphChannel(node, target);
		const size_t source = static_cast<size_t>(PoseSource::Expression);
		const auto found = expressionMorph.find(key);
		channel.values[source] = found != expressionMorph.end() ? found->second : 0.0f;
		channel.modes[source] = 2;
	}

	if (appliedLocalNodes_.size() != nodes_.size())
		appliedLocalNodes_.assign(nodes_.size(), 0);
	if (appliedMorphNodes_.size() != nodes_.size())
		appliedMorphNodes_.assign(nodes_.size(), 0);

	for (size_t node = 0; node < nodes_.size(); ++node) {
		bool hasOverride = false;
		for (size_t source = 0; source < static_cast<size_t>(PoseSource::Count); ++source) {
			const auto& overrides = localSources_[source].overrides;
			if (overrides.size() == nodes_.size() && overrides[node]) {
				hasOverride = true;
				break;
			}
		}
		if (!hasOverride && appliedLocalNodes_[node] == 0)
			continue;
		if (!nodes_[node]) {
			appliedLocalNodes_[node] = hasOverride ? 1 : 0;
			continue;
		}
		AnimationBasePose pose = basePose_[node];
		for (size_t source = 0; source < static_cast<size_t>(PoseSource::Count); ++source) {
			const auto& overrides = localSources_[source].overrides;
			if (overrides.size() == nodes_.size() && overrides[node])
				pose = *overrides[node];
		}
		scene.transforms().setLocal(nodes_[node], eos::math::compose(pose.translation, pose.rotation, pose.scale));
		appliedLocalNodes_[node] = hasOverride ? 1 : 0;
	}

	std::vector<uint8_t> activeMorph(nodes_.size(), 0);
	for (const MorphChannel& channel : morphChannels_) {
		if (channel.node >= nodes_.size())
			continue;
		for (const uint8_t mode : channel.modes) {
			if (mode != 0) {
				activeMorph[channel.node] = 1;
				break;
			}
		}
	}
	resolvedMorph_.assign(nodes_.size(), {});
	for (size_t node = 0; node < nodes_.size(); ++node) {
		if (activeMorph[node] == 0 && appliedMorphNodes_[node] == 0)
			continue;
		uint32_t maxTarget = 0;
		for (const MorphChannel& channel : morphChannels_) {
			if (channel.node == node)
				maxTarget = std::max(maxTarget, channel.target + 1);
		}
		std::vector<float>& weights = resolvedMorph_[node];
		weights.assign(maxTarget, 0.0f);
		for (const MorphChannel& channel : morphChannels_) {
			if (channel.node != node)
				continue;
			const bool boundToExpression = expressionBound.contains(morphKey(channel.node, channel.target));
			float value = boundToExpression ? 0.0f : channel.base;
			for (size_t source = 0; source < static_cast<size_t>(PoseSource::Count); ++source) {
				// Bound targets ignore glTF base/clip weights before summing
				// active expression contributions.
				if (boundToExpression && source == static_cast<size_t>(PoseSource::Clip))
					continue;
				if (channel.modes[source] == 1)
					value = channel.values[source];
				else if (channel.modes[source] == 2)
					value += channel.values[source];
			}
			if (channel.target < weights.size())
				weights[channel.target] = value;
		}
		if (node < nodeRenderables_.size()) {
			for (const Entity entity : nodeRenderables_[node]) {
				Renderable* renderable = scene.renderables().get(entity);
				if (renderable != nullptr)
					renderable->morphWeights = weights;
			}
		}
		appliedMorphNodes_[node] = activeMorph[node];
	}
	return resolveMaterialBindings(materialBinder);
}

} // namespace eos::world
