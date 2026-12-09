#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/error.h"

namespace eos::material {

enum class BindingKind {
	UniformBuffer,
	Texture,
	Sampler,
	StorageBuffer,
};

struct BindingDesc {
	uint32_t group = 0;
	uint32_t binding = 0;
	BindingKind kind = BindingKind::UniformBuffer;
	uint64_t minBindingSize = 0;
	uint32_t visibility = 0;
	bool readOnly = true;
	wgpu::TextureSampleType sampleType = wgpu::TextureSampleType::Float;
	wgpu::TextureViewDimension viewDimension = wgpu::TextureViewDimension::e2D;
	bool multisampled = false;
	wgpu::SamplerBindingType samplerType = wgpu::SamplerBindingType::Filtering;
};

struct ParameterDesc {
	std::string name;
	uint32_t offset = 0;
	uint32_t size = 0;
};

struct OverrideDesc {
	std::string name;
	uint32_t id = 0;
	std::string stage = "fragment";
};

struct VariantDesc {
	uint32_t key = 0;
	std::string vertexEntry;
	std::string fragmentEntry;
	std::string vertexWgsl;
	std::string fragmentWgsl;
};

struct RenderState {
	uint32_t queue = 0;
	wgpu::CullMode cull = wgpu::CullMode::Back;
	bool depthTest = true;
	bool depthWrite = true;
};

struct MaterialDesc {
	std::string name;
	RenderState renderState;
	std::vector<VariantDesc> variants;
	std::vector<BindingDesc> bindings;
	std::vector<ParameterDesc> parameters;
	std::vector<OverrideDesc> overrides;

	[[nodiscard]] const VariantDesc* findVariant(uint32_t key) const noexcept;
};

class Library {
public:
	static Result<Library> fromJson(std::string_view json);

	[[nodiscard]] const MaterialDesc* find(std::string_view name) const noexcept;
	[[nodiscard]] const std::vector<MaterialDesc>& materials() const noexcept { return materials_; }

private:
	std::vector<MaterialDesc> materials_;
};

// Compares the reflected bindings shared by the material and prepass pipelines
// (groups 0-3). The renderer uses the same bind-group objects in both passes, so
// the two layouts must be group-equivalent even though each pack reflects its
// own shader.
[[nodiscard]] Result<void> validateSharedLayouts(const MaterialDesc& material, const MaterialDesc& prepass);

// Typed view over a material's reflected parameter block. M1 copies values into
// a CPU byte buffer; the renderer uploads it to the material UBO.
class ParameterBlock {
public:
	explicit ParameterBlock(const MaterialDesc& material);

	[[nodiscard]] const ParameterDesc* find(std::string_view name) const noexcept;
	bool setBytes(std::string_view name, const void* data, size_t size);
	template <class T>
	bool set(std::string_view name, const T& value) {
		return setBytes(name, &value, sizeof(T));
	}

	[[nodiscard]] const std::vector<std::byte>& bytes() const noexcept { return bytes_; }

private:
	const MaterialDesc* material_ = nullptr;
	std::vector<std::byte> bytes_;
};

[[nodiscard]] Result<wgpu::ShaderModule>
createShaderModule(const wgpu::Device& device, const char* label, std::string_view wgsl);

// Builds a bind-group layout for one group from the reflected bindings. An
// empty group is valid and produces an empty layout.
[[nodiscard]] Result<wgpu::BindGroupLayout>
createBindGroupLayout(const wgpu::Device& device, const MaterialDesc& material, uint32_t group);

} // namespace eos::material
