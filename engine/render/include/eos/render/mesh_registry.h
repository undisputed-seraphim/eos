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

// Usage-based vertex streams. Stream 0 is position, stream 1 carries
// normal/tangent/UVs, stream 2 joints/weights and stream 3 outline normals and
// vertex colour. Pipelines bind only the streams their vertex entry reflects.
inline constexpr uint32_t kVertexStreamCount = 4;
inline constexpr uint32_t kMaxVertexStreamAttributes = 8;

inline constexpr uint32_t kPositionStreamStride = 12;
inline constexpr uint32_t kAttributeStreamStride = 44;
inline constexpr uint32_t kSkinStreamStride = 16;
inline constexpr uint32_t kOutlineStreamStride = 28;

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
	std::span<const MorphTargetDesc> morphTargets;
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

struct MorphDeltaVertex {
	eos::math::Vec4f position;
	eos::math::Vec4f normal;
	eos::math::Vec4f tangent;
};
static_assert(sizeof(MorphDeltaVertex) == 48);

struct Mesh {
	std::string name;
	std::array<VertexStream, kVertexStreamCount> streams;
	wgpu::Buffer indexBuffer;
	uint32_t indexCount = 0;
	std::vector<MeshSubmesh> submeshes;
	eos::math::AABB bounds = eos::math::AABB::empty();
	uint32_t featureMask = 0;
	uint32_t morphOffset = 0;
	uint32_t morphVertexCount = 0;
	uint32_t morphTargetCount = 0;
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
	void initialize(const wgpu::Device& device, uint64_t maxStorageBufferBindingSize) noexcept;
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

	[[nodiscard]] Result<size_t> allocateMorph(size_t count, uint64_t maxStorageBytes);
	void releaseMorph(size_t offset, size_t count) noexcept;
	[[nodiscard]] std::span<MorphDeltaVertex> morphData() noexcept { return morphData_; }
	[[nodiscard]] std::span<const MorphDeltaVertex> morphData() const noexcept { return morphData_; }
	[[nodiscard]] std::size_t morphEntryCount() const noexcept { return morphData_.size(); }
	[[nodiscard]] Result<void> ensureMorphBuffer(uint32_t count);
	[[nodiscard]] const wgpu::Buffer& morphBuffer() const noexcept { return morphBuffer_; }
	[[nodiscard]] uint32_t morphCapacity() const noexcept { return morphCapacity_; }

	void clear() noexcept;

private:
	struct MorphRange {
		size_t offset = 0;
		size_t count = 0;
	};
	wgpu::Device device_;
	uint64_t maxStorageBufferBindingSize_ = 0;
	eos::SlotMap<Mesh, eos::world::MeshTag> meshes_;
	std::vector<MorphDeltaVertex> morphData_;
	std::vector<MorphRange> freeMorphRanges_;
	wgpu::Buffer morphBuffer_;
	uint32_t morphCapacity_ = 0;
};

} // namespace eos::render
