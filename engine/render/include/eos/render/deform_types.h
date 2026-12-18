#pragma once

#include <cstdint>

namespace eos::render {

// GPU layouts shared between the pre-deform compute shader and its C++ staging
// code. Every struct has a matching WGSL declaration in
// shaders/eos/predeform.slang and is 16-byte friendly for storage buffers.
struct DeformSourceVertex {
	float position[4]{};
	float normal[4]{};
	float tangent[4]{};
	float outlineNormal[4]{};
	uint32_t joints[4]{};
	float weights[4]{};
};
static_assert(sizeof(DeformSourceVertex) == 96);

struct DeformInstanceGpu {
	uint32_t sourceBase = 0;
	// Arena offsets are float indices (byte offset / 4) for position and
	// outline, and the base float index for the 7-float normal/tangent stride.
	uint32_t positionBase = 0;
	uint32_t normalBase = 0;
	uint32_t outlineBase = 0;
	uint32_t vertexCount = 0;
	uint32_t paletteBase = 0;
	uint32_t activeMorphOffset = 0;
	uint32_t activeMorphCount = 0;
	uint32_t flags = 0;
	uint32_t pad[3]{};
};
static_assert(sizeof(DeformInstanceGpu) == 48);

// flags bits for DeformInstanceGpu.
inline constexpr uint32_t kDeformFlagSkinning = 1u << 0;
inline constexpr uint32_t kDeformFlagMorph = 1u << 1;
inline constexpr uint32_t kDeformFlagOutline = 1u << 2;

// Uniform slot used to offset workgroup_id.y for a variant-group dispatch.
struct DeformDispatchParams {
	uint32_t instanceOffset = 0;
	uint32_t pad[3]{};
};
static_assert(sizeof(DeformDispatchParams) == 16);

// Per-instance bounds reduction entry: six order-preserving encoded floats
// (min xyz, max xyz). The compute shader uses atomicMin/atomicMax on u32.
inline constexpr uint32_t kDeformBoundsWords = 6;

} // namespace eos::render
