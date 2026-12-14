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

// Engine-owned group 3: persistent ObjectData slots, joint and morph palettes,
// and the per-frame instance-index map. Static/non-morph variants may omit the
// optional bindings; the runtime still provides valid defaults.
inline constexpr std::array<eos::material::LayoutBinding, 6> kEngineGroup3Bindings{{
	{
		.binding = 0,
		.kind = eos::material::BindingKind::StorageBuffer,
		.visibility = kVertexFragmentStage,
		.readOnly = true,
		.minBindingSize = 160,
	},
	{
		.binding = 1,
		.kind = eos::material::BindingKind::StorageBuffer,
		.visibility = static_cast<uint32_t>(wgpu::ShaderStage::Vertex),
		.readOnly = true,
		.minBindingSize = 64,
	},
	{
		.binding = 2,
		.kind = eos::material::BindingKind::StorageBuffer,
		.visibility = static_cast<uint32_t>(wgpu::ShaderStage::Vertex),
		.readOnly = true,
		.minBindingSize = 48,
	},
	{
		.binding = 3,
		.kind = eos::material::BindingKind::StorageBuffer,
		.visibility = static_cast<uint32_t>(wgpu::ShaderStage::Vertex),
		.readOnly = true,
		.minBindingSize = 4,
	},
	{
		.binding = 4,
		.kind = eos::material::BindingKind::StorageBuffer,
		.visibility = static_cast<uint32_t>(wgpu::ShaderStage::Vertex),
		.readOnly = true,
		.minBindingSize = 4,
	},
	{
		.binding = 5,
		.kind = eos::material::BindingKind::StorageBuffer,
		.visibility = static_cast<uint32_t>(wgpu::ShaderStage::Vertex),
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

} // namespace eos::render
