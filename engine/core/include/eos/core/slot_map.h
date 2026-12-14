#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "eos/core/handle.h"

namespace eos {

// Single generational slot-map implementation shared by every render resource
// handle type. Handles are dense indices plus a nonzero generation; destroying
// a slot bumps its generation and reuses the index only for new handles.
template <class T, class Tag>
class SlotMap {
public:
	using Handle = eos::Handle<Tag>;

	SlotMap() = default;

	template <class... Args>
	Handle emplace(Args&&... args) {
		uint32_t index = UINT32_MAX;
		if (!free_.empty()) {
			index = free_.back();
			free_.pop_back();
		} else {
			index = static_cast<uint32_t>(slots_.size());
			slots_.emplace_back();
		}
		Slot& slot = slots_[index];
		if (slot.generation == 0)
			slot.generation = 1;
		slot.value.emplace(std::forward<Args>(args)...);
		slot.alive = true;
		++size_;
		return {index, slot.generation};
	}

	Handle insert(T value) { return emplace(std::move(value)); }

	[[nodiscard]] bool valid(Handle handle) const noexcept {
		if (!handle || handle.index >= slots_.size())
			return false;
		const Slot& slot = slots_[handle.index];
		return slot.alive && slot.generation == handle.generation;
	}

	// Resolves a handle to a 1-based dense index, or 0 when stale/destroyed.
	// Resource indices with a reserved 0 slot (skin, character, edge group)
	// use this so stale handles cannot alias a recycled slot.
	[[nodiscard]] uint32_t resolve(Handle handle) const noexcept { return valid(handle) ? handle.index + 1 : 0; }

	[[nodiscard]] T* get(Handle handle) noexcept {
		if (!valid(handle))
			return nullptr;
		return &*slots_[handle.index].value;
	}

	[[nodiscard]] const T* get(Handle handle) const noexcept {
		if (!valid(handle))
			return nullptr;
		return &*slots_[handle.index].value;
	}

	[[nodiscard]] T& operator[](Handle handle) noexcept { return *slots_[handle.index].value; }
	[[nodiscard]] const T& operator[](Handle handle) const noexcept { return *slots_[handle.index].value; }

	// Dense storage access for registries that pack GPU data by slot index.
	[[nodiscard]] T& at(uint32_t index) noexcept { return *slots_[index].value; }
	[[nodiscard]] const T& at(uint32_t index) const noexcept { return *slots_[index].value; }
	[[nodiscard]] std::optional<T>& raw(uint32_t index) noexcept { return slots_[index].value; }
	[[nodiscard]] const std::optional<T>& raw(uint32_t index) const noexcept { return slots_[index].value; }
	[[nodiscard]] bool occupied(uint32_t index) const noexcept { return index < slots_.size() && slots_[index].alive; }
	[[nodiscard]] uint32_t generation(uint32_t index) const noexcept {
		return index < slots_.size() ? slots_[index].generation : 0;
	}

	[[nodiscard]] bool destroy(Handle handle) noexcept {
		if (!valid(handle))
			return false;
		Slot& slot = slots_[handle.index];
		slot.alive = false;
		slot.value.reset();
		++slot.generation;
		if (slot.generation == 0)
			slot.generation = 1;
		free_.push_back(handle.index);
		--size_;
		return true;
	}

	[[nodiscard]] std::size_t size() const noexcept { return size_; }
	[[nodiscard]] bool empty() const noexcept { return size_ == 0; }

	// Slot count includes free slots; used for stable dense iteration.
	[[nodiscard]] std::size_t slotCount() const noexcept { return slots_.size(); }

	template <class Fn>
	void forEach(Fn&& fn) {
		for (uint32_t index = 0; index < slots_.size(); ++index) {
			Slot& slot = slots_[index];
			if (slot.alive)
				fn(Handle{index, slot.generation}, *slot.value);
		}
	}

	template <class Fn>
	void forEach(Fn&& fn) const {
		for (uint32_t index = 0; index < slots_.size(); ++index) {
			const Slot& slot = slots_[index];
			if (slot.alive)
				fn(Handle{index, slot.generation}, *slot.value);
		}
	}

	void clear() noexcept {
		slots_.clear();
		free_.clear();
		size_ = 0;
	}

private:
	struct Slot {
		std::optional<T> value;
		uint32_t generation = 0;
		bool alive = false;
	};

	std::vector<Slot> slots_;
	std::vector<uint32_t> free_;
	std::size_t size_ = 0;
};

} // namespace eos
