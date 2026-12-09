#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/error.h"
#include "eos/core/math.h"
#include "eos/gpu/context.h"
#include "eos/gpu/pipeline_cache.h"
#include "eos/gpu/stats.h"
#include "eos/gpu/upload_ring.h"
#include "eos/material/package.h"
#include "eos/render/frame_graph.h"
#include "eos/render/scene.h"

namespace eos::render {

struct Vertex {
	eos::math::Vec3f position{};
	eos::math::Vec3f normal{0.0f, 1.0f, 0.0f};
	eos::math::Vec2f uv{};
};

struct MeshHandle {
	uint32_t index = UINT32_MAX;

	[[nodiscard]] constexpr explicit operator bool() const noexcept { return index != UINT32_MAX; }
	[[nodiscard]] friend constexpr bool operator==(const MeshHandle&, const MeshHandle&) noexcept = default;
};

struct MaterialHandle {
	uint32_t index = UINT32_MAX;

	[[nodiscard]] constexpr explicit operator bool() const noexcept { return index != UINT32_MAX; }
	[[nodiscard]] friend constexpr bool operator==(const MaterialHandle&, const MaterialHandle&) noexcept = default;
};

// One mip level for material texture upload. The data must stay alive for the
// duration of addMaterial().
struct TextureLevelView {
	const uint8_t* data = nullptr;
	uint32_t width = 0;
	uint32_t height = 0;
};

struct MaterialDesc {
	uint32_t variant = 1;
	eos::math::Vec4f baseColor{1.0f, 1.0f, 1.0f, 1.0f};
	float alphaCutoff = 0.0f;
	bool doubleSided = false;
	std::span<const TextureLevelView> levels;
	bool srgb = true;
};

struct View {
	Camera camera;
	uint32_t outputTransform = 1;
	float ambientFraction = 0.05f;
};

struct RendererConfig {
	std::string_view materialJson;
	std::string_view outputJson;
	std::string_view prepassJson;
	std::string_view materialName = "lit_default";
	std::string_view outputName = "lit_output";
	std::string_view prepassName = "lit_prepass";
};

// Group-3 storage layout, one entry per render item.
struct ObjectData {
	eos::math::Mat4f model;
	eos::math::Mat4f normalMatrix;
	uint32_t id = 1;
	uint32_t pad0 = 0;
	uint32_t pad1 = 0;
	uint32_t pad2 = 0;
};

static_assert(sizeof(ObjectData) == 144);

// Engine renderer: instanced forward rendering with a material library, mesh
// registry, depth/normal/ID prepass, 4x MSAA and an explicit output transform.
class Renderer {
public:
	Renderer() = default;
	~Renderer() = default;
	Renderer(const Renderer&) = delete;
	Renderer& operator=(const Renderer&) = delete;

	Result<void> initialize(const gpu::Context& context, const RendererConfig& config);
	Result<void> prepare(wgpu::TextureFormat targetFormat);
	[[nodiscard]] bool ready(wgpu::TextureFormat targetFormat) const;
	[[nodiscard]] bool initialized() const noexcept { return device_ != nullptr; }

	Result<MeshHandle> addMesh(std::span<const Vertex> vertices, std::span<const uint32_t> indices);
	Result<MaterialHandle> addMaterial(const MaterialDesc& desc);
	Result<void> setMaterialBaseColor(MaterialHandle handle, const eos::math::Vec4f& color);
	Result<void> setMaterialAlphaCutoff(MaterialHandle handle, float cutoff);
	Result<void> setOverride(std::string_view name, double value);

	Result<void> reloadMaterial(std::string_view json);
	Result<void> reloadMaterialFromFile(const std::string& path);

	Result<void> render(
		Scene& scene,
		const View& view,
		const wgpu::TextureView& target,
		wgpu::TextureFormat targetFormat,
		uint32_t width,
		uint32_t height);

	// Releases GPU resources. Call before destroying the Context/device.
	void shutdown();

	[[nodiscard]] const gpu::FrameStats& stats() const noexcept { return stats_; }

private:
	struct Mesh {
		wgpu::Buffer vertexBuffer;
		wgpu::Buffer indexBuffer;
		uint32_t indexCount = 0;
	};

	struct MaterialInstance {
		uint32_t variant = 1;
		eos::material::RenderState renderState;
		bool doubleSided = false;
		wgpu::Buffer uniformBuffer;
		uint64_t uniformSize = 0;
		wgpu::Texture texture;
		wgpu::TextureView view;
		wgpu::BindGroup bindGroup;
		eos::math::Vec4f baseColor{1.0f, 1.0f, 1.0f, 1.0f};
		float alphaCutoff = 0.0f;
	};

	struct Batch {
		uint32_t mesh = UINT32_MAX;
		uint32_t material = UINT32_MAX;
		uint32_t firstInstance = 0;
		uint32_t instanceCount = 0;
	};

	[[nodiscard]] static uint64_t outputPipelineKey(wgpu::TextureFormat format) noexcept {
		return kOutputPipelineBase + static_cast<uint64_t>(format);
	}
	[[nodiscard]] static uint32_t cullIndex(wgpu::CullMode cull) noexcept {
		switch (cull) {
		case wgpu::CullMode::None:
			return 2;
		case wgpu::CullMode::Front:
			return 1;
		case wgpu::CullMode::Back:
		case wgpu::CullMode::Undefined:
			break;
		}
		return 0;
	}
	[[nodiscard]] static uint64_t renderStateKey(const eos::material::RenderState& state) noexcept {
		return (static_cast<uint64_t>(cullIndex(state.cull)) << 2) | (state.depthTest ? 2u : 0u) |
			   (state.depthWrite ? 1u : 0u);
	}
	[[nodiscard]] static uint64_t
	materialPipelineKey(uint32_t variant, const eos::material::RenderState& state) noexcept {
		return kMaterialPipelineBase + (static_cast<uint64_t>(variant) << 6) + renderStateKey(state);
	}
	[[nodiscard]] static uint64_t prepassPipelineKey(const eos::material::RenderState& state) noexcept {
		return kPrepassPipelineBase + renderStateKey(state);
	}

	Result<void> requestOutputPipeline(wgpu::TextureFormat format);
	Result<void> requestMaterialPipeline(const MaterialInstance& material);
	Result<void> requestPrepassPipeline(const eos::material::RenderState& state);
	Result<void> requestAllPipelines(wgpu::TextureFormat format);
	Result<void> createMaterialBindGroup(MaterialInstance& material);
	Result<void> uploadMaterialUniform(const MaterialInstance& material);
	Result<void> ensureHdrBindGroup(const wgpu::TextureView& view);
	Result<void> ensureObjectBuffer(uint32_t count);
	void buildBatches();
	Result<void> updateFrameData(const Scene& scene, const View& view, uint32_t width, uint32_t height);
	void renderPrepass(PassContext& context, TextureHandle normal, TextureHandle id, TextureHandle depth);
	void renderForward(PassContext& context, TextureHandle color, TextureHandle resolved, TextureHandle depth);
	void renderOutput(PassContext& context, TextureHandle target, const wgpu::RenderPipeline& pipeline);

	static constexpr uint64_t kPrepassPipelineBase = 0x200;
	static constexpr uint64_t kMaterialPipelineBase = 0x300;
	static constexpr uint64_t kOutputPipelineBase = 0x400;

	wgpu::Device device_;
	wgpu::Queue queue_;

	eos::material::Library materialLibrary_;
	eos::material::Library outputLibrary_;
	eos::material::Library prepassLibrary_;
	const eos::material::MaterialDesc* material_ = nullptr;
	const eos::material::MaterialDesc* output_ = nullptr;
	const eos::material::MaterialDesc* prepass_ = nullptr;
	std::string materialName_;

	std::vector<wgpu::ShaderModule> materialVertexModules_;
	std::vector<wgpu::ShaderModule> materialFragmentModules_;
	wgpu::ShaderModule outputVertexModule_;
	wgpu::ShaderModule outputFragmentModule_;
	wgpu::ShaderModule prepassVertexModule_;
	wgpu::ShaderModule prepassFragmentModule_;

	wgpu::BindGroupLayout viewLayout_;
	wgpu::BindGroupLayout emptyLayout_;
	wgpu::BindGroupLayout materialLayout_;
	wgpu::BindGroupLayout objectLayout_;
	wgpu::BindGroupLayout prepassViewLayout_;
	wgpu::BindGroupLayout prepassMaterialLayout_;
	wgpu::BindGroupLayout prepassObjectLayout_;
	wgpu::BindGroupLayout outputGroup0Layout_;
	wgpu::BindGroupLayout outputGroup1Layout_;

	wgpu::PipelineLayout materialPipelineLayout_;
	wgpu::PipelineLayout prepassPipelineLayout_;
	wgpu::PipelineLayout outputPipelineLayout_;

	eos::gpu::PipelineCache pipelines_;
	eos::gpu::UploadRing upload_;
	eos::gpu::FrameStats stats_;

	wgpu::Buffer viewBuffer_;
	wgpu::Buffer objectBuffer_;
	wgpu::Buffer outputBuffer_;

	wgpu::Sampler baseColorSampler_;
	wgpu::Sampler hdrSampler_;

	wgpu::BindGroup viewBindGroup_;
	wgpu::BindGroup objectBindGroup_;
	wgpu::BindGroup outputParamsBindGroup_;

	wgpu::TextureView hdrView_;
	wgpu::BindGroup hdrBindGroup_;

	eos::render::FrameGraph frameGraph_;
	std::vector<wgpu::TextureFormat> requestedOutputFormats_;

	std::vector<Mesh> meshes_;
	std::vector<MaterialInstance> materials_;
	std::vector<Batch> batches_;
	std::vector<eos::render::RenderItem> renderItems_;
	std::vector<ObjectData> objectData_;
	uint32_t objectCapacity_ = 0;
	std::vector<std::pair<std::string, double>> overrideValues_;
};

} // namespace eos::render
