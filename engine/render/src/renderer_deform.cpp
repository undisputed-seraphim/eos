#include "eos/render/renderer.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <deque>
#include <mutex>
#include <utility>
#include <vector>

#include "eos/core/log.h"
#include "eos/gpu/upload_ring.h"
#include "eos/render/engine_layouts.h"
#include "eos/render/render_passes.h"
#include "predeform_0_compute.h"
#include "predeform_1_compute.h"
#include "predeform_2_compute.h"
#include "predeform_3_compute.h"
#include "predeform_bounds_compute.h"

namespace eos::render {
namespace {

constexpr const char* kLogger = "eos.render";
constexpr uint64_t kArenaAlignment = 256;
constexpr uint32_t kComputeBoundsKey = 4;

[[nodiscard]] uint64_t alignUp(uint64_t value, uint64_t alignment) noexcept {
	return (value + alignment - 1u) / alignment * alignment;
}

[[nodiscard]] float orderedToFloat(uint32_t bits) noexcept {
	const uint32_t mask = (bits & 0x80000000u) != 0u ? 0x80000000u : 0xFFFFFFFFu;
	bits ^= mask;
	float value = 0.0f;
	std::memcpy(&value, &bits, sizeof(value));
	return value;
}

[[nodiscard]] eos::math::AABB decodeBounds(const uint32_t* words) noexcept {
	eos::math::AABB bounds;
	bounds.min = {orderedToFloat(words[0]), orderedToFloat(words[1]), orderedToFloat(words[2])};
	bounds.max = {orderedToFloat(words[3]), orderedToFloat(words[4]), orderedToFloat(words[5])};
	return bounds;
}

[[nodiscard]] bool pipelineReady(const eos::gpu::ComputePipelineCache& cache, uint64_t key) noexcept {
	return static_cast<bool>(cache.get(key));
}

struct CompletedBounds {
	uint64_t frame = 0;
	std::vector<uint32_t> objectIds;
	std::vector<eos::math::Mat4f> transforms;
	std::vector<uint32_t> words;
};

} // namespace

struct BoundsReadbackState {
	std::mutex mutex;
	std::array<bool, 3> slotBusy{};
	std::array<uint64_t, 3> slotFrames{};
	std::array<uint32_t, 3> slotCounts{};
	std::array<std::vector<uint32_t>, 3> slotObjectIds;
	std::array<std::vector<eos::math::Mat4f>, 3> slotTransforms;
	std::deque<CompletedBounds> completed;
};

Result<void> Renderer::initializeDeformSystem() {
	releaseDeformSystem();

	wgpu::BindGroupLayoutEntry entries[9]{};
	for (uint32_t binding = 0; binding < 8; ++binding) {
		entries[binding].binding = binding;
		entries[binding].visibility = wgpu::ShaderStage::Compute;
		entries[binding].buffer.type =
			binding >= 6 ? wgpu::BufferBindingType::Storage : wgpu::BufferBindingType::ReadOnlyStorage;
		entries[binding].buffer.minBindingSize = 0;
	}
	entries[8].binding = 8;
	entries[8].visibility = wgpu::ShaderStage::Compute;
	entries[8].buffer.type = wgpu::BufferBindingType::Uniform;
	entries[8].buffer.hasDynamicOffset = true;
	entries[8].buffer.minBindingSize = sizeof(DeformDispatchParams);

	wgpu::BindGroupLayoutDescriptor layoutDescriptor{};
	layoutDescriptor.label = "pre-deform bind group layout";
	layoutDescriptor.entryCount = 9;
	layoutDescriptor.entries = entries;
	deformLayout_ = device_.CreateBindGroupLayout(&layoutDescriptor);
	if (!deformLayout_)
		return makeError("failed to create the pre-deform bind group layout", "eos.render");

	wgpu::PipelineLayoutDescriptor pipelineLayoutDescriptor{};
	pipelineLayoutDescriptor.label = "pre-deform pipeline layout";
	pipelineLayoutDescriptor.bindGroupLayoutCount = 1;
	pipelineLayoutDescriptor.bindGroupLayouts = &deformLayout_;
	deformPipelineLayout_ = device_.CreatePipelineLayout(&pipelineLayoutDescriptor);
	if (!deformPipelineLayout_)
		return makeError("failed to create the pre-deform pipeline layout", "eos.render");

	const std::array<std::string_view, 4> sources{
		eos::generated::kPredeform0ComputeWgsl(),
		eos::generated::kPredeform1ComputeWgsl(),
		eos::generated::kPredeform2ComputeWgsl(),
		eos::generated::kPredeform3ComputeWgsl()};
	const std::array<const char*, 4> shaderLabels{
		"pre-deform 0 shader", "pre-deform skin shader", "pre-deform morph shader", "pre-deform skin+morph shader"};
	const std::array<const char*, 4> pipelineLabels{
		"pre-deform 0", "pre-deform skin", "pre-deform morph", "pre-deform skin+morph"};
	for (uint32_t variant = 0; variant < 4; ++variant) {
		auto module = eos::material::createShaderModule(device_, shaderLabels[variant], sources[variant]);
		if (!module)
			return makeError(module.error().message, module.error().code);
		deformShaderModules_[variant] = *module;
		wgpu::ComputePipelineDescriptor descriptor{};
		descriptor.label = pipelineLabels[variant];
		descriptor.layout = deformPipelineLayout_;
		descriptor.compute.module = deformShaderModules_[variant];
		descriptor.compute.entryPoint = "csDeform";
		deformPipelines_.request(device_, variant, descriptor);
	}
	auto boundsModule = eos::material::createShaderModule(
		device_, "pre-deform bounds shader", eos::generated::kPredeformBoundsComputeWgsl());
	if (!boundsModule)
		return makeError(boundsModule.error().message, boundsModule.error().code);
	deformBoundsShaderModule_ = *boundsModule;
	{
		wgpu::ComputePipelineDescriptor descriptor{};
		descriptor.label = "deform bounds";
		descriptor.layout = deformPipelineLayout_;
		descriptor.compute.module = deformBoundsShaderModule_;
		descriptor.compute.entryPoint = "csBounds";
		deformPipelines_.request(device_, kComputeBoundsKey, descriptor);
	}
	computePipelineVariants_ = 5;

	deformDispatchStride_ = std::max<uint32_t>(passParamsStride_, 256);
	wgpu::BufferDescriptor dispatchDescriptor{};
	dispatchDescriptor.label = "deform dispatch params";
	dispatchDescriptor.size = static_cast<uint64_t>(deformDispatchStride_) * 4u;
	dispatchDescriptor.usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst;
	deformDispatchBuffer_ = device_.CreateBuffer(&dispatchDescriptor);
	if (!deformDispatchBuffer_)
		return makeError("failed to create the deform dispatch buffer", "eos.render");
	for (uint32_t slot = 0; slot < 4; ++slot)
		deformDispatchOffsets_[slot] = slot * deformDispatchStride_;

	deformDispatchData_.assign(4, DeformDispatchParams{});
	boundsReadbackState_ = std::make_shared<BoundsReadbackState>();
	deformSystemReady_ = true;
	EOS_LOG_INFO(
		kLogger,
		"pre-deform compute pipelines: {} variants (4 skinning/morph + bounds), reported separately from draw variants",
		computePipelineVariants_);
	return {};
}

void Renderer::releaseDeformSystem() noexcept {
	deformPipelines_.clear();
	for (wgpu::ShaderModule& module : deformShaderModules_)
		module = {};
	deformBoundsShaderModule_ = {};
	deformBindGroup_ = {};
	deformArena_ = {};
	deformArenaCapacity_ = 0;
	deformInstanceBuffer_ = {};
	deformInstanceCapacity_ = 0;
	activeMorphBuffer_ = {};
	activeMorphCapacity_ = 0;
	deformBoundsBuffer_ = {};
	deformBoundsCapacity_ = 0;
	deformDispatchBuffer_ = {};
	deformDispatchStride_ = 0;
	deformDispatchOffsets_ = {};
	deformLayout_ = {};
	deformPipelineLayout_ = {};
	for (wgpu::Buffer& buffer : boundsReadbackBuffers_)
		buffer = {};
	boundsReadbackCapacities_ = {};
	boundsReadbackSlotBusy_ = {};
	boundsReadbackState_.reset();
	deformDraws_.clear();
	deformInstances_.clear();
	activeMorphTargets_.clear();
	deformDispatchData_.clear();
	deformFrameMeta_.clear();
	cachedDeformedBounds_.clear();
	deformedBoundsGeneration_ = 0;
	sceneSnapshotBoundsGeneration_ = 0;
	deformGroupCounts_ = {};
	deformGroupOffsets_ = {};
	deformGroupMaxVertex_ = {};
	deformMaxWorkgroups_ = 0;
	computePipelineVariants_ = 0;
	deformFrameActive_ = false;
	boundsPendingSlot_ = -1;
	boundsPendingFrame_ = 0;
	boundsPendingCount_ = 0;
	boundsSequence_ = 0;
	deformSystemReady_ = false;
}

Result<void> Renderer::updateDeformFrame(std::span<const PendingDeform> pending) {
	deformInstances_.clear();
	deformFrameMeta_.clear();
	deformGroupCounts_ = {};
	deformGroupOffsets_ = {};
	deformGroupMaxVertex_ = {};
	deformMaxWorkgroups_ = 0;
	deformFrameActive_ = false;
	if (pending.empty())
		return {};

	const bool ready = pipelineReady(deformPipelines_, kComputeBoundsKey) && pipelineReady(deformPipelines_, 1) &&
					   pipelineReady(deformPipelines_, 2) && pipelineReady(deformPipelines_, 3);
	if (!ready)
		return {};

	std::array<std::vector<const PendingDeform*>, 4> groups;
	for (const PendingDeform& item : pending) {
		if (item.variant >= 1 && item.variant <= 3)
			groups[item.variant].push_back(&item);
	}

	uint64_t arenaBytes = 0;
	for (uint32_t variant = 1; variant <= 3; ++variant) {
		deformGroupOffsets_[variant] = static_cast<uint32_t>(deformInstances_.size());
		for (const PendingDeform* item : groups[variant]) {
			const uint32_t vertexCount = item->mesh->streams[0].count;
			if (vertexCount == 0)
				continue;
			const uint64_t positionOffset = arenaBytes;
			arenaBytes =
				alignUp(arenaBytes + static_cast<uint64_t>(vertexCount) * kPositionStreamStride, kArenaAlignment);
			const uint64_t normalOffset = arenaBytes;
			arenaBytes =
				alignUp(arenaBytes + static_cast<uint64_t>(vertexCount) * kNormalTangentStreamStride, kArenaAlignment);
			uint64_t outlineOffset = 0;
			if (item->hasOutline) {
				outlineOffset = arenaBytes;
				arenaBytes =
					alignUp(arenaBytes + static_cast<uint64_t>(vertexCount) * kOutlineStreamStride, kArenaAlignment);
			}
			DeformInstanceGpu instance;
			instance.sourceBase = item->mesh->deformSourceOffset;
			instance.positionBase = static_cast<uint32_t>(positionOffset / 4u);
			instance.normalBase = static_cast<uint32_t>(normalOffset / 4u);
			instance.outlineBase = static_cast<uint32_t>(outlineOffset / 4u);
			instance.vertexCount = vertexCount;
			instance.paletteBase = item->paletteBase;
			instance.activeMorphOffset = item->activeMorphOffset;
			instance.activeMorphCount = item->activeMorphCount;
			instance.flags = item->variant | (item->hasOutline ? kDeformFlagOutline : 0u);
			deformInstances_.push_back(instance);
			DeformFrameMeta meta;
			meta.objectId = item->objectId;
			meta.transform = item->skinned ? eos::math::Mat4f::identity() : item->transform;
			deformFrameMeta_.push_back(meta);
			if (item->instanceIndex < deformDraws_.size()) {
				DeformDrawInfo& draw = deformDraws_[item->instanceIndex];
				draw.vertexCount = vertexCount;
				draw.positionByteOffset = static_cast<uint32_t>(positionOffset);
				draw.normalByteOffset = static_cast<uint32_t>(normalOffset);
				draw.outlineByteOffset = static_cast<uint32_t>(outlineOffset);
				draw.active = true;
				draw.hasOutline = item->hasOutline;
				draw.requiresDeform = true;
			}
			++deformGroupCounts_[variant];
			deformGroupMaxVertex_[variant] = std::max(deformGroupMaxVertex_[variant], vertexCount);
		}
		if (deformGroupMaxVertex_[variant] != 0) {
			const uint32_t workgroups = (deformGroupMaxVertex_[variant] + 63u) / 64u;
			deformMaxWorkgroups_ = std::max(deformMaxWorkgroups_, workgroups);
		}
	}
	if (deformInstances_.empty())
		return {};

	// Grow the shared arena with a device copy of the previous contents.
	const uint64_t requiredArena = std::max<uint64_t>(arenaBytes, kArenaAlignment);
	if (!deformArena_ || requiredArena > deformArenaCapacity_) {
		const uint64_t capacity = std::max(requiredArena, deformArenaCapacity_ * 2u);
		wgpu::BufferDescriptor descriptor{};
		descriptor.label = "deformed vertex arena";
		descriptor.size = capacity;
		descriptor.usage = static_cast<wgpu::BufferUsage>(
			static_cast<uint64_t>(wgpu::BufferUsage::Storage) | static_cast<uint64_t>(wgpu::BufferUsage::Vertex) |
			static_cast<uint64_t>(wgpu::BufferUsage::CopyDst) | static_cast<uint64_t>(wgpu::BufferUsage::CopySrc));
		wgpu::Buffer next = device_.CreateBuffer(&descriptor);
		if (!next)
			return makeError("failed to grow the deformed vertex arena", "eos.render");
		if (deformArena_ && deformArenaCapacity_ != 0) {
			wgpu::CommandEncoder encoder = device_.CreateCommandEncoder();
			encoder.CopyBufferToBuffer(deformArena_, 0, next, 0, deformArenaCapacity_);
			wgpu::CommandBuffer commands = encoder.Finish();
			if (commands) {
				queue_.Submit(1, &commands);
				++stats_.wgpuCalls;
			}
		}
		deformArena_ = next;
		deformArenaCapacity_ = capacity;
	}

	const auto ensureStorageBuffer = [&](wgpu::Buffer& buffer,
										 uint32_t& capacity,
										 uint32_t required,
										 uint64_t elementSize,
										 wgpu::BufferUsage usage,
										 const char* label) -> Result<void> {
		const uint32_t wanted = std::max(1u, required);
		if (buffer && wanted <= capacity)
			return {};
		const uint32_t nextCapacity = std::max(wanted, capacity * 2u);
		wgpu::BufferDescriptor descriptor{};
		descriptor.label = label;
		descriptor.size = static_cast<uint64_t>(nextCapacity) * elementSize;
		descriptor.usage = usage;
		wgpu::Buffer next = device_.CreateBuffer(&descriptor);
		if (!next)
			return makeError(std::string("failed to grow ") + label, "eos.render");
		buffer = next;
		capacity = nextCapacity;
		return {};
	};
	const wgpu::BufferUsage storageUsage = static_cast<wgpu::BufferUsage>(
		static_cast<uint64_t>(wgpu::BufferUsage::Storage) | static_cast<uint64_t>(wgpu::BufferUsage::CopyDst) |
		static_cast<uint64_t>(wgpu::BufferUsage::CopySrc));
	if (auto result = ensureStorageBuffer(
			deformInstanceBuffer_,
			deformInstanceCapacity_,
			static_cast<uint32_t>(deformInstances_.size()),
			sizeof(DeformInstanceGpu),
			storageUsage,
			"deform instances");
		!result)
		return makeError(result.error().message, result.error().code);
	if (auto result = ensureStorageBuffer(
			activeMorphBuffer_,
			activeMorphCapacity_,
			static_cast<uint32_t>(activeMorphTargets_.size()),
			sizeof(ActiveMorphTarget),
			storageUsage,
			"active morph targets");
		!result)
		return makeError(result.error().message, result.error().code);
	if (auto result = ensureStorageBuffer(
			deformBoundsBuffer_,
			deformBoundsCapacity_,
			static_cast<uint32_t>(deformInstances_.size() * kDeformBoundsWords),
			sizeof(uint32_t),
			storageUsage,
			"deform bounds");
		!result)
		return makeError(result.error().message, result.error().code);

	if (auto result = upload_.write(
			deformInstanceBuffer_, 0, deformInstances_.data(), deformInstances_.size() * sizeof(DeformInstanceGpu));
		!result)
		return makeError(result.error().message, result.error().code);
	if (!activeMorphTargets_.empty()) {
		if (auto result = upload_.write(
				activeMorphBuffer_,
				0,
				activeMorphTargets_.data(),
				activeMorphTargets_.size() * sizeof(ActiveMorphTarget));
			!result)
			return makeError(result.error().message, result.error().code);
	}
	for (uint32_t variant = 0; variant < 4; ++variant) {
		DeformDispatchParams params{};
		params.instanceOffset = deformGroupOffsets_[variant];
		deformDispatchData_[variant] = params;
		if (auto result = upload_.write(
				deformDispatchBuffer_,
				deformDispatchOffsets_[variant],
				&deformDispatchData_[variant],
				sizeof(DeformDispatchParams));
			!result) {
			return makeError(result.error().message, result.error().code);
		}
	}
	rebuildDeformBindGroup();
	if (!deformBindGroup_)
		return makeError("failed to build the pre-deform bind group", "eos.render");
	deformFrameActive_ = true;
	return {};
}

void Renderer::rebuildDeformBindGroup() {
	if (!deformLayout_ || !deformSystemReady_ || !meshes_.deformSourceBuffer() || !meshes_.morphRunBuffer() ||
		!meshes_.sparseMorphBuffer() || !deformInstanceBuffer_ || !activeMorphBuffer_ || !skinBuffer_ ||
		!deformArena_ || !deformBoundsBuffer_ || !deformDispatchBuffer_) {
		deformBindGroup_ = {};
		return;
	}
	wgpu::BindGroupEntry entries[9]{};
	const auto setBuffer = [&](uint32_t binding, const wgpu::Buffer& buffer) {
		entries[binding].binding = binding;
		entries[binding].buffer = buffer;
		entries[binding].size = wgpu::kWholeSize;
	};
	setBuffer(0, meshes_.deformSourceBuffer());
	setBuffer(1, meshes_.morphRunBuffer());
	setBuffer(2, meshes_.sparseMorphBuffer());
	setBuffer(3, deformInstanceBuffer_);
	setBuffer(4, activeMorphBuffer_);
	setBuffer(5, skinBuffer_);
	setBuffer(6, deformArena_);
	setBuffer(7, deformBoundsBuffer_);
	entries[8].binding = 8;
	entries[8].buffer = deformDispatchBuffer_;
	entries[8].offset = 0;
	entries[8].size = sizeof(DeformDispatchParams);
	wgpu::BindGroupDescriptor descriptor{};
	descriptor.label = "pre-deform bind group";
	descriptor.layout = deformLayout_;
	descriptor.entryCount = 9;
	descriptor.entries = entries;
	deformBindGroup_ = device_.CreateBindGroup(&descriptor);
}

void Renderer::drainBoundsReadback() {
	if (!boundsReadbackState_)
		return;
	std::deque<CompletedBounds> completed;
	{
		std::lock_guard lock(boundsReadbackState_->mutex);
		completed.swap(boundsReadbackState_->completed);
	}
	bool changed = false;
	for (CompletedBounds& result : completed) {
		if (result.frame <= boundsReadbackFrame_)
			continue;
		if (result.objectIds.size() != result.transforms.size() ||
			result.words.size() < result.objectIds.size() * kDeformBoundsWords)
			continue;
		boundsReadbackFrame_ = result.frame;
		cachedDeformedBounds_.clear();
		for (size_t index = 0; index < result.objectIds.size(); ++index) {
			const eos::math::AABB local = decodeBounds(&result.words[index * kDeformBoundsWords]);
			if (!local.valid())
				continue;
			CachedDeformedBounds cached;
			cached.bounds = eos::math::transformed(local, result.transforms[index]);
			cached.frame = result.frame;
			cachedDeformedBounds_.emplace(result.objectIds[index], cached);
		}
		changed = true;
	}
	if (changed)
		++deformedBoundsGeneration_;
}

void Renderer::issueBoundsReadback(wgpu::CommandEncoder& encoder, uint32_t instanceCount) {
	boundsPendingSlot_ = -1;
	if (instanceCount == 0 || !boundsReadbackState_ || !deformBoundsBuffer_)
		return;
	int32_t slot = -1;
	{
		std::lock_guard lock(boundsReadbackState_->mutex);
		for (uint32_t candidate = 0; candidate < 3; ++candidate) {
			if (!boundsReadbackState_->slotBusy[candidate]) {
				slot = static_cast<int32_t>(candidate);
				boundsReadbackState_->slotBusy[candidate] = true;
				break;
			}
		}
	}
	if (slot < 0)
		return;
	const uint32_t bytes = instanceCount * kDeformBoundsWords * sizeof(uint32_t);
	wgpu::Buffer& buffer = boundsReadbackBuffers_[static_cast<size_t>(slot)];
	if (!buffer || boundsReadbackCapacities_[static_cast<size_t>(slot)] < bytes) {
		const uint32_t capacity = std::max(bytes, boundsReadbackCapacities_[static_cast<size_t>(slot)] * 2u);
		wgpu::BufferDescriptor descriptor{};
		descriptor.label = "deform bounds readback";
		descriptor.size = capacity;
		descriptor.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead;
		buffer = device_.CreateBuffer(&descriptor);
		boundsReadbackCapacities_[static_cast<size_t>(slot)] = buffer ? capacity : 0;
		if (!buffer) {
			std::lock_guard lock(boundsReadbackState_->mutex);
			boundsReadbackState_->slotBusy[static_cast<size_t>(slot)] = false;
			return;
		}
	}
	const uint64_t frame = ++boundsSequence_;
	{
		std::lock_guard lock(boundsReadbackState_->mutex);
		auto& ids = boundsReadbackState_->slotObjectIds[static_cast<size_t>(slot)];
		auto& transforms = boundsReadbackState_->slotTransforms[static_cast<size_t>(slot)];
		ids.clear();
		transforms.clear();
		ids.reserve(deformFrameMeta_.size());
		transforms.reserve(deformFrameMeta_.size());
		for (const DeformFrameMeta& meta : deformFrameMeta_) {
			ids.push_back(meta.objectId);
			transforms.push_back(meta.transform);
		}
		boundsReadbackState_->slotFrames[static_cast<size_t>(slot)] = frame;
		boundsReadbackState_->slotCounts[static_cast<size_t>(slot)] = instanceCount;
	}
	if (encoder)
		encoder.CopyBufferToBuffer(deformBoundsBuffer_, 0, buffer, 0, bytes);
	boundsPendingSlot_ = slot;
	boundsPendingFrame_ = frame;
	boundsPendingCount_ = instanceCount;
}

void Renderer::afterBoundsSubmit() {
	if (boundsPendingSlot_ < 0 || !boundsReadbackState_)
		return;
	const int32_t slot = boundsPendingSlot_;
	const uint64_t frame = boundsPendingFrame_;
	const uint32_t count = boundsPendingCount_;
	boundsPendingSlot_ = -1;
	const size_t slotIndex = static_cast<size_t>(slot);
	const uint32_t bytes = count * kDeformBoundsWords * sizeof(uint32_t);
	wgpu::Buffer buffer = boundsReadbackBuffers_[slotIndex];
	if (!buffer) {
		std::lock_guard lock(boundsReadbackState_->mutex);
		boundsReadbackState_->slotBusy[slotIndex] = false;
		return;
	}
	std::weak_ptr<BoundsReadbackState> weak = boundsReadbackState_;
	buffer.MapAsync(
		wgpu::MapMode::Read,
		0,
		bytes,
		eos::gpu::callbackMode(),
		[weak, slotIndex, frame, count, buffer, bytes](wgpu::MapAsyncStatus status, wgpu::StringView) {
			auto state = weak.lock();
			if (!state)
				return;
			if (status != wgpu::MapAsyncStatus::Success) {
				buffer.Unmap();
				std::lock_guard lock(state->mutex);
				state->slotBusy[slotIndex] = false;
				return;
			}
			const auto* mapped = static_cast<const uint8_t*>(buffer.GetConstMappedRange(0, bytes));
			if (mapped == nullptr) {
				buffer.Unmap();
				std::lock_guard lock(state->mutex);
				state->slotBusy[slotIndex] = false;
				return;
			}
			CompletedBounds completed;
			completed.frame = frame;
			completed.words.resize(static_cast<size_t>(count) * kDeformBoundsWords);
			std::memcpy(completed.words.data(), mapped, completed.words.size() * sizeof(uint32_t));
			{
				std::lock_guard lock(state->mutex);
				completed.objectIds = std::move(state->slotObjectIds[slotIndex]);
				completed.transforms = std::move(state->slotTransforms[slotIndex]);
				state->slotObjectIds[slotIndex].clear();
				state->slotTransforms[slotIndex].clear();
				state->slotBusy[slotIndex] = false;
				state->completed.push_back(std::move(completed));
			}
			buffer.Unmap();
		});
}

std::optional<Renderer::DeformStreamDebug> Renderer::deformStreamDebug(uint32_t objectId) const {
	for (const DrawListEntry& entry : drawList_.entries()) {
		if (entry.item.objectId != objectId || entry.instanceIndex >= deformDraws_.size())
			continue;
		const DeformDrawInfo& draw = deformDraws_[entry.instanceIndex];
		if (!draw.active || !deformArena_)
			return std::nullopt;
		DeformStreamDebug debug;
		debug.arena = deformArena_;
		debug.vertexCount = draw.vertexCount;
		debug.positionByteOffset = draw.positionByteOffset;
		debug.normalByteOffset = draw.normalByteOffset;
		debug.outlineByteOffset = draw.outlineByteOffset;
		debug.hasOutline = draw.hasOutline;
		return debug;
	}
	return std::nullopt;
}

bool Renderer::hasDeformedBounds(uint32_t objectId) const noexcept {
	const auto found = cachedDeformedBounds_.find(objectId);
	return found != cachedDeformedBounds_.end() && found->second.bounds.valid();
}

} // namespace eos::render
