#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/error.h"
#include "eos/gpu/pipeline_cache.h"
#include "eos/material/package.h"
#include "eos/render/material_registry.h"
#include "eos/render/pipeline_desc.h"

namespace eos::render {

// Describes one binding in a fullscreen post pass. Resources are pulled from a
// FullscreenPassBindings snapshot supplied by the renderer at bind time.
enum class FullscreenBindingKind : uint8_t {
	UniformBuffer,
	StorageBuffer,
	Texture,
	Sampler,
};

struct FullscreenPassBindingSpec {
	uint32_t binding = 0;
	FullscreenBindingKind kind = FullscreenBindingKind::Texture;
	// View index for Texture, buffer index for Uniform/StorageBuffer.
	uint32_t resource = 0;
	// Explicit binding size for uniform buffers; zero means the whole buffer.
	uint64_t size = 0;
};

struct FullscreenPassGroupSpec {
	std::array<FullscreenPassBindingSpec, 6> bindings{};
	uint32_t bindingCount = 0;
};

struct FullscreenPassConfig {
	std::string label;
	PipelineOwner owner = PipelineOwner::Output;
	RenderPassType renderPass = RenderPassType::Output;
	material::BlendMode blend = material::BlendMode::Opaque;
	std::string materialName;
	std::array<FullscreenPassGroupSpec, 2> groups{};
	uint32_t groupCount = 1;
	uint32_t maxCachedBindGroupsPerGroup = 16;
};

struct FullscreenPassBindings {
	std::array<wgpu::TextureView, 4> views{};
	std::array<wgpu::Buffer, 2> buffers{};
	std::array<uint64_t, 2> bufferOffsets{};
	wgpu::Sampler sampler;
};

// Owns one fullscreen post-pass material pack: its shader modules, bind-group
// and pipeline layouts, pipeline descriptor template, and source-view-keyed
// bind-group cache. Renderer post passes are thin instances of this helper.
class FullscreenPass {
public:
	static constexpr size_t kMaxCachedBindGroupsPerGroup = 16;

	FullscreenPass() = default;
	~FullscreenPass() = default;
	FullscreenPass(const FullscreenPass&) = delete;
	FullscreenPass& operator=(const FullscreenPass&) = delete;
	FullscreenPass(FullscreenPass&&) = delete;
	FullscreenPass& operator=(FullscreenPass&&) = delete;

	[[nodiscard]] Result<void> initialize(wgpu::Device device, std::string_view json, FullscreenPassConfig config);
	[[nodiscard]] Result<void> reload(wgpu::Device device, std::string_view json);
	// Rebuilds this pass from an already parsed library. Used by initialize and
	// reload so post packs follow the same validation/invalidation path.
	[[nodiscard]] Result<void> replaceLibrary(wgpu::Device device, eos::material::Library library);

	void release() noexcept;

	[[nodiscard]] bool configured() const noexcept { return material_ != nullptr && pass_ != nullptr; }
	[[nodiscard]] std::string_view libraryName() const noexcept { return libraryName_; }
	[[nodiscard]] std::string_view materialName() const noexcept { return config_.materialName; }
	[[nodiscard]] PipelineOwner owner() const noexcept { return config_.owner; }
	[[nodiscard]] const char* label() const noexcept { return config_.label.c_str(); }

	[[nodiscard]] Result<PipelineRef> requestPipeline(
		wgpu::Device device,
		PipelineRegistry& registry,
		eos::gpu::PipelineCache& pipelines,
		wgpu::TextureFormat colorFormat) const;
	[[nodiscard]] Result<wgpu::BindGroup>
	ensureBindGroup(wgpu::Device device, uint32_t group, const FullscreenPassBindings& inputs, bool* created = nullptr);
	// Advances the cache epoch and drops bind groups that were not used in the
	// previous frame (for example after a target resize).
	void beginFrame() noexcept;
	[[nodiscard]] size_t cachedBindGroupCount(uint32_t group) const noexcept;
	[[nodiscard]] uint32_t maxCachedBindGroupsPerGroup() const noexcept { return config_.maxCachedBindGroupsPerGroup; }

private:
	struct BindGroupKey {
		std::array<uintptr_t, 4> views{};
		std::array<uintptr_t, 2> buffers{};
		std::array<uint64_t, 2> offsets{};
		uintptr_t sampler = 0;

		[[nodiscard]] friend constexpr bool operator==(const BindGroupKey&, const BindGroupKey&) noexcept = default;
	};
	struct CachedBindGroup {
		BindGroupKey key;
		wgpu::BindGroup group;
		uint64_t lastUsedFrame = 0;
	};

	[[nodiscard]] Result<void>
	build(wgpu::Device device, eos::material::Library library, const FullscreenPassConfig& config);

	FullscreenPassConfig config_;
	std::optional<eos::material::Library> library_;
	std::string libraryName_;
	const eos::material::MaterialDesc* material_ = nullptr;
	const eos::material::PassDesc* pass_ = nullptr;
	wgpu::ShaderModule vertexModule_;
	wgpu::ShaderModule fragmentModule_;
	std::array<wgpu::BindGroupLayout, 2> groupLayouts_{};
	wgpu::PipelineLayout pipelineLayout_;
	PipelineDesc pipelineTemplate_;
	std::array<std::vector<CachedBindGroup>, 2> bindGroupCaches_;
	uint64_t frame_ = 0;
};

} // namespace eos::render
