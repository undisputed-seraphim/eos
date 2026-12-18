#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/containers.h"
#include "eos/material/package.h"

namespace eos::render {

// Render-pass types own attachments, load/store ops and sample counts. They are
// deliberately separate from material pass kinds: outline, overlay and eyebrow
// draw inside the forward render pass.
enum class RenderPassType : uint8_t {
	Shadow,
	Prepass,
	Forward,
	Output,
	Edges,
	Bloom,
	DepthPrepass,
};

// Resource owner for cache identity. Engine post passes do not belong to a
// material definition but still use the same dense-id registry.
enum class PipelineOwner : uint8_t {
	Material,
	Output,
	Edge,
	EdgeMask,
	BloomDown,
	BloomUp,
};

inline constexpr uint32_t kPipelineVertexAttributeLimit = 16;

struct PipelineVertexAttribute {
	uint32_t stream = 0;
	uint32_t location = 0;
	uint32_t offset = 0;
	wgpu::VertexFormat format = wgpu::VertexFormat::Float32x3;

	[[nodiscard]] friend constexpr bool
	operator==(const PipelineVertexAttribute&, const PipelineVertexAttribute&) noexcept = default;
};

struct PipelineVertexLayout {
	uint32_t count = 0;
	std::array<PipelineVertexAttribute, kPipelineVertexAttributeLimit> attributes{};

	[[nodiscard]] friend constexpr bool
	operator==(const PipelineVertexLayout&, const PipelineVertexLayout&) noexcept = default;
};

// Canonical identity of a created render pipeline. This replaces the packed
// uint64_t material key: every field that changes the generated pipeline is a
// named member, and the hash follows the member list through Boost.Describe.
struct PipelineDesc {
	// UINT32_MAX marks an engine-owned pipeline (fallback prepass/shadow, output
	// or post passes) that no definition owns.
	uint32_t definition = UINT32_MAX;
	PipelineOwner owner = PipelineOwner::Material;
	material::PassKind passKind = material::PassKind::Forward;
	uint32_t featureMask = 0;
	// Content identity of the vertex/fragment shader pair. Post passes share
	// owner/render-state fields, so this keeps distinct shaders from aliasing
	// even when their pipeline state happens to match.
	uint64_t shader = 0;
	RenderPassType renderPass = RenderPassType::Forward;
	wgpu::TextureFormat colorFormat = wgpu::TextureFormat::Undefined;
	wgpu::TextureFormat depthFormat = wgpu::TextureFormat::Undefined;
	uint32_t sampleCount = 1;
	PipelineVertexLayout vertexLayout{};
	wgpu::CullMode cull = wgpu::CullMode::Back;
	bool depthTest = true;
	bool depthWrite = true;
	// Depth test uses Equal instead of the default Greater for forward draws
	// consumed by a depth-only prepass.
	bool depthCompareEqual = false;
	material::BlendMode blend = material::BlendMode::Opaque;
	uint32_t colorWriteMask = 0xF;
	material::StencilState stencil{};
	uint32_t overrideRevision = 0;

	[[nodiscard]] friend constexpr bool operator==(const PipelineDesc&, const PipelineDesc&) noexcept = default;
};

BOOST_DESCRIBE_STRUCT(PipelineVertexAttribute, (), (stream, location, offset, format))
BOOST_DESCRIBE_STRUCT(PipelineVertexLayout, (), (count, attributes))
BOOST_DESCRIBE_STRUCT(
	PipelineDesc,
	(),
	(definition,
	 owner,
	 passKind,
	 featureMask,
	 shader,
	 renderPass,
	 colorFormat,
	 depthFormat,
	 sampleCount,
	 vertexLayout,
	 cull,
	 depthTest,
	 depthWrite,
	 depthCompareEqual,
	 blend,
	 colorWriteMask,
	 stencil,
	 overrideRevision))

// Deterministic content hash for a compiled shader pair. Includes entry-point
// names so renamed entry points never alias at the pipeline-identity level.
[[nodiscard]] uint64_t shaderContentHash(
	std::string_view vertexEntry,
	std::string_view vertexWgsl,
	std::string_view fragmentEntry,
	std::string_view fragmentWgsl) noexcept;

[[nodiscard]] inline size_t hash_value(const PipelineVertexAttribute& value) noexcept {
	return eos::hashDescribe(value);
}
[[nodiscard]] inline size_t hash_value(const PipelineVertexLayout& value) noexcept { return eos::hashDescribe(value); }
[[nodiscard]] inline size_t hash_value(const PipelineDesc& value) noexcept { return eos::hashDescribe(value); }

[[nodiscard]] constexpr material::StencilFaceState normalizeStencilFace(material::StencilFaceState face) noexcept {
	if (face.compare == wgpu::CompareFunction::Undefined)
		face.compare = wgpu::CompareFunction::Always;
	if (face.failOp == wgpu::StencilOperation::Undefined)
		face.failOp = wgpu::StencilOperation::Keep;
	if (face.depthFailOp == wgpu::StencilOperation::Undefined)
		face.depthFailOp = wgpu::StencilOperation::Keep;
	if (face.passOp == wgpu::StencilOperation::Undefined)
		face.passOp = wgpu::StencilOperation::Keep;
	return face;
}

// Undefined enum values are never valid pipeline state. Normalize them before
// hashing or inserting so two descriptors that mean the same state agree.
inline void normalize(PipelineDesc& desc) noexcept {
	if (desc.cull == wgpu::CullMode::Undefined)
		desc.cull = wgpu::CullMode::Back;
	desc.stencil.front = normalizeStencilFace(desc.stencil.front);
	desc.stencil.back = normalizeStencilFace(desc.stencil.back);
	// The stencil reference is dynamic state. Materials that differ only in
	// their authored reference must share one pipeline.
	desc.stencil.reference = 0;
}

// Dense pipeline ids with per-slot generations. Ids are cache keys; a slot is
// reused only after its generation has advanced so an async completion callback
// from the old pipeline is dropped.
class PipelineRegistry {
public:
	struct Entry {
		uint32_t id = UINT32_MAX;
		uint32_t generation = 0;

		[[nodiscard]] constexpr explicit operator bool() const noexcept { return id != UINT32_MAX; }
		[[nodiscard]] friend constexpr bool operator==(const Entry&, const Entry&) noexcept = default;
	};

	struct CountSummary {
		// Distinct (definition, passKind, featureMask) keys.
		uint32_t variants = 0;
		// Total PipelineDesc entries including render-state permutations.
		uint32_t statePermutations = 0;
	};

	// Inserts the descriptor if needed and returns its stable id/generation.
	[[nodiscard]] Entry intern(PipelineDesc desc);
	[[nodiscard]] Entry find(const PipelineDesc& desc) const;
	// Erases one descriptor and returns the id whose slot was freed.
	std::optional<uint32_t> erase(const PipelineDesc& desc);
	// Erases every entry owned by a definition and returns their ids so the
	// caller can drop the matching cache entries.
	[[nodiscard]] std::vector<uint32_t> takeDefinition(uint32_t definition);
	// Erases every entry owned by an engine post-pass owner.
	[[nodiscard]] std::vector<uint32_t> takeOwner(PipelineOwner owner);

	[[nodiscard]] uint32_t generation(uint32_t id) const noexcept;
	// Monotonic token bumped whenever an entry is added or removed. Consumers
	// cache derived pipeline ids and compare this to detect invalidation.
	[[nodiscard]] uint64_t revision() const noexcept { return revision_; }
	[[nodiscard]] CountSummary countForDefinition(uint32_t definition) const noexcept;
	[[nodiscard]] size_t size() const noexcept { return byDesc_.size(); }
	[[nodiscard]] size_t slotCount() const noexcept { return slots_.size(); }

private:
	struct Slot {
		PipelineDesc desc;
		uint32_t generation = 0;
		bool live = false;
	};

	std::vector<Slot> slots_;
	std::vector<uint32_t> freeSlots_;
	FlatMap<PipelineDesc, uint32_t> byDesc_;
	uint64_t revision_ = 0;
};

} // namespace eos::render
