#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "eos/core/error.h"
#include "eos/core/math.h"
#include "eos/world/animation.h"
#include "eos/world/entity.h"
#include "eos/world/renderable.h"
#include "eos/world/scene.h"

namespace eos::world {

enum class PoseSource : uint32_t {
	Clip = 0,
	Expression = 1,
	LookAt = 2,
	Procedural = 3,
	Count = 4,
};

enum class ExpressionOverride : uint8_t {
	None,
	Block,
	Blend,
};

enum class ExpressionCategory : uint8_t {
	None,
	Blink,
	LookAt,
	Mouth,
};

struct ExpressionMorphBind {
	uint32_t node = 0;
	uint32_t target = 0;
	float weight = 1.0f;
};

struct ExpressionMaterialColorBind {
	uint32_t material = UINT32_MAX;
	std::string parameter;
	eos::math::Vec4f color{1.0f, 1.0f, 1.0f, 1.0f};
	float weight = 1.0f;
};

struct ExpressionMaterialTextureTransformBind {
	uint32_t material = UINT32_MAX;
	std::string uvParameter;
	std::string rotationParameter;
	eos::math::Vec2f offset{0.0f, 0.0f};
	eos::math::Vec2f scale{1.0f, 1.0f};
	float rotation = 0.0f;
	float texCoord = 0.0f;
	float weight = 1.0f;
};

// One VRM expression preset or custom expression. Preset names infer their
// blink/look-at/mouth category unless category is set explicitly.
struct ExpressionDefinition {
	std::string name;
	bool preset = false;
	ExpressionCategory category = ExpressionCategory::None;
	bool binary = false;
	ExpressionOverride overrideBlink = ExpressionOverride::None;
	ExpressionOverride overrideLookAt = ExpressionOverride::None;
	ExpressionOverride overrideMouth = ExpressionOverride::None;
	std::vector<ExpressionMorphBind> morphBinds;
	std::vector<ExpressionMaterialColorBind> materialColorBinds;
	std::vector<ExpressionMaterialTextureTransformBind> textureTransformBinds;
};

struct ResolvedMaterialColorBinding {
	uint32_t material = UINT32_MAX;
	std::string parameter;
	eos::math::Vec4f color{1.0f, 1.0f, 1.0f, 1.0f};
	float weight = 0.0f;
	// Binder-assigned token for an eagerly resolved material clone and
	// parameter address. UINT32_MAX means the binder has no pre-resolved
	// target and will resolve the legacy material/parameter fields itself.
	uint32_t target = UINT32_MAX;
};

struct ResolvedMaterialTextureTransformBinding {
	uint32_t material = UINT32_MAX;
	std::string uvParameter;
	std::string rotationParameter;
	eos::math::Vec2f offset{0.0f, 0.0f};
	eos::math::Vec2f scale{1.0f, 1.0f};
	float rotation = 0.0f;
	float texCoord = 0.0f;
	float weight = 0.0f;
	uint32_t target = UINT32_MAX;
};

// Receives resolved expression material bindings. Per-instance material
// overrides implement this so binds never touch shared material resources.
class ExpressionMaterialBinder {
public:
	virtual ~ExpressionMaterialBinder() = default;
	virtual eos::Result<void> applyMaterialColor(const ResolvedMaterialColorBinding& binding) = 0;
	virtual eos::Result<void> applyMaterialTextureTransform(const ResolvedMaterialTextureTransformBinding& binding) = 0;
	// Resolve a unique expression binding target once so apply() does not
	// rebuild material handles or string-keyed parameter lookups every frame.
	// The default implementation returns UINT32_MAX (no token) for simple
	// binders such as test capture sinks.
	virtual eos::Result<uint32_t> resolveMaterialColorTarget(const ResolvedMaterialColorBinding& binding) {
		(void)binding;
		return uint32_t{UINT32_MAX};
	}
	virtual eos::Result<uint32_t>
	resolveMaterialTextureTransformTarget(const ResolvedMaterialTextureTransformBinding& binding) {
		(void)binding;
		return uint32_t{UINT32_MAX};
	}
};

struct MorphTargetBase {
	uint32_t node = 0;
	uint32_t target = 0;
	float baseWeight = 0.0f;
};

// Per-instance local TRS buffer plus morph channels keyed by (node, target).
// Sources accumulate in a fixed order (clip, expression, look-at, procedural)
// and expressions apply binary and override rules before accumulation. One
// apply step writes only the transforms, renderables and material bindings
// touched by a source; spring bones run afterward.
class InstancePose {
public:
	void bind(
		const Scene& scene,
		std::span<const Entity> nodes,
		std::span<const std::vector<Entity>> nodeRenderables = {},
		std::span<const MorphTargetBase> morphTargets = {});
	[[nodiscard]] bool bound() const noexcept { return bound_; }

	void clearSource(PoseSource source);
	void setLocal(PoseSource source, uint32_t node, const AnimationBasePose& pose);
	void setMorph(PoseSource source, uint32_t node, uint32_t target, float value, bool additive = false);
	void setClipSamples(std::span<const AnimationSample> samples, std::span<const float> weights);

	void setExpressions(std::span<const ExpressionDefinition> definitions);
	[[nodiscard]] std::span<const ExpressionDefinition> expressions() const noexcept { return expressions_; }
	void setExpressionWeight(std::string_view name, float weight);
	void clearExpressionWeights();
	[[nodiscard]] float expressionWeight(std::string_view name) const noexcept;
	[[nodiscard]] std::span<const float> resolvedExpressionWeights() const noexcept {
		return resolvedExpressionWeights_;
	}

	eos::Result<void> apply(Scene& scene, ExpressionMaterialBinder* materialBinder = nullptr);

private:
	[[nodiscard]] static uint64_t morphKey(uint32_t node, uint32_t target) noexcept {
		return (static_cast<uint64_t>(node) << 32) | target;
	}
	[[nodiscard]] static ExpressionCategory categoryFor(const ExpressionDefinition& definition) noexcept;

	struct LocalSource {
		std::vector<std::optional<AnimationBasePose>> overrides;
	};
	struct MorphChannel {
		uint32_t node = 0;
		uint32_t target = 0;
		float base = 0.0f;
		std::array<float, static_cast<size_t>(PoseSource::Count)> values{};
		std::array<uint8_t, static_cast<size_t>(PoseSource::Count)> modes{};
	};
	struct CompiledMorphBind {
		uint32_t expression = 0;
		uint32_t channel = 0;
		float weight = 1.0f;
	};
	struct CompiledColorBind {
		uint32_t group = 0;
		uint32_t expression = 0;
		eos::math::Vec4f color{};
		float weight = 0.0f;
	};
	struct CompiledTransformBind {
		uint32_t group = 0;
		uint32_t expression = 0;
		eos::math::Vec2f offset{};
		eos::math::Vec2f scale{};
		float rotation = 0.0f;
		float texCoord = 0.0f;
		float weight = 0.0f;
	};
	struct ColorGroup {
		uint32_t material = UINT32_MAX;
		std::string parameter;
		uint32_t target = UINT32_MAX;
	};
	struct TransformGroup {
		uint32_t material = UINT32_MAX;
		std::string uvParameter;
		std::string rotationParameter;
		uint32_t target = UINT32_MAX;
	};
	struct TransformAccum {
		eos::math::Vec2f offset{0.0f, 0.0f};
		eos::math::Vec2f scale{0.0f, 0.0f};
		float rotation = 0.0f;
		float texCoord = 0.0f;
		float weight = 0.0f;
	};

	[[nodiscard]] uint32_t findMorphChannelIndex(uint32_t node, uint32_t target) const noexcept;
	uint32_t ensureMorphChannelIndex(uint32_t node, uint32_t target);
	void compileMorphBindings();
	void compileMaterialBindings();
	eos::Result<void> resolveMaterialTargets(ExpressionMaterialBinder* materialBinder);
	void resolveExpressionWeights();
	eos::Result<void> applyMaterialBindings(ExpressionMaterialBinder* materialBinder);
	eos::Result<void> applyPoseData(Scene& scene);

	std::vector<Entity> nodes_;
	std::vector<std::vector<Entity>> nodeRenderables_;
	std::vector<AnimationBasePose> basePose_;
	std::array<LocalSource, static_cast<size_t>(PoseSource::Count)> localSources_;
	std::vector<MorphChannel> morphChannels_;
	// Half-open [offsets[node], offsets[node + 1]) range of channels for a node.
	std::vector<uint32_t> nodeChannelOffsets_;
	std::vector<std::vector<float>> resolvedMorph_;
	std::vector<uint8_t> appliedLocalNodes_;
	std::vector<uint8_t> appliedMorphNodes_;
	std::vector<ExpressionDefinition> expressions_;
	std::vector<float> expressionWeights_;
	std::vector<float> resolvedExpressionWeights_;
	std::vector<CompiledMorphBind> compiledMorphBinds_;
	std::vector<uint32_t> expressionBoundChannels_;
	std::vector<float> expressionMorphAccum_;
	bool morphBindingsCompiled_ = false;
	std::vector<ColorGroup> colorGroups_;
	std::vector<TransformGroup> transformGroups_;
	std::vector<CompiledColorBind> compiledColorBinds_;
	std::vector<CompiledTransformBind> compiledTransformBinds_;
	std::vector<eos::math::Vec4f> colorAccumColor_;
	std::vector<float> colorAccumWeight_;
	std::vector<TransformAccum> transformAccum_;
	std::vector<ResolvedMaterialColorBinding> resolvedMaterialColors_;
	std::vector<ResolvedMaterialTextureTransformBinding> resolvedMaterialTransforms_;
	bool materialBindingsCompiled_ = false;
	bool materialTargetsResolved_ = false;
	const ExpressionMaterialBinder* materialTargetBinder_ = nullptr;
	const ExpressionMaterialBinder* lastBinder_ = nullptr;
	bool dirty_ = true;
	bool expressionDirty_ = true;
	bool bound_ = false;
};

} // namespace eos::world
