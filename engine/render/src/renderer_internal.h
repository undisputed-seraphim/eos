#pragma once

#include <array>
#include <cstdint>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/error.h"
#include "eos/material/package.h"
#include "eos/render/pipeline_desc.h"

namespace eos::render {

[[nodiscard]] uint32_t declaredPipelinesFor(const MaterialDefinition& definition) noexcept;

namespace detail {

[[nodiscard]] uint32_t vertexStreamStride(uint32_t stream) noexcept;
[[nodiscard]] Result<std::array<int8_t, kVertexStreamCount>>
vertexStreamSlots(const eos::material::VariantDesc& variant);

struct VertexLayoutStorage {
	std::array<std::array<wgpu::VertexAttribute, kMaxVertexStreamAttributes>, kVertexStreamCount> attributes{};
	std::array<uint32_t, kVertexStreamCount> counts{};
	std::array<wgpu::VertexBufferLayout, kVertexStreamCount> buffers{};
	uint32_t bufferCount = 0;
	PipelineVertexLayout key;
};

[[nodiscard]] Result<void> buildVertexLayouts(
	const eos::material::VariantDesc& variant,
	const std::array<int8_t, kVertexStreamCount>& slots,
	VertexLayoutStorage& out);

} // namespace detail
} // namespace eos::render
