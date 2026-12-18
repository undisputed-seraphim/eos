#include "eos/render/mesh_registry.h"

#include <algorithm>
#include <array>
#include <cstring>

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

struct MeshStream1Vertex {
	eos::math::Vec3f normal{0.0f, 1.0f, 0.0f};
	eos::math::Vec4f tangent{0.0f, 0.0f, 0.0f, 1.0f};
	eos::math::Vec2f uv{};
	eos::math::Vec2f uv1{};
};
static_assert(sizeof(MeshStream1Vertex) == kAttributeStreamStride);

struct MeshStream2Vertex {
	std::array<uint16_t, 4> joints{};
	std::array<uint16_t, 4> weights{};
};
static_assert(sizeof(MeshStream2Vertex) == kSkinStreamStride);

struct MeshStream3Vertex {
	eos::math::Vec3f outlineNormal{};
	eos::math::Vec4f color{1.0f, 1.0f, 1.0f, 1.0f};
};
static_assert(sizeof(MeshStream3Vertex) == kOutlineStreamStride);

} // namespace

void MeshRegistry::initialize(const wgpu::Device& device, uint64_t maxStorageBufferBindingSize) noexcept {
	device_ = device;
	maxStorageBufferBindingSize_ = maxStorageBufferBindingSize;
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
	for (const MorphTargetDesc& target : desc.morphTargets) {
		if (target.positions.size() != vertexCount)
			return makeError("morph target position count does not match positions", "eos.render");
		if (!target.normals.empty() && target.normals.size() != vertexCount)
			return makeError("morph target normal count does not match positions", "eos.render");
		if (!target.tangents.empty() && target.tangents.size() != vertexCount)
			return makeError("morph target tangent count does not match positions", "eos.render");
	}

	Mesh mesh;
	mesh.name = std::string(desc.name);
	if (!desc.joints.empty() && !desc.weights.empty()) {
		mesh.featureMask |= eos::material::featureBit(eos::material::Feature::Skinning);
		for (const std::array<uint16_t, 4>& joint : desc.joints)
			for (const uint16_t index : joint)
				mesh.maxJointIndex = std::max(mesh.maxJointIndex, static_cast<uint32_t>(index));
	}
	if (!desc.morphTargets.empty())
		mesh.featureMask |= eos::material::featureBit(eos::material::Feature::Morph);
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
		std::vector<MeshStream1Vertex> data(vertexCount);
		for (size_t index = 0; index < vertexCount; ++index) {
			if (!desc.normals.empty())
				data[index].normal = desc.normals[index];
			if (!desc.tangents.empty())
				data[index].tangent = desc.tangents[index];
			if (!desc.uvs.empty())
				data[index].uv = desc.uvs[index];
			if (!desc.uv1s.empty())
				data[index].uv1 = desc.uv1s[index];
		}
		if (auto result = createStream(1, data.data(), data.size() * sizeof(MeshStream1Vertex), kAttributeStreamStride);
			!result)
			return makeError(result.error().message, result.error().code);
	}

	if (!desc.joints.empty() || !desc.weights.empty()) {
		std::vector<MeshStream2Vertex> data(vertexCount);
		for (size_t index = 0; index < vertexCount; ++index) {
			if (!desc.joints.empty())
				data[index].joints = desc.joints[index];
			if (!desc.weights.empty())
				data[index].weights = desc.weights[index];
		}
		if (auto result = createStream(2, data.data(), data.size() * sizeof(MeshStream2Vertex), kSkinStreamStride);
			!result)
			return makeError(result.error().message, result.error().code);
	}

	if (!desc.outlineNormals.empty() || !desc.colors.empty()) {
		std::vector<MeshStream3Vertex> data(vertexCount);
		for (size_t index = 0; index < vertexCount; ++index) {
			if (!desc.outlineNormals.empty())
				data[index].outlineNormal = desc.outlineNormals[index];
			if (!desc.colors.empty())
				data[index].color = desc.colors[index];
		}
		if (auto result = createStream(3, data.data(), data.size() * sizeof(MeshStream3Vertex), kOutlineStreamStride);
			!result)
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
	// Morph-only meshes are culled with the same AABB in M3.2 until GPU
	// reduced bounds land; inflate it by the extreme morph deltas so an
	// unskinned morph mesh cannot pop out at the frustum edge.
	if (!desc.morphTargets.empty()) {
		eos::math::Vec3f minimumDelta{0.0f, 0.0f, 0.0f};
		eos::math::Vec3f maximumDelta{0.0f, 0.0f, 0.0f};
		for (const MorphTargetDesc& target : desc.morphTargets) {
			for (const eos::math::Vec3f& delta : target.positions) {
				minimumDelta = eos::math::min(minimumDelta, delta);
				maximumDelta = eos::math::max(maximumDelta, delta);
			}
		}
		mesh.bounds.min += minimumDelta;
		mesh.bounds.max += maximumDelta;
	}

	if (!desc.morphTargets.empty()) {
		mesh.morphVertexCount = static_cast<uint32_t>(vertexCount);
		mesh.morphTargetCount = static_cast<uint32_t>(desc.morphTargets.size());
		mesh.morphWeights.assign(mesh.morphTargetCount, 0.0f);
		const size_t copyCount = std::min(mesh.morphWeights.size(), desc.morphWeights.size());
		std::copy_n(desc.morphWeights.begin(), copyCount, mesh.morphWeights.begin());
		const size_t added = static_cast<size_t>(mesh.morphTargetCount) * vertexCount;
		auto allocated = allocateMorph(added, maxStorageBufferBindingSize_);
		if (!allocated)
			return makeError(allocated.error().message, allocated.error().code);
		const size_t offset = *allocated;
		mesh.morphOffset = static_cast<uint32_t>(offset);
		auto morphData = this->morphData();
		for (size_t target = 0; target < desc.morphTargets.size(); ++target) {
			const MorphTargetDesc& source = desc.morphTargets[target];
			for (size_t vertex = 0; vertex < vertexCount; ++vertex) {
				MorphDeltaVertex& delta = morphData[offset + target * vertexCount + vertex];
				delta = {};
				delta.position = {source.positions[vertex], 0.0f};
				if (!source.normals.empty())
					delta.normal = {source.normals[vertex], 0.0f};
				if (!source.tangents.empty())
					delta.tangent = {source.tangents[vertex], 0.0f};
			}
		}
		const uint32_t previousMorphCapacity = morphCapacity_;
		const bool hadMorphBuffer = static_cast<bool>(morphBuffer_);
		if (auto result = ensureMorphBuffer(static_cast<uint32_t>(morphEntryCount())); !result) {
			releaseMorph(offset, added);
			return makeError(result.error().message, result.error().code);
		}
		morphData = this->morphData();
		const bool fullUpload = !hadMorphBuffer || morphCapacity_ != previousMorphCapacity;
		const size_t uploadOffset = fullUpload ? 0 : offset * sizeof(MorphDeltaVertex);
		const size_t uploadCount = fullUpload ? morphData.size() : added;
		const MorphDeltaVertex* uploadData = morphData.data() + (fullUpload ? 0 : offset);
		if (auto result = upload.write(morphBuffer_, uploadOffset, uploadData, uploadCount * sizeof(MorphDeltaVertex));
			!result) {
			releaseMorph(offset, added);
			return makeError(result.error().message, result.error().code);
		}
	}
	return insert(std::move(mesh));
}

MeshRegistry::Handle MeshRegistry::insert(Mesh mesh) { return meshes_.emplace(std::move(mesh)); }

bool MeshRegistry::destroy(Handle handle) noexcept {
	const Mesh* mesh = meshes_.get(handle);
	if (mesh == nullptr)
		return false;
	const size_t morphCount = static_cast<size_t>(mesh->morphTargetCount) * static_cast<size_t>(mesh->morphVertexCount);
	if (morphCount != 0)
		releaseMorph(mesh->morphOffset, morphCount);
	return meshes_.destroy(handle);
}

Mesh* MeshRegistry::get(Handle handle) noexcept { return meshes_.get(handle); }

const Mesh* MeshRegistry::get(Handle handle) const noexcept { return meshes_.get(handle); }

Result<size_t> MeshRegistry::allocateMorph(size_t count, uint64_t maxStorageBytes) {
	if (count == 0)
		return size_t{0};
	const size_t previousSize = morphData_.size();
	const auto previousRanges = freeMorphRanges_;
	size_t offset = previousSize;
	bool reused = false;
	for (size_t rangeIndex = 0; rangeIndex < freeMorphRanges_.size(); ++rangeIndex) {
		MorphRange& range = freeMorphRanges_[rangeIndex];
		if (range.count < count)
			continue;
		offset = range.offset;
		reused = true;
		if (range.count == count) {
			freeMorphRanges_.erase(freeMorphRanges_.begin() + static_cast<std::ptrdiff_t>(rangeIndex));
		} else {
			range.offset += count;
			range.count -= count;
		}
		break;
	}
	if (!reused)
		morphData_.resize(previousSize + count);
	const uint64_t requiredBytes = static_cast<uint64_t>(morphData_.size()) * sizeof(MorphDeltaVertex);
	if (requiredBytes > maxStorageBytes) {
		morphData_.resize(previousSize);
		freeMorphRanges_ = previousRanges;
		return makeError("mesh morph deltas exceed the storage buffer binding limit", "eos.render");
	}
	return offset;
}

void MeshRegistry::releaseMorph(size_t offset, size_t count) noexcept {
	if (count == 0)
		return;
	freeMorphRanges_.push_back({offset, count});
	std::sort(freeMorphRanges_.begin(), freeMorphRanges_.end(), [](const MorphRange& a, const MorphRange& b) {
		return a.offset < b.offset;
	});
	for (size_t range = 1; range < freeMorphRanges_.size();) {
		MorphRange& previous = freeMorphRanges_[range - 1];
		const MorphRange& current = freeMorphRanges_[range];
		if (previous.offset + previous.count == current.offset) {
			previous.count += current.count;
			freeMorphRanges_.erase(freeMorphRanges_.begin() + static_cast<std::ptrdiff_t>(range));
		} else {
			++range;
		}
	}
	while (!freeMorphRanges_.empty() &&
		   freeMorphRanges_.back().offset + freeMorphRanges_.back().count == morphData_.size()) {
		morphData_.resize(freeMorphRanges_.back().offset);
		freeMorphRanges_.pop_back();
	}
}

Result<void> MeshRegistry::ensureMorphBuffer(uint32_t count) {
	const uint32_t required = std::max(1u, count);
	if (required <= morphCapacity_ && morphBuffer_)
		return {};
	if (!device_)
		return makeError("renderer is not initialized", "eos.render");
	const uint64_t maxBytes = maxStorageBufferBindingSize_;
	const uint64_t maxEntries = maxBytes / sizeof(MorphDeltaVertex);
	if (required > maxEntries)
		return makeError("morph delta data exceeds the storage buffer binding limit", "eos.render");
	const uint32_t capacity = static_cast<uint32_t>(
		std::min<uint64_t>(static_cast<uint64_t>(std::max(required, morphCapacity_ * 2)), maxEntries));
	wgpu::BufferDescriptor descriptor{};
	descriptor.label = "morph deltas";
	descriptor.size = static_cast<uint64_t>(capacity) * sizeof(MorphDeltaVertex);
	descriptor.usage = wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopyDst;
	morphBuffer_ = device_.CreateBuffer(&descriptor);
	if (!morphBuffer_)
		return makeError("failed to grow the morph delta buffer", "eos.render");
	morphCapacity_ = capacity;
	return {};
}

void MeshRegistry::clear() noexcept {
	meshes_.clear();
	morphData_.clear();
	freeMorphRanges_.clear();
	morphBuffer_ = {};
	morphCapacity_ = 0;
	device_ = {};
	maxStorageBufferBindingSize_ = 0;
}

} // namespace eos::render
