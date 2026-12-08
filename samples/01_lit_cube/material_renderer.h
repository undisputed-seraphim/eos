#pragma once

#include <array>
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

namespace eos::samples {

struct MeshVertex {
	float position[3];
	float normal[3];
	float uv[2];
};

struct MeshData {
	std::vector<MeshVertex> vertices;
	std::vector<uint32_t> indices;
};

// Group-3 storage layout, one entry per render item. Kept in the header so the
// renderer can reuse the upload buffer between frames.
struct ObjectData {
	eos::math::Mat4f model;
	eos::math::Mat4f normalMatrix;
	uint32_t id = 1;
	uint32_t pad0 = 0;
	uint32_t pad1 = 0;
	uint32_t pad2 = 0;
};

static_assert(sizeof(ObjectData) == 144);

// One mip level for texture upload. The caller keeps the data alive for the
// duration of setBaseColorTexture().
struct TextureLevelView {
	const uint8_t* data = nullptr;
	uint32_t width = 0;
	uint32_t height = 0;
};

// Unit cube with per-face normals and UVs.
[[nodiscard]] MeshData makeCubeMesh();

// 16x16 grayscale checker, RGBA8. Useful for the material smoke test.
[[nodiscard]] std::vector<uint8_t> makeCheckerTexture();

// Builds the lit-cube demo scene (fixed camera/light, one rotated cube).
void configureCubeScene(eos::render::Scene& scene);

// M1 material renderer: reflection-driven material bind group, depth/normal/ID
// prepass, 4x MSAA forward rendering and an explicit output transform.
// The mesh and base-color texture are supplied by the sample so the same path
// renders the lit cube and glTF assets.
class MaterialRenderer {
public:
	MaterialRenderer() = default;
	~MaterialRenderer() = default;
	MaterialRenderer(const MaterialRenderer&) = delete;
	MaterialRenderer& operator=(const MaterialRenderer&) = delete;

	Result<void> initialize(const gpu::Context& context);
	Result<void> prepare(wgpu::TextureFormat targetFormat);

	Result<void> setMesh(std::span<const MeshVertex> vertices, std::span<const uint32_t> indices);
	// Native hot reload: replace the material shader pack and rebuild its
	// pipeline. The material bindings are expected to stay compatible.
	Result<void> reloadMaterial(std::string_view json);
	Result<void> reloadMaterialFromFile(const std::string& path);
	Result<void> setBaseColorTexture(std::span<const TextureLevelView> levels, bool srgb);
	Result<void> setBaseColorTexture(const uint8_t* rgba8, uint32_t width, uint32_t height, bool srgb);
	Result<void> setBaseColor(const eos::math::Vec4f& color);
	// Releases GPU resources. Call before destroying the Context/device.
	void shutdown();
	// Replaces the instanced draw list. Items are sorted by RenderItem::sortKey
	// before upload; the group-3 buffer grows as needed.
	Result<void> setRenderItems(std::span<const eos::render::RenderItem> items);
	// Selects one of the compiled material variants (0 = Unlit, 1 = PBCel in
	// the default pack). Must be called before prepare() or will re-request.
	Result<void> setMaterialVariant(uint32_t variant);
	// Sets a reflected override constant by Slang name. The pipeline constant is
	// keyed by the reflected decimal id, not the mangled WGSL name.
	Result<void> setOverride(std::string_view name, double value);
	// 0 = identity/toon, 1 = soft-shoulder.
	void setOutputTransform(uint32_t transform) noexcept { outputTransform_ = transform == 0 ? 0 : 1; }
	// Ambient irradiance as a fraction of the key light's illuminance.
	void setAmbientFraction(float fraction) noexcept { ambientFraction_ = fraction; }
	void
	setCamera(const eos::math::Vec3f& eye, const eos::math::Vec3f& target, float fovYRadians, float ev100 = 15.0f) {
		cameraEye_ = eye;
		cameraTarget_ = target;
		cameraFovY_ = fovYRadians;
		cameraEv100_ = ev100;
	}
	void setCamera(const eos::render::Camera& camera) {
		setCamera(camera.position, camera.target, camera.fovYRadians, camera.ev100);
	}
	void setLight(const eos::math::Vec3f& direction, const eos::math::Vec3f& color, float illuminance) {
		lightDirection_ = direction;
		lightColor_ = color;
		lightIlluminance_ = illuminance;
	}
	void setLight(const eos::render::DirectionalLight& light) {
		setLight(light.direction, light.color, light.illuminance);
	}

	Result<void>
	render(const wgpu::TextureView& target, wgpu::TextureFormat targetFormat, uint32_t width, uint32_t height);

	[[nodiscard]] bool initialized() const noexcept { return device_ != nullptr; }
	[[nodiscard]] bool ready(wgpu::TextureFormat targetFormat) const;
	[[nodiscard]] const gpu::FrameStats& stats() const noexcept { return stats_; }

private:
	Result<void> requestMaterialPipelines();
	Result<void> requestOutputPipeline(wgpu::TextureFormat targetFormat);
	Result<void> createMaterialBindGroup();
	Result<void> createObjectBindGroup();
	Result<void> ensureHdrBindGroup(const wgpu::TextureView& view);
	Result<void> updateFrameData(uint32_t width, uint32_t height);
	void renderPrepass(
		eos::render::PassContext& context,
		eos::render::TextureHandle normal,
		eos::render::TextureHandle id,
		eos::render::TextureHandle depth,
		const wgpu::RenderPipeline& pipeline);
	void renderForward(
		eos::render::PassContext& context,
		eos::render::TextureHandle color,
		eos::render::TextureHandle resolved,
		eos::render::TextureHandle depth,
		const wgpu::RenderPipeline& pipeline);
	void renderOutput(
		eos::render::PassContext& context,
		eos::render::TextureHandle target,
		const wgpu::RenderPipeline& pipeline);

	[[nodiscard]] static uint64_t outputPipelineKey(wgpu::TextureFormat format) noexcept {
		return kOutputPipelineBase + static_cast<uint64_t>(format);
	}
	[[nodiscard]] uint64_t materialPipelineKey() const noexcept { return kMaterialPipelineBase + materialVariant_; }

	static constexpr uint64_t kMaterialPipelineBase = 0x100;
	static constexpr uint64_t kPrepassPipelineKey = 0x110;
	static constexpr uint64_t kOutputPipelineBase = 0x200;

	wgpu::Device device_;
	wgpu::Queue queue_;

	eos::material::Library materialLibrary_;
	eos::material::Library outputLibrary_;
	eos::material::Library prepassLibrary_;
	const eos::material::MaterialDesc* material_ = nullptr;
	std::string materialName_;

	std::array<wgpu::ShaderModule, 2> materialVertexModules_{};
	std::array<wgpu::ShaderModule, 2> materialFragmentModules_{};
	wgpu::ShaderModule outputVertexModule_;
	wgpu::ShaderModule outputFragmentModule_;
	wgpu::ShaderModule prepassVertexModule_;
	wgpu::ShaderModule prepassFragmentModule_;

	wgpu::BindGroupLayout viewLayout_;
	wgpu::BindGroupLayout emptyLayout_;
	wgpu::BindGroupLayout materialLayout_;
	wgpu::BindGroupLayout objectLayout_;
	wgpu::BindGroupLayout prepassViewLayout_;
	wgpu::BindGroupLayout prepassObjectLayout_;
	wgpu::BindGroupLayout outputGroup0Layout_;
	wgpu::BindGroupLayout outputGroup1Layout_;

	wgpu::PipelineLayout materialPipelineLayout_;
	wgpu::PipelineLayout prepassPipelineLayout_;
	wgpu::PipelineLayout outputPipelineLayout_;

	eos::gpu::PipelineCache pipelines_;
	eos::gpu::UploadRing upload_;
	eos::gpu::FrameStats stats_;

	wgpu::Buffer vertexBuffer_;
	wgpu::Buffer indexBuffer_;
	wgpu::Buffer objectBuffer_;
	wgpu::Buffer viewBuffer_;
	wgpu::Buffer materialBuffer_;
	wgpu::Buffer outputBuffer_;

	wgpu::Texture baseColorTexture_;
	wgpu::TextureView baseColorView_;
	wgpu::Sampler baseColorSampler_;
	wgpu::Sampler hdrSampler_;

	wgpu::BindGroup viewBindGroup_;
	wgpu::BindGroup materialBindGroup_;
	wgpu::BindGroup objectBindGroup_;
	wgpu::BindGroup outputParamsBindGroup_;

	wgpu::TextureView hdrView_;
	wgpu::BindGroup hdrBindGroup_;

	eos::render::FrameGraph frameGraph_;
	std::vector<wgpu::TextureFormat> requestedOutputFormats_;
	bool materialPipelinesRequested_ = false;
	uint32_t indexCount_ = 0;
	uint32_t instanceCount_ = 0;
	uint64_t materialBufferSize_ = 0;
	uint32_t objectCapacity_ = 0;
	uint32_t materialVariant_ = 1;
	uint32_t outputTransform_ = 1;
	float ambientFraction_ = 0.05f;
	std::vector<eos::render::RenderItem> renderItems_;
	std::vector<ObjectData> objectData_;
	std::vector<std::pair<std::string, double>> overrideValues_;

	eos::math::Vec3f cameraEye_{2.0f, 1.4f, 2.6f};
	eos::math::Vec3f cameraTarget_{0.0f, 0.0f, 0.0f};
	float cameraFovY_ = eos::math::radians(60.0f);
	float cameraEv100_ = 14.0f;
	eos::math::Vec3f lightDirection_ = eos::math::normalize(eos::math::Vec3f{0.6f, 0.8f, 0.5f});
	eos::math::Vec3f lightColor_{1.0f, 0.96f, 0.9f};
	float lightIlluminance_ = 100000.0f;
};

} // namespace eos::samples
