#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include <webgpu/webgpu_cpp.h>

#include "eos/gpu/stats.h"
#include "eos/gpu/timestamp_queries.h"

namespace eos::render {

inline constexpr uint32_t kTransientIdleFrames = 3;

struct FrameTextureHandle {
	uint32_t index = UINT32_MAX;

	[[nodiscard]] constexpr explicit operator bool() const noexcept { return index != UINT32_MAX; }
	[[nodiscard]] friend constexpr bool
	operator==(const FrameTextureHandle&, const FrameTextureHandle&) noexcept = default;
};

struct FrameBufferHandle {
	uint32_t index = UINT32_MAX;

	[[nodiscard]] constexpr explicit operator bool() const noexcept { return index != UINT32_MAX; }
	[[nodiscard]] friend constexpr bool
	operator==(const FrameBufferHandle&, const FrameBufferHandle&) noexcept = default;
};

struct TextureDesc {
	wgpu::TextureFormat format = wgpu::TextureFormat::Undefined;
	uint32_t width = 1;
	uint32_t height = 1;
	uint32_t depthOrArrayLayers = 1;
	uint32_t mipLevelCount = 1;
	uint32_t sampleCount = 1;
	wgpu::TextureDimension dimension = wgpu::TextureDimension::e2D;
	wgpu::TextureUsage usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
	std::string_view label;
};

struct BufferDesc {
	uint64_t size = 0;
	wgpu::BufferUsage usage = wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst;
	std::string_view label;
};

class FrameGraph;

struct PassContext {
	PassContext(FrameGraph& frameGraph, wgpu::CommandEncoder& commandEncoder)
		: graph(frameGraph)
		, encoder(commandEncoder) {}

	FrameGraph& graph;
	wgpu::CommandEncoder& encoder;

	[[nodiscard]] wgpu::TextureView view(FrameTextureHandle handle) const;
	[[nodiscard]] wgpu::Texture texture(FrameTextureHandle handle) const;
	[[nodiscard]] wgpu::Buffer buffer(FrameBufferHandle handle) const;
	[[nodiscard]] bool hasTimestamps() const noexcept { return static_cast<bool>(timestampQuerySet_); }
	// Descriptor-ready timestamp writes for this pass. Calling this marks the
	// pass's timing pair as consumed so unconsumed pairs are dropped.
	[[nodiscard]] wgpu::PassTimestampWrites timestampWrites(bool writeBegin = true, bool writeEnd = true) noexcept;

private:
	friend class FrameGraph;
	wgpu::QuerySet timestampQuerySet_;
	uint32_t timestampBegin_ = wgpu::kQuerySetIndexUndefined;
	uint32_t timestampEnd_ = wgpu::kQuerySetIndexUndefined;
	bool timestampConsumed_ = false;
};

class PassBuilder {
public:
	PassBuilder(FrameGraph& graph, size_t index)
		: graph_(graph)
		, index_(index) {}

	PassBuilder& read(FrameTextureHandle handle);
	PassBuilder& write(FrameTextureHandle handle);
	PassBuilder& read(FrameBufferHandle handle);
	PassBuilder& write(FrameBufferHandle handle);
	PassBuilder& sideEffect();
	PassBuilder& execute(std::function<void(PassContext&)> callback);

private:
	FrameGraph& graph_;
	size_t index_;
};

// Frame graph: ordered render and compute passes, first-class transient/imported
// textures and buffers, dead-pass culling and descriptor-keyed descriptor pools.
// Transients reuse pooled resources only when their pass lifetimes do not
// overlap in a frame. Pooled resources are evicted after kTransientIdleFrames
// unused frames. Imported resources are never pooled or aliased.
class FrameGraph {
public:
	friend class PassBuilder;

	explicit FrameGraph(wgpu::Device device = {});

	void setTimestampQueries(eos::gpu::TimestampQueries* timestamps) noexcept { timestamps_ = timestamps; }
	void setStats(eos::gpu::FrameStats* stats) noexcept { stats_ = stats; }

	// Clears the pass list and per-frame resources, advances the frame counter,
	// and (by default) advances the pool epoch. Renderers pass false for each
	// view render and advance the pool epoch once per application frame so
	// multiple views share one cache epoch.
	void beginFrame(bool nextPoolEpoch = true);
	void advancePoolEpoch() noexcept { ++poolEpoch_; }

	FrameTextureHandle createTexture(const TextureDesc& descriptor);
	FrameTextureHandle importTexture(wgpu::Texture texture, wgpu::TextureView view, std::string_view label = {});
	FrameBufferHandle createBuffer(const BufferDesc& descriptor);
	FrameBufferHandle importBuffer(wgpu::Buffer buffer, std::string_view label = {});

	// Marks a resource as externally visible (debug view, persistent imports) so
	// its producer survives culling. Preservation is per frame.
	void preserve(FrameTextureHandle handle);
	void preserve(FrameBufferHandle handle);

	PassBuilder addPass(std::string_view name);
	// Declares a compute pass; the execute callback opens and ends its own
	// wgpu::ComputePassEncoder from PassContext::encoder.
	PassBuilder addComputePass(std::string_view name);

	// Computes the live pass set, assigns pooled resources and prunes idle pool
	// entries. Call after all passes and resources are declared.
	void compile();

	// Executes live passes in declaration order.
	void execute(wgpu::CommandEncoder& encoder);

	[[nodiscard]] wgpu::TextureView textureView(FrameTextureHandle handle) const;
	[[nodiscard]] wgpu::Texture texture(FrameTextureHandle handle) const;
	[[nodiscard]] wgpu::Buffer buffer(FrameBufferHandle handle) const;
	// Allocates a declared texture before compile() so callers can build bind
	// groups from its view and then capture them in per-pass inputs.
	void prepareTexture(FrameTextureHandle handle);
	// Allocates a declared buffer before compile() when a caller needs it early.
	void prepareBuffer(FrameBufferHandle handle);

	[[nodiscard]] bool live(size_t passIndex) const;
	[[nodiscard]] size_t passCount() const noexcept { return passes_.size(); }
	[[nodiscard]] size_t livePassCount() const;
	[[nodiscard]] std::string dumpJson() const;
	[[nodiscard]] std::span<const std::string> validationMessages() const noexcept { return validationMessages_; }

	[[nodiscard]] bool isTextureImported(FrameTextureHandle handle) const noexcept;
	[[nodiscard]] bool isBufferImported(FrameBufferHandle handle) const noexcept;
	[[nodiscard]] uint32_t texturePoolSlot(FrameTextureHandle handle) const noexcept;
	[[nodiscard]] uint32_t bufferPoolSlot(FrameBufferHandle handle) const noexcept;
	[[nodiscard]] size_t pooledTextureCount() const noexcept { return texturePool_.size(); }
	[[nodiscard]] size_t pooledBufferCount() const noexcept { return bufferPool_.size(); }
	[[nodiscard]] uint64_t frameIndex() const noexcept { return frameIndex_; }
	[[nodiscard]] uint64_t poolEpoch() const noexcept { return poolEpoch_; }
	[[nodiscard]] uint64_t textureCreations() const noexcept { return textureCreations_; }
	[[nodiscard]] uint64_t bufferCreations() const noexcept { return bufferCreations_; }

private:
	struct Pass {
		std::string name;
		bool compute = false;
		std::vector<FrameTextureHandle> textureReads;
		std::vector<FrameTextureHandle> textureWrites;
		std::vector<FrameBufferHandle> bufferReads;
		std::vector<FrameBufferHandle> bufferWrites;
		std::function<void(PassContext&)> execute;
		bool sideEffect = false;
	};

	struct TextureEntry {
		TextureDesc descriptor;
		std::string label;
		wgpu::Texture texture;
		wgpu::TextureView view;
		bool imported = false;
		bool preserved = false;
		bool materialized = false;
		int32_t poolSlot = -1;
		uint32_t firstUse = 0;
		uint32_t lastUse = 0;
	};

	struct BufferEntry {
		BufferDesc descriptor;
		std::string label;
		wgpu::Buffer buffer;
		bool imported = false;
		bool preserved = false;
		bool materialized = false;
		int32_t poolSlot = -1;
		uint32_t firstUse = 0;
		uint32_t lastUse = 0;
	};

	struct PooledTexture {
		TextureDesc descriptor;
		wgpu::Texture texture;
		wgpu::TextureView view;
		uint64_t lastUsedFrame = 0;
	};

	struct PooledBuffer {
		BufferDesc descriptor;
		wgpu::Buffer buffer;
		uint64_t lastUsedFrame = 0;
	};

	struct SlotInterval {
		uint32_t begin = 0;
		uint32_t end = 0;
	};

	void assignTexturePoolSlot(TextureEntry& entry);
	void assignBufferPoolSlot(BufferEntry& entry);
	void ensureTexture(TextureEntry& entry);
	void ensureBuffer(BufferEntry& entry);
	void compileTextures();
	void compileBuffers();
	void prunePools();

	wgpu::Device device_;
	std::deque<Pass> passes_;
	std::vector<TextureEntry> textures_;
	std::vector<BufferEntry> buffers_;
	std::vector<bool> live_;
	std::vector<std::string> validationMessages_;
	std::vector<std::string> cullReasons_;
	uint64_t frameIndex_ = 0;
	uint64_t poolEpoch_ = 0;
	uint64_t textureCreations_ = 0;
	uint64_t bufferCreations_ = 0;
	bool compiled_ = false;
	eos::gpu::TimestampQueries* timestamps_ = nullptr;
	eos::gpu::FrameStats* stats_ = nullptr;
	std::vector<PooledTexture> texturePool_;
	std::vector<PooledBuffer> bufferPool_;
};

} // namespace eos::render
