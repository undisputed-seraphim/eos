#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/containers.h"
#include "eos/core/slot_map.h"
#include "eos/material/package.h"
#include "eos/world/handles.h"

namespace eos::render {

// One compiled material-pass entry. The owner supplies the material instance.
struct PassVariantKey {
	eos::material::PassKind kind = eos::material::PassKind::Forward;
	uint32_t featureMask = 0;

	[[nodiscard]] friend constexpr bool operator==(const PassVariantKey&, const PassVariantKey&) noexcept = default;
};

BOOST_DESCRIBE_STRUCT(PassVariantKey, (), (kind, featureMask))

[[nodiscard]] inline size_t hash_value(const PassVariantKey& value) noexcept { return eos::hashDescribe(value); }

struct PipelineRef {
	uint32_t pipelineId = UINT32_MAX;
	uint32_t generation = 0;

	[[nodiscard]] constexpr explicit operator bool() const noexcept { return pipelineId != UINT32_MAX; }
	[[nodiscard]] friend constexpr bool operator==(const PipelineRef&, const PipelineRef&) noexcept = default;
};

struct MaterialTextureRef {
	std::string name;
	wgpu::TextureView view;
	eos::world::TextureHandle handle;
};

struct SamplerResource {
	std::string name;
	wgpu::Sampler sampler;
};

struct MaterialInstance {
	uint32_t definition = UINT32_MAX;
	int32_t queueOffset = 0;
	bool doubleSided = false;
	bool castShadow = true;
	bool receiveShadow = true;
	bool selfShadow = true;
	eos::material::RenderState shadowState;
	std::optional<bool> castShadowOverride;
	std::optional<bool> receiveShadowOverride;
	std::optional<bool> selfShadowOverride;
	eos::material::BlendMode blend = eos::material::BlendMode::Opaque;
	bool overrideBlend = false;
	bool transparentWithZWrite = false;
	eos::material::RenderState renderState;
	eos::material::RenderState prepassState;
	eos::material::RenderState outlineState;
	eos::material::RenderState overlayState;
	eos::material::RenderState eyebrowState;
	wgpu::Buffer uniformBuffer;
	uint64_t uniformSize = 0;
	std::vector<MaterialTextureRef> textures;
	std::vector<SamplerResource> samplers;
	wgpu::BindGroup bindGroup;
	wgpu::BindGroup prepassBindGroup;
	wgpu::BindGroup shadowBindGroup;
	FlatMap<PassVariantKey, PipelineRef> passes;
	std::vector<std::byte> parameters;
	// Cached specialization bits derived from the parameter block.
	uint32_t specializations = 0;
	eos::math::Vec4f baseColor{1.0f, 1.0f, 1.0f, 1.0f};
	float outlineWidth = 0.0f;
	std::string outlineEnableParameter;
	bool hasOutline = false;
};

class MaterialRegistry {
public:
	using Handle = eos::world::MaterialHandle;

	[[nodiscard]] Handle insert(MaterialInstance material) { return slots_.emplace(std::move(material)); }
	[[nodiscard]] bool erase(Handle handle) noexcept { return slots_.destroy(handle); }
	[[nodiscard]] MaterialInstance* get(Handle handle) noexcept { return slots_.get(handle); }
	[[nodiscard]] const MaterialInstance* get(Handle handle) const noexcept { return slots_.get(handle); }
	[[nodiscard]] MaterialInstance& at(uint32_t slot) noexcept { return slots_.at(slot); }
	[[nodiscard]] const MaterialInstance& at(uint32_t slot) const noexcept { return slots_.at(slot); }
	[[nodiscard]] MaterialInstance& operator[](uint32_t slot) noexcept { return slots_.at(slot); }
	[[nodiscard]] const MaterialInstance& operator[](uint32_t slot) const noexcept { return slots_.at(slot); }
	[[nodiscard]] bool occupied(uint32_t slot) const noexcept { return slots_.occupied(slot); }
	[[nodiscard]] uint32_t generation(uint32_t slot) const noexcept { return slots_.generation(slot); }
	[[nodiscard]] std::size_t slotCount() const noexcept { return slots_.slotCount(); }
	[[nodiscard]] std::size_t size() const noexcept { return slots_.size(); }
	[[nodiscard]] bool empty() const noexcept { return slots_.empty(); }

	template <class Fn>
	void forEach(Fn&& fn) {
		slots_.forEach(std::forward<Fn>(fn));
	}
	template <class Fn>
	void forEach(Fn&& fn) const {
		slots_.forEach(std::forward<Fn>(fn));
	}

	void clear() noexcept { slots_.clear(); }

private:
	eos::SlotMap<MaterialInstance, eos::world::MaterialTag> slots_;
};

} // namespace eos::render
