#pragma once

#include <array>
#include <cstdint>
#include <span>

#include "eos/material/package.h"

namespace eos::render {

inline constexpr uint32_t kVertexFragmentStage =
	static_cast<uint32_t>(wgpu::ShaderStage::Vertex) | static_cast<uint32_t>(wgpu::ShaderStage::Fragment);
inline constexpr uint32_t kFragmentStage = static_cast<uint32_t>(wgpu::ShaderStage::Fragment);

// Engine-owned group 0 for forward/prepass pipelines: the view uniform plus the
// CSM depth array and its comparison sampler. Shadow pipelines use the same
// layout and bind a placeholder depth array, so there is one layout and two
// bind groups (scene and shadow-casting). Materials may use a subset of these
// bindings, but cannot change their kind, size or visibility.
inline constexpr std::array<eos::material::LayoutBinding, 3> kEngineGroup0Bindings{{
	{
		.binding = 0,
		.kind = eos::material::BindingKind::UniformBuffer,
		.visibility = kVertexFragmentStage,
		.minBindingSize = 512,
	},
	{
		.binding = 1,
		.kind = eos::material::BindingKind::Texture,
		.visibility = kFragmentStage,
		.sampleType = wgpu::TextureSampleType::Depth,
		.viewDimension = wgpu::TextureViewDimension::e2DArray,
	},
	{
		.binding = 2,
		.kind = eos::material::BindingKind::Sampler,
		.visibility = kFragmentStage,
		.samplerType = wgpu::SamplerBindingType::Comparison,
	},
}};

// Engine-owned group 1: one dynamically-offset PassParams entry per scene pass.
inline constexpr std::array<eos::material::LayoutBinding, 1> kEngineGroup1Bindings{{
	{
		.binding = 0,
		.kind = eos::material::BindingKind::UniformBuffer,
		.visibility = kVertexFragmentStage,
		.minBindingSize = 128,
	},
}};

// Engine-owned group 3 (bind groups v3): persistent ObjectData slots, the
// per-frame instance-index map and character overrides. Deformation resources
// (joint palettes, sparse morphs, active weights) live in the pre-deform
// compute pass's own bind group.
inline constexpr std::array<eos::material::LayoutBinding, 3> kEngineGroup3Bindings{{
	{
		.binding = 0,
		.kind = eos::material::BindingKind::StorageBuffer,
		.visibility = kVertexFragmentStage,
		.readOnly = true,
		.minBindingSize = 144,
	},
	{
		.binding = 1,
		.kind = eos::material::BindingKind::StorageBuffer,
		.visibility = static_cast<uint32_t>(wgpu::ShaderStage::Vertex),
		.readOnly = true,
		.minBindingSize = 4,
	},
	{
		.binding = 2,
		.kind = eos::material::BindingKind::StorageBuffer,
		.visibility = kVertexFragmentStage,
		.readOnly = true,
		.minBindingSize = 48,
	},
}};

// Shared prepass group 2: the engine-owned prepass material contract.
inline constexpr std::array<eos::material::LayoutBinding, 3> kPrepassGroup2Bindings{{
	{
		.binding = 0,
		.kind = eos::material::BindingKind::UniformBuffer,
		.visibility = kFragmentStage,
		.minBindingSize = 32,
	},
	{
		.binding = 1,
		.kind = eos::material::BindingKind::Texture,
		.visibility = kFragmentStage,
		.sampleType = wgpu::TextureSampleType::Float,
		.viewDimension = wgpu::TextureViewDimension::e2D,
	},
	{
		.binding = 2,
		.kind = eos::material::BindingKind::Sampler,
		.visibility = kFragmentStage,
		.samplerType = wgpu::SamplerBindingType::Filtering,
	},
}};

[[nodiscard]] constexpr std::span<const eos::material::LayoutBinding> engineGroup0Bindings() noexcept {
	return kEngineGroup0Bindings;
}

[[nodiscard]] constexpr std::span<const eos::material::LayoutBinding> engineGroup1Bindings() noexcept {
	return kEngineGroup1Bindings;
}

[[nodiscard]] constexpr std::span<const eos::material::LayoutBinding> engineGroup3Bindings() noexcept {
	return kEngineGroup3Bindings;
}

[[nodiscard]] constexpr std::span<const eos::material::LayoutBinding> prepassGroup2Bindings() noexcept {
	return kPrepassGroup2Bindings;
}

// WebGPU Core guarantees maxStorageBuffersPerShaderStage = 8. The engine-owned
// groups 0 and 3 use at most 3 vertex-stage and 1 fragment-stage storage
// bindings, leaving at least 4 for a material pack on either stage.
inline constexpr uint32_t kMaxStorageBuffersPerShaderStage = 8;

template <class Group>
[[nodiscard]] constexpr uint32_t storageBindingsForStage(std::span<const Group> bindings, uint32_t stage) noexcept {
	uint32_t count = 0;
	for (const auto& binding : bindings) {
		if (binding.kind == eos::material::BindingKind::StorageBuffer && (binding.visibility & stage) != 0)
			++count;
	}
	return count;
}

inline constexpr uint32_t kEngineVertexStorageBindings =
	storageBindingsForStage(
		std::span<const eos::material::LayoutBinding>(kEngineGroup0Bindings),
		static_cast<uint32_t>(wgpu::ShaderStage::Vertex)) +
	storageBindingsForStage(
		std::span<const eos::material::LayoutBinding>(kEngineGroup3Bindings),
		static_cast<uint32_t>(wgpu::ShaderStage::Vertex));
inline constexpr uint32_t kEngineFragmentStorageBindings =
	storageBindingsForStage(
		std::span<const eos::material::LayoutBinding>(kEngineGroup0Bindings),
		static_cast<uint32_t>(wgpu::ShaderStage::Fragment)) +
	storageBindingsForStage(
		std::span<const eos::material::LayoutBinding>(kEngineGroup3Bindings),
		static_cast<uint32_t>(wgpu::ShaderStage::Fragment));

static_assert(kEngineVertexStorageBindings <= 3, "vertex-stage engine storage budget exceeded");
static_assert(kEngineFragmentStorageBindings <= 4, "fragment-stage engine storage budget exceeded");

} // namespace eos::render
