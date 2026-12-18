#include "eos/render/mesh_registry.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <utility>

#include "eos/gpu/upload_ring.h"
#include "eos/material/package.h"

namespace eos::render {
namespace {

[[nodiscard]] Result<wgpu::Buffer>
createBuffer(const wgpu::Device& device, uint64_t size, wgpu::BufferUsage usage, const char* label) {
	wgpu::BufferDescriptor descriptor{};
	descriptor.label = label;
	descriptor.size = size;
	descriptor.usage = usage;
	wgpu::Buffer buffer = device.CreateBuffer(&descriptor);
	if (!buffer)
		return makeError("failed to create buffer", "eos.render");
	return buffer;
}

struct NormalTangentVertex {
	eos::math::Vec3f normal{0.0f, 1.0f, 0.0f};
	eos::math::Vec4f tangent{0.0f, 0.0f, 0.0f, 1.0f};
};
static_assert(sizeof(NormalTangentVertex) == kNormalTangentStreamStride);

struct UVVertex {
	eos::math::Vec2f uv{};
	eos::math::Vec2f uv1{};
};
static_assert(sizeof(UVVertex) == kUVStreamStride);

} // namespace

void MeshRegistry::initialize(
	const wgpu::Device& device,
	const wgpu::Queue& queue,
	uint64_t maxStorageBufferBindingSize) noexcept {
	device_ = device;
	queue_ = queue;
	maxStorageBufferBindingSize_ = maxStorageBufferBindingSize;
	// Keep minimal placeholder storage buffers so a static scene still builds a
	// valid pre-deform bind group.
	const auto ensurePlaceholder =
		[&](wgpu::Buffer& buffer, uint32_t& capacity, uint32_t& count, uint64_t elementSize, const char* label) {
			wgpu::BufferDescriptor descriptor{};
			descriptor.label = label;
			descriptor.size = elementSize;
			descriptor.usage = static_cast<wgpu::BufferUsage>(
				static_cast<uint64_t>(wgpu::BufferUsage::Storage) | static_cast<uint64_t>(wgpu::BufferUsage::CopyDst) |
				static_cast<uint64_t>(wgpu::BufferUsage::CopySrc));
			buffer = device_.CreateBuffer(&descriptor);
			capacity = buffer ? 1u : 0u;
			count = 0;
		};
	ensurePlaceholder(
		deformSourceBuffer_,
		deformSourceCapacity_,
		deformSourceCount_,
		sizeof(DeformSourceVertex),
		"deform source vertices");
	ensurePlaceholder(
		sparseMorphBuffer_, sparseMorphCapacity_, sparseMorphCount_, sizeof(PackedMorphDelta), "sparse morph deltas");
	ensurePlaceholder(morphRunBuffer_, morphRunCapacity_, morphRunCount_, sizeof(MorphTargetRun), "morph target runs");
}

Result<MeshRegistry::Handle> MeshRegistry::add(const MeshDesc& desc, eos::gpu::UploadRing& upload) {
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	const size_t vertexCount = desc.positions.size();
	if (vertexCount == 0 || desc.indices.empty())
		return makeError("mesh has no vertices or indices", "eos.render");

	const auto validateCount = [&](size_t count, const char* name) -> Result<void> {
		if (count != 0 && count != vertexCount)
			return makeError(std::string("mesh ") + name + " count does not match positions", "eos.render");
		return {};
	};
	if (auto result = validateCount(desc.normals.size(), "normal"); !result)
		return makeError(result.error().message, result.error().code);
	if (auto result = validateCount(desc.tangents.size(), "tangent"); !result)
		return makeError(result.error().message, result.error().code);
	if (auto result = validateCount(desc.uvs.size(), "uv"); !result)
		return makeError(result.error().message, result.error().code);
	if (auto result = validateCount(desc.uv1s.size(), "uv1"); !result)
		return makeError(result.error().message, result.error().code);
	if (auto result = validateCount(desc.colors.size(), "color"); !result)
		return makeError(result.error().message, result.error().code);
	if (auto result = validateCount(desc.outlineNormals.size(), "outline normal"); !result)
		return makeError(result.error().message, result.error().code);
	if (auto result = validateCount(desc.joints.size(), "joint"); !result)
		return makeError(result.error().message, result.error().code);
	if (auto result = validateCount(desc.weights.size(), "weight"); !result)
		return makeError(result.error().message, result.error().code);
	if (!desc.joints.empty() != !desc.weights.empty())
		return makeError("mesh must provide joints and weights together", "eos.render");
	if (!desc.morphTargets.empty() && !desc.sparseMorphTargets.empty())
		return makeError("mesh cannot provide both dense and sparse morph targets", "eos.render");
	for (const MorphTargetDesc& target : desc.morphTargets) {
		if (target.positions.size() != vertexCount)
			return makeError("morph target position count does not match positions", "eos.render");
		if (!target.normals.empty() && target.normals.size() != vertexCount)
			return makeError("morph target normal count does not match positions", "eos.render");
		if (!target.tangents.empty() && target.tangents.size() != vertexCount)
			return makeError("morph target tangent count does not match positions", "eos.render");
	}
	for (const SparseMorphTargetDesc& target : desc.sparseMorphTargets) {
		for (const PackedMorphDelta& delta : target.deltas) {
			if (delta.vertex >= vertexCount)
				return makeError("sparse morph delta vertex is outside the mesh", "eos.render");
		}
	}

	Mesh mesh;
	mesh.name = std::string(desc.name);
	if (!desc.joints.empty() && !desc.weights.empty()) {
		mesh.featureMask |= eos::material::featureBit(eos::material::Feature::Skinning);
		for (const std::array<uint16_t, 4>& joint : desc.joints)
			for (const uint16_t index : joint)
				mesh.maxJointIndex = std::max(mesh.maxJointIndex, static_cast<uint32_t>(index));
	}
	const auto createStream = [&](uint32_t stream, const void* data, size_t bytes, uint32_t stride) -> Result<void> {
		auto buffer =
			createBuffer(device_, bytes, wgpu::BufferUsage::Vertex | wgpu::BufferUsage::CopyDst, "mesh vertex stream");
		if (!buffer)
			return makeError(buffer.error().message, buffer.error().code);
		if (auto result = upload.write(*buffer, 0, data, bytes); !result)
			return makeError(result.error().message, result.error().code);
		mesh.streams[stream].buffer = *buffer;
		mesh.streams[stream].stride = stride;
		mesh.streams[stream].count = static_cast<uint32_t>(vertexCount);
		return {};
	};

	if (auto result = createStream(0, desc.positions.data(), desc.positions.size_bytes(), kPositionStreamStride);
		!result)
		return makeError(result.error().message, result.error().code);

	{
		std::vector<NormalTangentVertex> data(vertexCount);
		for (size_t index = 0; index < vertexCount; ++index) {
			if (!desc.normals.empty())
				data[index].normal = desc.normals[index];
			if (!desc.tangents.empty())
				data[index].tangent = desc.tangents[index];
		}
		if (auto result =
				createStream(1, data.data(), data.size() * sizeof(NormalTangentVertex), kNormalTangentStreamStride);
			!result)
			return makeError(result.error().message, result.error().code);
	}

	{
		std::vector<UVVertex> data(vertexCount);
		for (size_t index = 0; index < vertexCount; ++index) {
			if (!desc.uvs.empty())
				data[index].uv = desc.uvs[index];
			if (!desc.uv1s.empty())
				data[index].uv1 = desc.uv1s[index];
		}
		if (auto result = createStream(2, data.data(), data.size() * sizeof(UVVertex), kUVStreamStride); !result)
			return makeError(result.error().message, result.error().code);
	}

	if (!desc.outlineNormals.empty()) {
		mesh.hasOutlineNormals = true;
		if (auto result =
				createStream(3, desc.outlineNormals.data(), desc.outlineNormals.size_bytes(), kOutlineStreamStride);
			!result)
			return makeError(result.error().message, result.error().code);
	}
	if (!desc.colors.empty()) {
		if (auto result = createStream(4, desc.colors.data(), desc.colors.size_bytes(), kColorStreamStride); !result)
			return makeError(result.error().message, result.error().code);
	}

	{
		auto buffer = createBuffer(
			device_, desc.indices.size_bytes(), wgpu::BufferUsage::Index | wgpu::BufferUsage::CopyDst, "mesh indices");
		if (!buffer)
			return makeError(buffer.error().message, buffer.error().code);
		if (auto result = upload.write(*buffer, 0, desc.indices.data(), desc.indices.size_bytes()); !result)
			return makeError(result.error().message, result.error().code);
		mesh.indexBuffer = *buffer;
	}
	mesh.indexCount = static_cast<uint32_t>(desc.indices.size());
	if (desc.submeshes.empty()) {
		mesh.submeshes.push_back({0, mesh.indexCount, UINT32_MAX});
	} else {
		for (const MeshSubmesh& submesh : desc.submeshes) {
			if (submesh.firstIndex > mesh.indexCount || submesh.indexCount > mesh.indexCount - submesh.firstIndex)
				return makeError("mesh submesh range is outside the index buffer", "eos.render");
			mesh.submeshes.push_back(submesh);
		}
	}

	mesh.bounds = eos::math::AABB::empty();
	for (const eos::math::Vec3f& position : desc.positions)
		mesh.bounds = mesh.bounds.merged({position, position});
	// Inflate the bind-pose bound by the extreme dense or sparse morph deltas so
	// fallback culling before the first GPU bounds readback cannot pop.
	{
		eos::math::Vec3f minimumDelta{0.0f, 0.0f, 0.0f};
		eos::math::Vec3f maximumDelta{0.0f, 0.0f, 0.0f};
		const auto includeDelta = [&](const eos::math::Vec3f& delta) {
			minimumDelta = eos::math::min(minimumDelta, delta);
			maximumDelta = eos::math::max(maximumDelta, delta);
		};
		for (const MorphTargetDesc& target : desc.morphTargets)
			for (const eos::math::Vec3f& delta : target.positions)
				includeDelta(delta);
		const auto unpackHalf3 = [](uint32_t xy, uint32_t z) {
			return eos::math::Vec3f{
				halfToFloat(static_cast<uint16_t>(xy & 0xFFFFu)),
				halfToFloat(static_cast<uint16_t>(xy >> 16)),
				halfToFloat(static_cast<uint16_t>(z & 0xFFFFu))};
		};
		for (const SparseMorphTargetDesc& target : desc.sparseMorphTargets) {
			for (const PackedMorphDelta& delta : target.deltas)
				includeDelta(unpackHalf3(delta.positionXY, delta.positionZ));
		}
		mesh.bounds.min += minimumDelta;
		mesh.bounds.max += maximumDelta;
	}

	// Lift the mesh into the compute source pool.
	std::vector<DeformSourceVertex> source(vertexCount);
	for (size_t index = 0; index < vertexCount; ++index) {
		DeformSourceVertex& vertex = source[index];
		const eos::math::Vec3f position = desc.positions[index];
		const eos::math::Vec3f normal = desc.normals.empty() ? eos::math::Vec3f{0.0f, 1.0f, 0.0f} : desc.normals[index];
		const eos::math::Vec4f tangent =
			desc.tangents.empty() ? eos::math::Vec4f{0.0f, 0.0f, 0.0f, 1.0f} : desc.tangents[index];
		const eos::math::Vec3f outline =
			desc.outlineNormals.empty() ? eos::math::Vec3f{0.0f, 0.0f, 0.0f} : desc.outlineNormals[index];
		vertex.position[0] = position.x;
		vertex.position[1] = position.y;
		vertex.position[2] = position.z;
		vertex.normal[0] = normal.x;
		vertex.normal[1] = normal.y;
		vertex.normal[2] = normal.z;
		vertex.tangent[0] = tangent.x;
		vertex.tangent[1] = tangent.y;
		vertex.tangent[2] = tangent.z;
		vertex.tangent[3] = tangent.w;
		vertex.outlineNormal[0] = outline.x;
		vertex.outlineNormal[1] = outline.y;
		vertex.outlineNormal[2] = outline.z;
		if (!desc.joints.empty()) {
			for (size_t component = 0; component < 4; ++component) {
				vertex.joints[component] = desc.joints[index][component];
				vertex.weights[component] = static_cast<float>(desc.weights[index][component]) / 65535.0f;
			}
		}
	}
	const auto sourceOffset = allocateRange(
		freeSourceRanges_,
		deformSourceCount_,
		vertexCount,
		maxStorageBufferBindingSize_,
		sizeof(DeformSourceVertex),
		"mesh deform source data exceeds the storage buffer binding limit");
	if (!sourceOffset)
		return makeError(sourceOffset.error().message, sourceOffset.error().code);
	if (auto result = ensurePoolBuffer(
			deformSourceBuffer_,
			deformSourceCapacity_,
			static_cast<uint32_t>(deformSourceCount_),
			sizeof(DeformSourceVertex),
			wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::CopySrc,
			"deform source vertices");
		!result) {
		releaseRange(freeSourceRanges_, deformSourceCount_, *sourceOffset, vertexCount);
		return makeError(result.error().message, result.error().code);
	}
	if (auto result = upload.write(
			deformSourceBuffer_,
			static_cast<uint64_t>(*sourceOffset) * sizeof(DeformSourceVertex),
			source.data(),
			source.size() * sizeof(DeformSourceVertex));
		!result) {
		releaseRange(freeSourceRanges_, deformSourceCount_, *sourceOffset, vertexCount);
		return makeError(result.error().message, result.error().code);
	}
	mesh.deformSourceOffset = static_cast<uint32_t>(*sourceOffset);

	// Build sparse morph runs: either pre-built by AssetResources or converted
	// from the dense convenience path. Dense deltas are never retained.
	std::vector<std::vector<PackedMorphDelta>> denseConverted;
	std::vector<SparseMorphTargetDesc> sparseTargets(desc.sparseMorphTargets.begin(), desc.sparseMorphTargets.end());
	if (!desc.morphTargets.empty()) {
		denseConverted.reserve(desc.morphTargets.size());
		for (const MorphTargetDesc& target : desc.morphTargets) {
			auto built = buildSparseMorphTarget(target.positions, target.normals, target.tangents);
			if (!built)
				return makeError(built.error().message, built.error().code);
			denseConverted.push_back(std::move(*built));
		}
		sparseTargets.clear();
		for (const std::vector<PackedMorphDelta>& target : denseConverted)
			sparseTargets.push_back({std::span<const PackedMorphDelta>(target.data(), target.size())});
	}
	if (!sparseTargets.empty()) {
		mesh.featureMask |= eos::material::featureBit(eos::material::Feature::Morph);
		mesh.morphTargetCount = static_cast<uint32_t>(sparseTargets.size());
		mesh.morphWeights.assign(mesh.morphTargetCount, 0.0f);
		const size_t copyCount = std::min(mesh.morphWeights.size(), desc.morphWeights.size());
		std::copy_n(desc.morphWeights.begin(), copyCount, mesh.morphWeights.begin());

		size_t totalDeltas = 0;
		for (const SparseMorphTargetDesc& target : sparseTargets)
			totalDeltas += target.deltas.size();
		const auto deltaOffset = allocateRange(
			freeDeltaRanges_,
			sparseMorphCount_,
			totalDeltas,
			maxStorageBufferBindingSize_,
			sizeof(PackedMorphDelta),
			"mesh sparse morph deltas exceed the storage buffer binding limit");
		if (!deltaOffset)
			return makeError(deltaOffset.error().message, deltaOffset.error().code);
		const auto runOffset = allocateRange(
			freeRunRanges_,
			morphRunCount_,
			sparseTargets.size(),
			maxStorageBufferBindingSize_,
			sizeof(MorphTargetRun),
			"mesh morph target runs exceed the storage buffer binding limit");
		if (!runOffset) {
			releaseRange(freeDeltaRanges_, sparseMorphCount_, *deltaOffset, totalDeltas);
			return makeError(runOffset.error().message, runOffset.error().code);
		}
		std::vector<MorphTargetRun> runs;
		runs.reserve(sparseTargets.size());
		std::vector<PackedMorphDelta> deltas;
		deltas.reserve(totalDeltas);
		for (const SparseMorphTargetDesc& target : sparseTargets) {
			MorphTargetRun run;
			run.deltaStart = static_cast<uint32_t>(*deltaOffset + deltas.size());
			run.deltaCount = static_cast<uint32_t>(target.deltas.size());
			runs.push_back(run);
			deltas.insert(deltas.end(), target.deltas.begin(), target.deltas.end());
		}
		const auto ensureAll = [&]() -> Result<void> {
			if (auto result = ensurePoolBuffer(
					sparseMorphBuffer_,
					sparseMorphCapacity_,
					sparseMorphCount_,
					sizeof(PackedMorphDelta),
					wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::CopySrc,
					"sparse morph deltas");
				!result) {
				return result;
			}
			return ensurePoolBuffer(
				morphRunBuffer_,
				morphRunCapacity_,
				morphRunCount_,
				sizeof(MorphTargetRun),
				wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::CopySrc,
				"morph target runs");
		};
		if (auto result = ensureAll(); !result) {
			releaseRange(freeDeltaRanges_, sparseMorphCount_, *deltaOffset, totalDeltas);
			releaseRange(freeRunRanges_, morphRunCount_, *runOffset, sparseTargets.size());
			return makeError(result.error().message, result.error().code);
		}
		if (!deltas.empty()) {
			if (auto result = upload.write(
					sparseMorphBuffer_,
					static_cast<uint64_t>(*deltaOffset) * sizeof(PackedMorphDelta),
					deltas.data(),
					deltas.size() * sizeof(PackedMorphDelta));
				!result) {
				releaseRange(freeDeltaRanges_, sparseMorphCount_, *deltaOffset, totalDeltas);
				releaseRange(freeRunRanges_, morphRunCount_, *runOffset, sparseTargets.size());
				return makeError(result.error().message, result.error().code);
			}
		}
		if (auto result = upload.write(
				morphRunBuffer_,
				static_cast<uint64_t>(*runOffset) * sizeof(MorphTargetRun),
				runs.data(),
				runs.size() * sizeof(MorphTargetRun));
			!result) {
			releaseRange(freeDeltaRanges_, sparseMorphCount_, *deltaOffset, totalDeltas);
			releaseRange(freeRunRanges_, morphRunCount_, *runOffset, sparseTargets.size());
			return makeError(result.error().message, result.error().code);
		}
		mesh.morphRunOffset = static_cast<uint32_t>(*runOffset);
		mesh.morphDeltaOffset = static_cast<uint32_t>(*deltaOffset);
		mesh.morphDeltaCount = static_cast<uint32_t>(totalDeltas);
	}
	return insert(std::move(mesh));
}

MeshRegistry::Handle MeshRegistry::insert(Mesh mesh) { return meshes_.emplace(std::move(mesh)); }

bool MeshRegistry::destroy(Handle handle) noexcept {
	const Mesh* mesh = meshes_.get(handle);
	if (mesh == nullptr)
		return false;
	releaseRange(freeSourceRanges_, deformSourceCount_, mesh->deformSourceOffset, mesh->streams[0].count);
	releaseRange(freeRunRanges_, morphRunCount_, mesh->morphRunOffset, mesh->morphTargetCount);
	releaseRange(freeDeltaRanges_, sparseMorphCount_, mesh->morphDeltaOffset, mesh->morphDeltaCount);
	return meshes_.destroy(handle);
}

Mesh* MeshRegistry::get(Handle handle) noexcept { return meshes_.get(handle); }

const Mesh* MeshRegistry::get(Handle handle) const noexcept { return meshes_.get(handle); }

Result<size_t> MeshRegistry::allocateRange(
	std::vector<Range>& freeRanges,
	uint32_t& totalCount,
	size_t count,
	uint64_t maxBytes,
	uint64_t elementSize,
	const char* errorMessage) {
	if (count == 0)
		return size_t{0};
	size_t offset = totalCount;
	bool reused = false;
	for (size_t rangeIndex = 0; rangeIndex < freeRanges.size(); ++rangeIndex) {
		Range& range = freeRanges[rangeIndex];
		if (range.count < count)
			continue;
		offset = range.offset;
		reused = true;
		if (range.count == count) {
			freeRanges.erase(freeRanges.begin() + static_cast<std::ptrdiff_t>(rangeIndex));
		} else {
			range.offset += count;
			range.count -= count;
		}
		break;
	}
	const size_t nextTotal = reused ? totalCount : totalCount + count;
	if (static_cast<uint64_t>(nextTotal) * elementSize > maxBytes)
		return makeError(errorMessage, "eos.render");
	if (!reused)
		totalCount = static_cast<uint32_t>(nextTotal);
	return offset;
}

void MeshRegistry::releaseRange(
	std::vector<Range>& freeRanges,
	uint32_t& totalCount,
	size_t offset,
	size_t count) noexcept {
	if (count == 0)
		return;
	freeRanges.push_back({offset, count});
	std::sort(freeRanges.begin(), freeRanges.end(), [](const Range& a, const Range& b) { return a.offset < b.offset; });
	for (size_t index = 1; index < freeRanges.size();) {
		Range& previous = freeRanges[index - 1];
		const Range& current = freeRanges[index];
		if (previous.offset + previous.count == current.offset) {
			previous.count += current.count;
			freeRanges.erase(freeRanges.begin() + static_cast<std::ptrdiff_t>(index));
		} else {
			++index;
		}
	}
	while (!freeRanges.empty() && freeRanges.back().offset + freeRanges.back().count == totalCount) {
		totalCount = static_cast<uint32_t>(freeRanges.back().offset);
		freeRanges.pop_back();
	}
}

Result<void> MeshRegistry::ensurePoolBuffer(
	wgpu::Buffer& buffer,
	uint32_t& capacity,
	uint32_t required,
	uint64_t elementSize,
	wgpu::BufferUsage usage,
	const char* label) {
	const uint32_t wanted = std::max(1u, required);
	if (buffer && wanted <= capacity)
		return {};
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	const uint64_t maxEntries = maxStorageBufferBindingSize_ / elementSize;
	if (wanted > maxEntries)
		return makeError(std::string(label) + " exceed the storage buffer binding limit", "eos.render");
	const uint32_t nextCapacity = static_cast<uint32_t>(
		std::min<uint64_t>(std::max<uint64_t>(wanted, static_cast<uint64_t>(capacity) * 2u), maxEntries));
	wgpu::BufferDescriptor descriptor{};
	descriptor.label = label;
	descriptor.size = static_cast<uint64_t>(nextCapacity) * elementSize;
	descriptor.usage = usage;
	wgpu::Buffer next = device_.CreateBuffer(&descriptor);
	if (!next)
		return makeError(std::string("failed to grow ") + label, "eos.render");
	if (buffer && capacity > 0 && queue_) {
		wgpu::CommandEncoder encoder = device_.CreateCommandEncoder();
		encoder.CopyBufferToBuffer(buffer, 0, next, 0, static_cast<uint64_t>(capacity) * elementSize);
		wgpu::CommandBuffer commands = encoder.Finish();
		if (commands)
			queue_.Submit(1, &commands);
	}
	buffer = next;
	capacity = nextCapacity;
	return {};
}

void MeshRegistry::clear() noexcept {
	meshes_.clear();
	freeSourceRanges_.clear();
	freeDeltaRanges_.clear();
	freeRunRanges_.clear();
	deformSourceBuffer_ = {};
	sparseMorphBuffer_ = {};
	morphRunBuffer_ = {};
	deformSourceCapacity_ = 0;
	deformSourceCount_ = 0;
	sparseMorphCapacity_ = 0;
	sparseMorphCount_ = 0;
	morphRunCapacity_ = 0;
	morphRunCount_ = 0;
	device_ = {};
	queue_ = {};
	maxStorageBufferBindingSize_ = 0;
}

} // namespace eos::render
