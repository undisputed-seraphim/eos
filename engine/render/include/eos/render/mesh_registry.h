#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <webgpu/webgpu_cpp.h>

#include "eos/core/error.h"
#include "eos/core/math.h"
#include "eos/core/slot_map.h"
#include "eos/render/deform_types.h"
#include "eos/render/sparse_morph.h"
#include "eos/world/handles.h"

namespace eos::gpu {
class UploadRing;
}

namespace eos::render {

struct Vertex {
	eos::math::Vec3f position{};
	eos::math::Vec3f normal{0.0f, 1.0f, 0.0f};
	eos::math::Vec2f uv{};
	// xyz: tangent, w: bitangent sign. A zero xyz means "derive from UVs".
	eos::math::Vec4f tangent{0.0f, 0.0f, 0.0f, 1.0f};
};

// Canonical vertex streams. Deformed instances bind the shared arena to the
// same slots (position, normal/tangent, outline normal); static meshes bind
// their own buffers. UVs and colour always come from the mesh.
//   0 position (float3, stride 12)
//   1 normal + tangent (float3 + float4, stride 28)
//   2 uv0 + uv1 (float2 + float2, stride 16)
//   3 outline normal (float3, stride 12)
//   4 colour (float4, stride 16)
inline constexpr uint32_t kVertexStreamCount = 5;
inline constexpr uint32_t kMaxVertexStreamAttributes = 8;

inline constexpr uint32_t kPositionStreamStride = 12;
inline constexpr uint32_t kNormalTangentStreamStride = 28;
inline constexpr uint32_t kUVStreamStride = 16;
inline constexpr uint32_t kOutlineStreamStride = 12;
inline constexpr uint32_t kColorStreamStride = 16;

struct MeshSubmesh {
	uint32_t firstIndex = 0;
	uint32_t indexCount = 0;
	// UINT32_MAX means the render item's material.
	uint32_t material = UINT32_MAX;
};

// One glTF morph target. Deltas are object-space and all spans must either be
// empty or match the mesh vertex count.
struct MorphTargetDesc {
	std::span<const eos::math::Vec3f> positions;
	std::span<const eos::math::Vec3f> normals;
	std::span<const eos::math::Vec3f> tangents;
};

// One span per attribute. Missing optional spans are filled with zeros or read
// from the shared default stream at draw time.
struct MeshDesc {
	std::span<const eos::math::Vec3f> positions;
	std::span<const eos::math::Vec3f> normals;
	std::span<const eos::math::Vec4f> tangents;
	std::span<const eos::math::Vec2f> uvs;
	std::span<const eos::math::Vec2f> uv1s;
	std::span<const eos::math::Vec4f> colors;
	std::span<const eos::math::Vec3f> outlineNormals;
	std::span<const std::array<uint16_t, 4>> joints;
	std::span<const std::array<uint16_t, 4>> weights;
	// Dense morph targets (convenience path; converted to sparse half runs on
	// upload) or pre-built sparse runs from AssetResources. Use at most one.
	std::span<const MorphTargetDesc> morphTargets;
	std::span<const SparseMorphTargetDesc> sparseMorphTargets;
	// Optional initial weights. Missing values default to zero.
	std::span<const float> morphWeights;
	std::span<const uint32_t> indices;
	std::span<const MeshSubmesh> submeshes;
	// Optional debug name for feature-resolution errors. The handle is always
	// included as well because names can repeat.
	std::string_view name;
};

struct VertexStream {
	wgpu::Buffer buffer;
	uint32_t stride = 0;
	uint32_t count = 0;
};

struct Mesh {
	std::string name;
	std::array<VertexStream, kVertexStreamCount> streams;
	wgpu::Buffer indexBuffer;
	uint32_t indexCount = 0;
	std::vector<MeshSubmesh> submeshes;
	eos::math::AABB bounds = eos::math::AABB::empty();
	uint32_t featureMask = 0;
	// First vertex in the shared deform-source pool and first target run in
	// the shared morph-run pool.
	uint32_t deformSourceOffset = 0;
	uint32_t morphRunOffset = 0;
	uint32_t morphTargetCount = 0;
	uint32_t morphDeltaOffset = 0;
	uint32_t morphDeltaCount = 0;
	bool hasOutlineNormals = false;
	std::vector<float> morphWeights;
	uint32_t maxJointIndex = 0;
};

// Owns mesh GPU metadata and the morph-delta allocator. Destroyed mesh ranges
// return to a coalescing free list so load/unload cycles do not grow the
// storage binding forever.
class MeshRegistry {
public:
	using Handle = eos::world::MeshHandle;

	// Resource creation and the morph allocator live with the registry. The
	// caller supplies the shared upload ring; the device and binding limit are
	// captured at renderer initialization.
	void
	initialize(const wgpu::Device& device, const wgpu::Queue& queue, uint64_t maxStorageBufferBindingSize) noexcept;
	[[nodiscard]] Result<Handle> add(const MeshDesc& desc, eos::gpu::UploadRing& upload);
	[[nodiscard]] Handle insert(Mesh mesh);
	[[nodiscard]] bool destroy(Handle handle) noexcept;
	[[nodiscard]] Mesh* get(Handle handle) noexcept;
	[[nodiscard]] const Mesh* get(Handle handle) const noexcept;
	[[nodiscard]] Mesh& at(uint32_t slot) noexcept { return meshes_.at(slot); }
	[[nodiscard]] const Mesh& at(uint32_t slot) const noexcept { return meshes_.at(slot); }
	[[nodiscard]] Mesh& operator[](uint32_t slot) noexcept { return meshes_.at(slot); }
	[[nodiscard]] const Mesh& operator[](uint32_t slot) const noexcept { return meshes_.at(slot); }
	[[nodiscard]] bool occupied(uint32_t slot) const noexcept { return meshes_.occupied(slot); }
	[[nodiscard]] uint32_t generation(uint32_t slot) const noexcept { return meshes_.generation(slot); }
	[[nodiscard]] std::size_t slotCount() const noexcept { return meshes_.slotCount(); }
	[[nodiscard]] std::size_t size() const noexcept { return meshes_.size(); }
	[[nodiscard]] bool empty() const noexcept { return meshes_.empty(); }

	template <class Fn>
	void forEach(Fn&& fn) {
		meshes_.forEach(std::forward<Fn>(fn));
	}
	template <class Fn>
	void forEach(Fn&& fn) const {
		meshes_.forEach(std::forward<Fn>(fn));
	}

	[[nodiscard]] const wgpu::Buffer& deformSourceBuffer() const noexcept { return deformSourceBuffer_; }
	[[nodiscard]] const wgpu::Buffer& sparseMorphBuffer() const noexcept { return sparseMorphBuffer_; }
	[[nodiscard]] const wgpu::Buffer& morphRunBuffer() const noexcept { return morphRunBuffer_; }
	[[nodiscard]] uint32_t deformSourceCount() const noexcept { return deformSourceCount_; }
	[[nodiscard]] uint32_t sparseMorphCount() const noexcept { return sparseMorphCount_; }
	[[nodiscard]] uint32_t morphRunCount() const noexcept { return morphRunCount_; }

	void clear() noexcept;

private:
	struct Range {
		size_t offset = 0;
		size_t count = 0;
	};
	eos::SlotMap<Mesh, eos::world::MeshTag> meshes_;

	[[nodiscard]] Result<size_t> allocateRange(
		std::vector<Range>& freeRanges,
		uint32_t& totalCount,
		size_t count,
		uint64_t maxBytes,
		uint64_t elementSize,
		const char* errorMessage);
	void releaseRange(std::vector<Range>& freeRanges, uint32_t& totalCount, size_t offset, size_t count) noexcept;
	[[nodiscard]] Result<void> ensurePoolBuffer(
		wgpu::Buffer& buffer,
		uint32_t& capacity,
		uint32_t required,
		uint64_t elementSize,
		wgpu::BufferUsage usage,
		const char* label);

	wgpu::Device device_;
	wgpu::Queue queue_;
	uint64_t maxStorageBufferBindingSize_ = 0;
	std::vector<Range> freeSourceRanges_;
	std::vector<Range> freeDeltaRanges_;
	std::vector<Range> freeRunRanges_;
	wgpu::Buffer deformSourceBuffer_;
	uint32_t deformSourceCapacity_ = 0;
	uint32_t deformSourceCount_ = 0;
	wgpu::Buffer sparseMorphBuffer_;
	uint32_t sparseMorphCapacity_ = 0;
	uint32_t sparseMorphCount_ = 0;
	wgpu::Buffer morphRunBuffer_;
	uint32_t morphRunCapacity_ = 0;
	uint32_t morphRunCount_ = 0;
};

} // namespace eos::render
