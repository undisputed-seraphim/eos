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

struct FrameTextureHandle {
	uint32_t index = UINT32_MAX;

	[[nodiscard]] constexpr explicit operator bool() const noexcept { return index != UINT32_MAX; }
	[[nodiscard]] friend constexpr bool
	operator==(const FrameTextureHandle&, const FrameTextureHandle&) noexcept = default;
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

class FrameGraph;

struct PassContext {
	PassContext(FrameGraph& frameGraph, wgpu::CommandEncoder& commandEncoder)
		: graph(frameGraph)
		, encoder(commandEncoder) {}

	FrameGraph& graph;
	wgpu::CommandEncoder& encoder;

	[[nodiscard]] wgpu::TextureView view(FrameTextureHandle handle) const;
	[[nodiscard]] wgpu::Texture texture(FrameTextureHandle handle) const;
	[[nodiscard]] bool hasTimestamps() const noexcept { return static_cast<bool>(timestampQuerySet_); }
	// Descriptor-ready timestamp writes for this pass. Multi-subpass passes
	// (such as the four shadow cascades) write the begin and end slot on the
	// first and last subpass respectively so each query is written once.
	[[nodiscard]] wgpu::PassTimestampWrites
	timestampWrites(bool writeBegin = true, bool writeEnd = true) const noexcept;

private:
	friend class FrameGraph;
	wgpu::QuerySet timestampQuerySet_;
	uint32_t timestampBegin_ = wgpu::kQuerySetIndexUndefined;
	uint32_t timestampEnd_ = wgpu::kQuerySetIndexUndefined;
	uint32_t timestampSpare0_ = wgpu::kQuerySetIndexUndefined;
	uint32_t timestampSpare1_ = wgpu::kQuerySetIndexUndefined;
};

class PassBuilder {
public:
	PassBuilder(FrameGraph& graph, size_t index)
		: graph_(graph)
		, index_(index) {}

	PassBuilder& read(FrameTextureHandle handle);
	PassBuilder& write(FrameTextureHandle handle);
	PassBuilder& sideEffect();
	PassBuilder& execute(std::function<void(PassContext&)> callback);

private:
	FrameGraph& graph_;
	size_t index_;
};

// Frame graph: ordered render passes, resource lifetime tracking, dead-pass
// culling and a persistent texture pool keyed by a caller-provided id. Keys are
// caller-scoped; same-shaped transients with different keys are not shared.
// There is no aliasing or async-compute scheduling yet.
class FrameGraph {
public:
	friend class PassBuilder;

	explicit FrameGraph(wgpu::Device device = {});

	void setTimestampQueries(eos::gpu::TimestampQueries* timestamps) noexcept { timestamps_ = timestamps; }
	void setStats(eos::gpu::FrameStats* stats) noexcept { stats_ = stats; }

	// Keeps textures across frames, clears the pass list.
	void beginFrame();

	FrameTextureHandle createTexture(uint64_t key, const TextureDesc& descriptor);
	FrameTextureHandle
	importTexture(uint64_t key, wgpu::Texture texture, wgpu::TextureView view, std::string_view label = {});

	// Marks a resource as externally visible (debug view, future outlines) so
	// its producer survives culling. Preservation is per frame: beginFrame()
	// clears it.
	void preserve(FrameTextureHandle handle);

	PassBuilder addPass(std::string_view name);

	// Computes the live pass set. Call after all passes are declared. Reads are
	// ordering edges: a pass that loads an existing attachment (LoadOp::Load)
	// must declare read(handle), otherwise its producer may be culled.
	void compile();

	// Executes live passes in declaration order.
	void execute(wgpu::CommandEncoder& encoder);

	[[nodiscard]] wgpu::TextureView textureView(FrameTextureHandle handle) const;
	[[nodiscard]] wgpu::Texture texture(FrameTextureHandle handle) const;
	// Allocates a declared texture before compile() so callers can build bind
	// groups from its view and then capture them in per-pass inputs.
	void prepareTexture(FrameTextureHandle handle);

	[[nodiscard]] bool live(size_t passIndex) const;
	[[nodiscard]] size_t passCount() const noexcept { return passes_.size(); }
	[[nodiscard]] size_t livePassCount() const;
	[[nodiscard]] std::string dumpJson() const;

private:
	struct Pass {
		std::string name;
		std::vector<FrameTextureHandle> reads;
		std::vector<FrameTextureHandle> writes;
		std::function<void(PassContext&)> execute;
		bool sideEffect = false;
	};

	struct TextureEntry {
		uint64_t key = 0;
		TextureDesc descriptor;
		std::string label;
		wgpu::Texture texture;
		wgpu::TextureView view;
		bool imported = false;
		bool preserved = false;
	};

	void ensureTexture(TextureEntry& entry);

	wgpu::Device device_;
	std::deque<Pass> passes_;
	std::vector<TextureEntry> textures_;
	std::vector<bool> live_;
	uint64_t frameIndex_ = 0;
	bool compiled_ = false;
	eos::gpu::TimestampQueries* timestamps_ = nullptr;
	eos::gpu::FrameStats* stats_ = nullptr;
};

} // namespace eos::render
