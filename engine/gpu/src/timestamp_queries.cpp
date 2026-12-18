#include "eos/gpu/timestamp_queries.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <numeric>
#include <utility>

#include "eos/gpu/callback.h"

namespace eos::gpu {

void TimestampRing::configure(uint32_t maxPasses, bool enabled) noexcept {
	maxPasses_ = maxPasses == 0 ? 1u : maxPasses;
	enabled_ = enabled;
	reset();
}

void TimestampRing::reset() noexcept {
	slots_.assign(kSlotCount, Slot{});
	activeSlot_ = kInvalidSlot;
	activeFrame_ = 0;
	activePasses_ = 0;
	droppedFrames_ = 0;
	activeNames_.clear();
	completed_.clear();
}

bool TimestampRing::beginFrame(uint64_t frame) noexcept {
	if (!enabled_ || activeSlot_ != kInvalidSlot)
		return false;
	if (slots_.size() != kSlotCount)
		slots_.assign(kSlotCount, Slot{});
	uint32_t slot = kInvalidSlot;
	for (uint32_t index = 0; index < slots_.size(); ++index) {
		if (!slots_[index].inUse) {
			slot = index;
			break;
		}
	}
	if (slot == kInvalidSlot) {
		++droppedFrames_;
		return false;
	}
	Slot& entry = slots_[slot];
	entry.frame = frame;
	entry.inUse = true;
	entry.passCount = 0;
	entry.passNames.clear();
	activeSlot_ = slot;
	activeFrame_ = frame;
	activePasses_ = 0;
	activeNames_.clear();
	return true;
}

uint32_t TimestampRing::beginPass(std::string_view name) {
	if (activeSlot_ == kInvalidSlot || activePasses_ >= maxPasses_)
		return UINT32_MAX;
	activeNames_.emplace_back(name);
	const uint32_t queryIndex = activePasses_ * 2;
	++activePasses_;
	return queryIndex;
}

void TimestampRing::dropLastPass() noexcept {
	if (activeSlot_ == kInvalidSlot || activePasses_ == 0)
		return;
	--activePasses_;
	activeNames_.pop_back();
}

uint32_t TimestampRing::finishFrame() noexcept {
	if (activeSlot_ == kInvalidSlot)
		return kInvalidSlot;
	const uint32_t slot = activeSlot_;
	Slot& entry = slots_[slot];
	entry.passCount = activePasses_;
	entry.passNames = std::move(activeNames_);
	activeSlot_ = kInvalidSlot;
	activePasses_ = 0;
	activeNames_.clear();
	if (entry.passCount == 0) {
		entry.inUse = false;
		entry.frame = 0;
		return kInvalidSlot;
	}
	return slot;
}

void TimestampRing::completeFrame(uint32_t slot, uint64_t frame, std::span<const uint64_t> timestamps) {
	if (slot >= slots_.size())
		return;
	Slot& entry = slots_[slot];
	if (!entry.inUse || entry.frame != frame)
		return;
	if (timestamps.size() < static_cast<size_t>(entry.passCount) * 2) {
		entry.inUse = false;
		entry.frame = 0;
		entry.passCount = 0;
		entry.passNames.clear();
		return;
	}
	FrameTiming timing;
	timing.frame = frame;
	timing.passes.reserve(entry.passCount + 1);
	for (uint32_t index = 0; index < entry.passCount; ++index) {
		const uint64_t begin = timestamps[static_cast<size_t>(index) * 2];
		const uint64_t end = timestamps[static_cast<size_t>(index) * 2 + 1];
		const double milliseconds = end >= begin ? static_cast<double>(end - begin) * 1.0e-6 : 0.0;
		const std::string& name = entry.passNames[index];
		const auto existing = std::find_if(
			timing.passes.begin(), timing.passes.end(), [&](const PassTiming& pass) { return pass.name == name; });
		if (existing != timing.passes.end())
			existing->milliseconds += milliseconds;
		else
			timing.passes.push_back({name, milliseconds});
	}
	uint64_t resolution = 0;
	for (size_t index = 1; index < static_cast<size_t>(entry.passCount) * 2; ++index) {
		const uint64_t first = timestamps[0];
		const uint64_t delta = timestamps[index] > first ? timestamps[index] - first : first - timestamps[index];
		if (delta != 0)
			resolution = resolution == 0 ? delta : std::gcd(resolution, delta);
	}
	timing.timestampResolutionNs = resolution;
	// Whole-frame span from the first pass begin to the last pass end.
	const uint64_t frameBegin = timestamps[0];
	const uint64_t frameEnd = timestamps[static_cast<size_t>(entry.passCount) * 2 - 1];
	const double frameMs = frameEnd >= frameBegin ? static_cast<double>(frameEnd - frameBegin) * 1.0e-6 : 0.0;
	timing.passes.push_back({"frame", frameMs});
	const auto insertAt =
		std::lower_bound(completed_.begin(), completed_.end(), frame, [](const FrameTiming& value, uint64_t key) {
			return value.frame < key;
		});
	if (insertAt == completed_.end() || insertAt->frame != frame)
		completed_.insert(insertAt, std::move(timing));
	if (completed_.size() > kMaxCompletedFrames) {
		completed_.erase(completed_.begin());
		++droppedFrames_;
	}
	entry.inUse = false;
	entry.frame = 0;
	entry.passCount = 0;
	entry.passNames.clear();
}

std::vector<FrameTiming> TimestampRing::takeResults() {
	std::vector<FrameTiming> results = std::move(completed_);
	completed_.clear();
	return results;
}

void TimestampRing::abortFrame(uint32_t slot, uint64_t frame) noexcept {
	if (slot >= slots_.size())
		return;
	Slot& entry = slots_[slot];
	if (!entry.inUse || entry.frame != frame)
		return;
	entry.inUse = false;
	entry.frame = 0;
	entry.passCount = 0;
	entry.passNames.clear();
}

bool TimestampRing::slotInUse(uint32_t slot) const noexcept { return slot < slots_.size() && slots_[slot].inUse; }

struct TimestampQueries::Impl {
	TimestampRing ring;
	wgpu::Device device;
	wgpu::QuerySet querySet;
	wgpu::Buffer resolveBuffer;
	std::array<wgpu::Buffer, TimestampRing::kSlotCount> readbackBuffers{};
	uint32_t maxPasses = TimestampRing::kDefaultMaxPasses;
	uint64_t frame = 0;
	uint32_t activeSlot = TimestampRing::kInvalidSlot;
	uint32_t passCount = 0;
	bool frameActive = false;
	bool mapPending = false;
};

TimestampQueries::TimestampQueries() = default;

TimestampQueries::~TimestampQueries() { release(); }

Result<void> TimestampQueries::initialize(wgpu::Device device, bool supported, uint32_t maxPasses) {
	release();
	if (!supported || !device)
		return {};
	auto impl = std::make_shared<Impl>();
	impl->device = device;
	impl->maxPasses = maxPasses == 0 ? 1u : maxPasses;
	impl->ring.configure(impl->maxPasses, false);

	wgpu::QuerySetDescriptor querySetDescriptor{};
	querySetDescriptor.label = "frame timestamps";
	querySetDescriptor.type = wgpu::QueryType::Timestamp;
	querySetDescriptor.count = impl->maxPasses * 2;
	impl->querySet = device.CreateQuerySet(&querySetDescriptor);
	if (!impl->querySet)
		return makeError("failed to create timestamp query set", "eos.gpu.timestamp");

	const uint64_t queryBytes = static_cast<uint64_t>(impl->maxPasses) * 2 * sizeof(uint64_t);
	wgpu::BufferDescriptor resolveDescriptor{};
	resolveDescriptor.label = "timestamp resolve";
	resolveDescriptor.size = queryBytes;
	resolveDescriptor.usage = wgpu::BufferUsage::QueryResolve | wgpu::BufferUsage::CopySrc;
	impl->resolveBuffer = device.CreateBuffer(&resolveDescriptor);
	if (!impl->resolveBuffer)
		return makeError("failed to create timestamp resolve buffer", "eos.gpu.timestamp");

	for (uint32_t index = 0; index < TimestampRing::kSlotCount; ++index) {
		wgpu::BufferDescriptor readbackDescriptor{};
		readbackDescriptor.label = "timestamp readback";
		readbackDescriptor.size = queryBytes;
		readbackDescriptor.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead;
		impl->readbackBuffers[index] = device.CreateBuffer(&readbackDescriptor);
		if (!impl->readbackBuffers[index])
			return makeError("failed to create timestamp readback buffer", "eos.gpu.timestamp");
	}
	impl_ = std::move(impl);
	return {};
}

void TimestampQueries::release() noexcept {
	if (!impl_)
		return;
	impl_->ring.reset();
	for (wgpu::Buffer& buffer : impl_->readbackBuffers)
		buffer = {};
	impl_->resolveBuffer = {};
	impl_->querySet = {};
	impl_->device = nullptr;
	impl_->activeSlot = TimestampRing::kInvalidSlot;
	impl_->passCount = 0;
	impl_->frameActive = false;
	impl_->mapPending = false;
	impl_.reset();
}

void TimestampQueries::setEnabled(bool enabled) noexcept {
	if (!impl_ || !impl_->querySet) {
		if (impl_)
			impl_->ring.setEnabled(false);
		return;
	}
	impl_->ring.setEnabled(enabled);
}

bool TimestampQueries::enabled() const noexcept { return impl_ && impl_->ring.enabled(); }

bool TimestampQueries::supported() const noexcept { return impl_ && static_cast<bool>(impl_->querySet); }

bool TimestampQueries::beginFrame(uint64_t frame) noexcept {
	if (!impl_ || !impl_->ring.enabled())
		return false;
	if (impl_->frameActive)
		return false;
	if (!impl_->ring.beginFrame(frame))
		return false;
	impl_->frame = frame;
	impl_->activeSlot = impl_->ring.activeSlot();
	impl_->passCount = 0;
	impl_->frameActive = true;
	impl_->mapPending = false;
	return true;
}

uint32_t TimestampQueries::beginPass(std::string_view name) {
	if (!impl_ || !impl_->frameActive)
		return UINT32_MAX;
	const uint32_t index = impl_->ring.beginPass(name);
	if (index != UINT32_MAX)
		impl_->passCount += 1;
	return index;
}

void TimestampQueries::dropLastPass() noexcept {
	if (!impl_ || !impl_->frameActive || impl_->passCount == 0)
		return;
	impl_->ring.dropLastPass();
	--impl_->passCount;
}

const wgpu::QuerySet& TimestampQueries::querySet() const noexcept {
	static wgpu::QuerySet empty;
	return impl_ ? impl_->querySet : empty;
}

uint64_t TimestampQueries::droppedFrames() const noexcept { return impl_ ? impl_->ring.droppedFrames() : 0; }

void TimestampQueries::recordResolve(wgpu::CommandEncoder& encoder) {
	if (!impl_ || !impl_->frameActive)
		return;
	const uint32_t passCount = impl_->passCount;
	const uint32_t slot = impl_->ring.finishFrame();
	impl_->frameActive = false;
	impl_->passCount = 0;
	impl_->activeSlot = slot;
	if (slot == TimestampRing::kInvalidSlot || passCount == 0 || !encoder)
		return;
	const uint64_t bytes = static_cast<uint64_t>(passCount) * 2 * sizeof(uint64_t);
	encoder.ResolveQuerySet(impl_->querySet, 0, passCount * 2, impl_->resolveBuffer, 0);
	encoder.CopyBufferToBuffer(impl_->resolveBuffer, 0, impl_->readbackBuffers[slot], 0, bytes);
}

void TimestampQueries::afterSubmit(const wgpu::Queue& queue) {
	if (!impl_ || impl_->activeSlot == TimestampRing::kInvalidSlot)
		return;
	const uint32_t slot = impl_->activeSlot;
	impl_->activeSlot = TimestampRing::kInvalidSlot;
	if (!queue)
		return;
	const uint64_t frame = impl_->frame;
	const uint64_t readBytes = static_cast<uint64_t>(impl_->maxPasses) * 2 * sizeof(uint64_t);
	wgpu::Buffer buffer = impl_->readbackBuffers[slot];
	if (!buffer)
		return;
	std::weak_ptr<Impl> weak = impl_;
	buffer.MapAsync(
		wgpu::MapMode::Read,
		0,
		readBytes,
		callbackMode(),
		[weak, slot, frame, buffer, readBytes](wgpu::MapAsyncStatus status, wgpu::StringView) {
			auto locked = weak.lock();
			if (!locked)
				return;
			if (status != wgpu::MapAsyncStatus::Success) {
				locked->ring.abortFrame(slot, frame);
				return;
			}
			const auto* mapped = static_cast<const uint8_t*>(buffer.GetConstMappedRange(0, readBytes));
			if (mapped == nullptr) {
				buffer.Unmap();
				locked->ring.abortFrame(slot, frame);
				return;
			}
			const size_t count = static_cast<size_t>(locked->maxPasses) * 2;
			std::vector<uint64_t> values(count);
			std::memcpy(values.data(), mapped, count * sizeof(uint64_t));
			buffer.Unmap();
			locked->ring.completeFrame(slot, frame, values);
		});
}

std::vector<FrameTiming> TimestampQueries::takeResults() {
	return impl_ ? impl_->ring.takeResults() : std::vector<FrameTiming>{};
}

} // namespace eos::gpu
