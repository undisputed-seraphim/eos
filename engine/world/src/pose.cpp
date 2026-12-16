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

	// Sort morph targets by (node, target) so each node owns one contiguous
	// channel range addressed through nodeChannelOffsets_.
	std::vector<MorphTargetBase> sorted(morphTargets.begin(), morphTargets.end());
	std::sort(sorted.begin(), sorted.end(), [](const MorphTargetBase& a, const MorphTargetBase& b) {
		if (a.node != b.node)
			return a.node < b.node;
		return a.target < b.target;
	});
	std::vector<MorphTargetBase> unique;
	unique.reserve(sorted.size());
	for (const MorphTargetBase& target : sorted) {
		if (target.node >= nodes_.size())
			continue;
		if (!unique.empty() && unique.back().node == target.node && unique.back().target == target.target)
			continue;
		unique.push_back(target);
	}
	std::vector<uint32_t> counts(nodes_.size(), 0);
	for (const MorphTargetBase& target : unique)
		++counts[target.node];
	nodeChannelOffsets_.assign(nodes_.size() + 1, 0);
	for (size_t node = 0; node < nodes_.size(); ++node)
		nodeChannelOffsets_[node + 1] = nodeChannelOffsets_[node] + counts[node];
	morphChannels_.assign(nodeChannelOffsets_.back(), MorphChannel{});
	std::vector<uint32_t> cursor(nodes_.size(), 0);
	for (size_t node = 0; node < nodes_.size(); ++node)
		cursor[node] = nodeChannelOffsets_[node];
	for (const MorphTargetBase& target : unique) {
		MorphChannel& channel = morphChannels_[cursor[target.node]++];
		channel.node = target.node;
		channel.target = target.target;
		channel.base = target.baseWeight;
	}

	resolvedMorph_.clear();
	appliedLocalNodes_.assign(nodes_.size(), 0);
	appliedMorphNodes_.assign(nodes_.size(), 0);
	morphBindingsCompiled_ = false;
	expressionBoundChannels_.clear();
	expressionMorphAccum_.clear();
	// Expression definitions and weights are independent of the node set;
	// callers may configure them before or after binding.
	resolvedExpressionWeights_.assign(expressions_.size(), 0.0f);
	if (expressionWeights_.size() != expressions_.size())
		expressionWeights_.resize(expressions_.size(), 0.0f);
	materialBindingsCompiled_ = false;
	materialTargetsResolved_ = false;
	materialTargetBinder_ = nullptr;
	lastBinder_ = nullptr;
	resolvedMaterialColors_.clear();
	resolvedMaterialTransforms_.clear();
	dirty_ = true;
	expressionDirty_ = true;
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
		expressionDirty_ = true;
	}
	dirty_ = true;
}

void InstancePose::setLocal(PoseSource source, uint32_t node, const AnimationBasePose& pose) {
	if (node >= nodes_.size())
		return;
	const size_t index = static_cast<size_t>(source);
	auto& overrides = localSources_[index].overrides;
	if (overrides.size() != nodes_.size())
		overrides.resize(nodes_.size());
	overrides[node] = pose;
	dirty_ = true;
}

uint32_t InstancePose::findMorphChannelIndex(uint32_t node, uint32_t target) const noexcept {
	if (node >= nodes_.size() || nodeChannelOffsets_.size() != nodes_.size() + 1)
		return UINT32_MAX;
	uint32_t begin = nodeChannelOffsets_[node];
	const uint32_t end = nodeChannelOffsets_[node + 1];
	const auto found = std::lower_bound(
		morphChannels_.begin() + begin,
		morphChannels_.begin() + end,
		target,
		[](const MorphChannel& channel, uint32_t value) { return channel.target < value; });
	if (found == morphChannels_.begin() + end || found->target != target)
		return UINT32_MAX;
	return static_cast<uint32_t>(found - morphChannels_.begin());
}

uint32_t InstancePose::ensureMorphChannelIndex(uint32_t node, uint32_t target) {
	if (node >= nodes_.size())
		return UINT32_MAX;
	if (nodeChannelOffsets_.size() != nodes_.size() + 1)
		nodeChannelOffsets_.assign(nodes_.size() + 1, 0);
	const uint32_t begin = nodeChannelOffsets_[node];
	const uint32_t end = nodeChannelOffsets_[node + 1];
	const auto position = std::lower_bound(
		morphChannels_.begin() + begin,
		morphChannels_.begin() + end,
		target,
		[](const MorphChannel& channel, uint32_t value) { return channel.target < value; });
	if (position != morphChannels_.begin() + end && position->target == target)
		return static_cast<uint32_t>(position - morphChannels_.begin());
	MorphChannel channel;
	channel.node = node;
	channel.target = target;
	const uint32_t index = static_cast<uint32_t>(position - morphChannels_.begin());
	morphChannels_.insert(position, channel);
	for (size_t boundary = static_cast<size_t>(node) + 1; boundary < nodeChannelOffsets_.size(); ++boundary)
		++nodeChannelOffsets_[boundary];
	morphBindingsCompiled_ = false;
	return index;
}

void InstancePose::setMorph(PoseSource source, uint32_t node, uint32_t target, float value, bool additive) {
	if (node >= nodes_.size())
		return;
	const uint32_t index = ensureMorphChannelIndex(node, target);
	if (index == UINT32_MAX)
		return;
	MorphChannel& channel = morphChannels_[index];
	const size_t sourceIndex = static_cast<size_t>(source);
	channel.values[sourceIndex] = value;
	channel.modes[sourceIndex] = additive ? 2 : 1;
	dirty_ = true;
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
	morphBindingsCompiled_ = false;
	materialBindingsCompiled_ = false;
	materialTargetsResolved_ = false;
	materialTargetBinder_ = nullptr;
	dirty_ = true;
	expressionDirty_ = true;
}

void InstancePose::setExpressionWeight(std::string_view name, float weight) {
	for (size_t index = 0; index < expressions_.size(); ++index) {
		if (expressions_[index].name != name)
			continue;
		if (index < expressionWeights_.size() && expressionWeights_[index] == weight)
			return;
		if (index >= expressionWeights_.size())
			expressionWeights_.resize(expressions_.size(), 0.0f);
		expressionWeights_[index] = weight;
		dirty_ = true;
		expressionDirty_ = true;
		return;
	}
}

void InstancePose::clearExpressionWeights() {
	bool changed = false;
	for (const float weight : expressionWeights_)
		changed = changed || weight != 0.0f;
	expressionWeights_.assign(expressions_.size(), 0.0f);
	if (changed) {
		dirty_ = true;
		expressionDirty_ = true;
	}
}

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

void InstancePose::compileMorphBindings() {
	compiledMorphBinds_.clear();
	expressionBoundChannels_.clear();
	// Ensure every referenced (node, target) exists before taking channel
	// indices so insertions cannot invalidate earlier lookups.
	for (const ExpressionDefinition& definition : expressions_) {
		for (const ExpressionMorphBind& bind : definition.morphBinds) {
			if (bind.node < nodes_.size())
				(void)ensureMorphChannelIndex(bind.node, bind.target);
		}
	}
	const size_t source = static_cast<size_t>(PoseSource::Expression);
	for (MorphChannel& channel : morphChannels_) {
		channel.values[source] = 0.0f;
		channel.modes[source] = 0;
	}
	std::vector<uint8_t> bound(morphChannels_.size(), 0);
	for (size_t expression = 0; expression < expressions_.size(); ++expression) {
		for (const ExpressionMorphBind& bind : expressions_[expression].morphBinds) {
			if (bind.node >= nodes_.size())
				continue;
			const uint32_t channel = findMorphChannelIndex(bind.node, bind.target);
			if (channel == UINT32_MAX)
				continue;
			compiledMorphBinds_.push_back({static_cast<uint32_t>(expression), channel, bind.weight});
			bound[channel] = 1;
		}
	}
	for (uint32_t channel = 0; channel < bound.size(); ++channel) {
		if (bound[channel] != 0)
			expressionBoundChannels_.push_back(channel);
	}
	expressionMorphAccum_.assign(morphChannels_.size(), 0.0f);
	morphBindingsCompiled_ = true;
}

void InstancePose::compileMaterialBindings() {
	colorGroups_.clear();
	transformGroups_.clear();
	compiledColorBinds_.clear();
	compiledTransformBinds_.clear();
	std::map<std::pair<uint32_t, std::string>, size_t> colorIndex;
	std::map<std::tuple<uint32_t, std::string, std::string>, size_t> transformIndex;
	for (size_t expression = 0; expression < expressions_.size(); ++expression) {
		const ExpressionDefinition& definition = expressions_[expression];
		for (const ExpressionMaterialColorBind& bind : definition.materialColorBinds) {
			if (bind.material == UINT32_MAX)
				continue;
			const auto key = std::make_pair(bind.material, bind.parameter);
			auto found = colorIndex.find(key);
			if (found == colorIndex.end()) {
				colorGroups_.push_back({bind.material, bind.parameter, UINT32_MAX});
				found = colorIndex.emplace(std::move(key), colorGroups_.size() - 1).first;
			}
			compiledColorBinds_.push_back(
				{static_cast<uint32_t>(found->second), static_cast<uint32_t>(expression), bind.color, bind.weight});
		}
		for (const ExpressionMaterialTextureTransformBind& bind : definition.textureTransformBinds) {
			if (bind.material == UINT32_MAX)
				continue;
			const auto key = std::make_tuple(bind.material, bind.uvParameter, bind.rotationParameter);
			auto found = transformIndex.find(key);
			if (found == transformIndex.end()) {
				transformGroups_.push_back({bind.material, bind.uvParameter, bind.rotationParameter, UINT32_MAX});
				found = transformIndex.emplace(std::move(key), transformGroups_.size() - 1).first;
			}
			compiledTransformBinds_.push_back(
				{static_cast<uint32_t>(found->second),
				 static_cast<uint32_t>(expression),
				 bind.offset,
				 bind.scale,
				 bind.rotation,
				 bind.texCoord,
				 bind.weight});
		}
	}
	colorAccumColor_.assign(colorGroups_.size(), {0.0f, 0.0f, 0.0f, 0.0f});
	colorAccumWeight_.assign(colorGroups_.size(), 0.0f);
	transformAccum_.assign(transformGroups_.size(), TransformAccum{});
	resolvedMaterialColors_.clear();
	resolvedMaterialColors_.reserve(colorGroups_.size());
	for (const ColorGroup& group : colorGroups_) {
		ResolvedMaterialColorBinding binding;
		binding.material = group.material;
		binding.parameter = group.parameter;
		binding.color = {0.0f, 0.0f, 0.0f, 0.0f};
		binding.weight = 0.0f;
		resolvedMaterialColors_.push_back(std::move(binding));
	}
	resolvedMaterialTransforms_.clear();
	resolvedMaterialTransforms_.reserve(transformGroups_.size());
	for (const TransformGroup& group : transformGroups_) {
		ResolvedMaterialTextureTransformBinding binding;
		binding.material = group.material;
		binding.uvParameter = group.uvParameter;
		binding.rotationParameter = group.rotationParameter;
		binding.offset = {0.0f, 0.0f};
		binding.scale = {0.0f, 0.0f};
		binding.rotation = 0.0f;
		binding.texCoord = 0.0f;
		binding.weight = 0.0f;
		resolvedMaterialTransforms_.push_back(std::move(binding));
	}
	materialBindingsCompiled_ = true;
	materialTargetsResolved_ = false;
	materialTargetBinder_ = nullptr;
}

Result<void> InstancePose::resolveMaterialTargets(ExpressionMaterialBinder* materialBinder) {
	for (ColorGroup& group : colorGroups_)
		group.target = UINT32_MAX;
	for (TransformGroup& group : transformGroups_)
		group.target = UINT32_MAX;
	if (materialBinder != nullptr) {
		for (ColorGroup& group : colorGroups_) {
			ResolvedMaterialColorBinding probe;
			probe.material = group.material;
			probe.parameter = group.parameter;
			auto resolved = materialBinder->resolveMaterialColorTarget(probe);
			if (!resolved)
				return makeError(resolved.error().message, resolved.error().code);
			group.target = *resolved;
		}
		for (TransformGroup& group : transformGroups_) {
			ResolvedMaterialTextureTransformBinding probe;
			probe.material = group.material;
			probe.uvParameter = group.uvParameter;
			probe.rotationParameter = group.rotationParameter;
			auto resolved = materialBinder->resolveMaterialTextureTransformTarget(probe);
			if (!resolved)
				return makeError(resolved.error().message, resolved.error().code);
			group.target = *resolved;
		}
	}
	materialTargetBinder_ = materialBinder;
	materialTargetsResolved_ = true;
	return {};
}

Result<void> InstancePose::applyMaterialBindings(ExpressionMaterialBinder* materialBinder) {
	std::fill(colorAccumColor_.begin(), colorAccumColor_.end(), eos::math::Vec4f{0.0f, 0.0f, 0.0f, 0.0f});
	std::fill(colorAccumWeight_.begin(), colorAccumWeight_.end(), 0.0f);
	for (const CompiledColorBind& bind : compiledColorBinds_) {
		const float expressionWeight =
			bind.expression < resolvedExpressionWeights_.size() ? resolvedExpressionWeights_[bind.expression] : 0.0f;
		const float contribution = std::max(0.0f, expressionWeight * bind.weight);
		if (contribution <= 0.0f)
			continue;
		colorAccumColor_[bind.group] = colorAccumColor_[bind.group] + bind.color * contribution;
		colorAccumWeight_[bind.group] += contribution;
	}
	for (size_t index = 0; index < resolvedMaterialColors_.size(); ++index) {
		ResolvedMaterialColorBinding& binding = resolvedMaterialColors_[index];
		eos::math::Vec4f color = colorAccumColor_[index];
		const float accumulated = colorAccumWeight_[index];
		if (accumulated > 0.0f)
			color = color / accumulated;
		binding.color = color;
		binding.weight = std::clamp(accumulated, 0.0f, 1.0f);
		binding.target = colorGroups_[index].target;
	}

	for (TransformAccum& accum : transformAccum_)
		accum = TransformAccum{};
	for (const CompiledTransformBind& bind : compiledTransformBinds_) {
		const float expressionWeight =
			bind.expression < resolvedExpressionWeights_.size() ? resolvedExpressionWeights_[bind.expression] : 0.0f;
		const float contribution = std::max(0.0f, expressionWeight * bind.weight);
		if (contribution <= 0.0f)
			continue;
		TransformAccum& accum = transformAccum_[bind.group];
		accum.offset = accum.offset + bind.offset * contribution;
		accum.scale = accum.scale + bind.scale * contribution;
		accum.rotation += bind.rotation * contribution;
		// UV set selection is discrete; the active target wins as a step.
		accum.texCoord = bind.texCoord;
		accum.weight += contribution;
	}
	for (size_t index = 0; index < resolvedMaterialTransforms_.size(); ++index) {
		ResolvedMaterialTextureTransformBinding& binding = resolvedMaterialTransforms_[index];
		const TransformAccum accum = transformAccum_[index];
		if (accum.weight > 0.0f) {
			binding.offset = accum.offset / accum.weight;
			binding.scale = accum.scale / accum.weight;
			binding.rotation = accum.rotation / accum.weight;
		} else {
			binding.offset = {0.0f, 0.0f};
			binding.scale = {0.0f, 0.0f};
			binding.rotation = 0.0f;
		}
		binding.texCoord = accum.texCoord;
		binding.weight = std::clamp(accum.weight, 0.0f, 1.0f);
		binding.target = transformGroups_[index].target;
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

Result<void> InstancePose::applyPoseData(Scene& scene) {
	if (!morphBindingsCompiled_)
		compileMorphBindings();

	if (!expressionBoundChannels_.empty()) {
		for (const uint32_t channel : expressionBoundChannels_)
			expressionMorphAccum_[channel] = 0.0f;
		for (const CompiledMorphBind& bind : compiledMorphBinds_) {
			const float expressionWeight = bind.expression < resolvedExpressionWeights_.size()
											   ? resolvedExpressionWeights_[bind.expression]
											   : 0.0f;
			if (expressionWeight <= 0.0f)
				continue;
			const float value = expressionWeight * bind.weight;
			if (value != 0.0f)
				expressionMorphAccum_[bind.channel] += value;
		}
		const size_t source = static_cast<size_t>(PoseSource::Expression);
		for (const uint32_t index : expressionBoundChannels_) {
			MorphChannel& channel = morphChannels_[index];
			channel.values[source] = expressionMorphAccum_[index];
			channel.modes[source] = 2;
		}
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

	if (nodeChannelOffsets_.size() != nodes_.size() + 1)
		nodeChannelOffsets_.assign(nodes_.size() + 1, 0);
	resolvedMorph_.resize(nodes_.size());
	const size_t expressionSource = static_cast<size_t>(PoseSource::Expression);
	for (size_t node = 0; node < nodes_.size(); ++node) {
		const uint32_t begin = nodeChannelOffsets_[node];
		const uint32_t end = nodeChannelOffsets_[node + 1];
		bool active = false;
		for (uint32_t index = begin; index < end && !active; ++index) {
			for (const uint8_t mode : morphChannels_[index].modes) {
				if (mode != 0) {
					active = true;
					break;
				}
			}
		}
		if (!active && appliedMorphNodes_[node] == 0)
			continue;
		uint32_t maxTarget = 0;
		for (uint32_t index = begin; index < end; ++index)
			maxTarget = std::max(maxTarget, morphChannels_[index].target + 1);
		std::vector<float>& weights = resolvedMorph_[node];
		weights.assign(maxTarget, 0.0f);
		for (uint32_t index = begin; index < end; ++index) {
			const MorphChannel& channel = morphChannels_[index];
			const bool boundToExpression = channel.modes[expressionSource] != 0;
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
		appliedMorphNodes_[node] = active ? 1 : 0;
	}
	return {};
}

Result<void> InstancePose::apply(Scene& scene, ExpressionMaterialBinder* materialBinder) {
	if (!bound_)
		return {};
	const bool binderChanged = materialBinder != lastBinder_;
	if (!dirty_ && !expressionDirty_ && !binderChanged)
		return {};

	if (dirty_ || expressionDirty_) {
		resolveExpressionWeights();
		if (auto result = applyPoseData(scene); !result)
			return result;
		dirty_ = false;
	}
	const bool compiledMaterialBindings = !materialBindingsCompiled_;
	if (compiledMaterialBindings)
		compileMaterialBindings();
	const bool resolvedTargets = materialBinder != materialTargetBinder_ || !materialTargetsResolved_;
	if (resolvedTargets) {
		if (auto result = resolveMaterialTargets(materialBinder); !result)
			return result;
	}
	if (expressionDirty_ || binderChanged || compiledMaterialBindings || resolvedTargets) {
		if (auto result = applyMaterialBindings(materialBinder); !result)
			return result;
	}
	expressionDirty_ = false;
	lastBinder_ = materialBinder;
	return {};
}

} // namespace eos::world
