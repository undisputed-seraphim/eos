#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "eos/core/error.h"
#include "eos/core/math.h"

namespace eos::render {

// One sparse morph-target delta. Position, normal and tangent are stored as
// packed IEEE-754 binary16 triples (x,y in one u32, z in the low half of the
// following u32) so the compute pass can decode them with core WGSL
// unpack2x16float without requiring shader-f16.
struct PackedMorphDelta {
	uint32_t vertex = 0;
	uint32_t positionXY = 0;
	uint32_t positionZ = 0;
	uint32_t normalXY = 0;
	uint32_t normalZ = 0;
	uint32_t tangentXY = 0;
	uint32_t tangentZ = 0;
	uint32_t pad = 0;

	[[nodiscard]] friend constexpr bool operator==(const PackedMorphDelta&, const PackedMorphDelta&) noexcept = default;
};
static_assert(sizeof(PackedMorphDelta) == 32);

// Per-target run into the global sparse delta buffer.
struct MorphTargetRun {
	uint32_t deltaStart = 0;
	uint32_t deltaCount = 0;

	[[nodiscard]] friend constexpr bool operator==(const MorphTargetRun&, const MorphTargetRun&) noexcept = default;
};
static_assert(sizeof(MorphTargetRun) == 8);

// Sparse per-target runs, built once at mesh upload. Targets with no non-zero
// deltas produce an empty delta span but still occupy a target slot so target
// indices match the glTF/mesh weight list.
struct SparseMorphTargetDesc {
	std::span<const PackedMorphDelta> deltas;
};

// One active target entry uploaded per deforming instance. Only targets with a
// non-zero weight appear in the list.
struct ActiveMorphTarget {
	uint32_t runIndex = 0;
	float weight = 0.0f;
	uint32_t pad0 = 0;
	uint32_t pad1 = 0;
};
static_assert(sizeof(ActiveMorphTarget) == 16);

// IEEE-754 binary32 <-> binary16 conversion helpers. The packer rounds to
// nearest-even and flushes values outside the finite half range to infinity.
[[nodiscard]] uint16_t floatToHalf(float value) noexcept;
[[nodiscard]] float halfToFloat(uint16_t value) noexcept;

// Packs a dense target into sparse non-zero half-precision deltas. Optional
// normal/tangent spans may be empty or match positions.size(). Entries with a
// non-zero position, normal or tangent component are emitted in ascending
// vertex order.
[[nodiscard]] Result<std::vector<PackedMorphDelta>> buildSparseMorphTarget(
	std::span<const eos::math::Vec3f> positions,
	std::span<const eos::math::Vec3f> normals,
	std::span<const eos::math::Vec3f> tangents);

// Builds the active-target list for one instance from material/instance
// weights. runBase is the mesh's first MorphTargetRun index in the global run
// table. Targets with exactly zero weight (or outside weights.size()) are
// skipped.
[[nodiscard]] std::vector<ActiveMorphTarget> buildActiveMorphTargets(std::span<const float> weights, uint32_t runBase);

// Number of compute workgroups required for a sparse-morph dispatch. An empty
// active-target list dispatches nothing.
[[nodiscard]] uint32_t
morphDispatchWorkgroups(size_t activeTargetCount, uint32_t vertexCount, uint32_t workgroupSize = 64) noexcept;

} // namespace eos::render
