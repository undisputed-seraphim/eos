#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace eos {

// Generational handle. A default-constructed handle is invalid because the
// generation starts at 1 for every live slot.
template <class Tag>
struct Handle {
	uint32_t index = 0;
	uint32_t generation = 0;

	[[nodiscard]] constexpr explicit operator bool() const noexcept { return generation != 0; }
	[[nodiscard]] friend constexpr bool operator==(const Handle&, const Handle&) noexcept = default;
};

struct EntityTag {};
using Entity = Handle<EntityTag>;

template <class Tag, class T>
class HandlePool {
public:
	HandlePool() = default;

	template <class... Args>
	Handle<Tag> create(Args&&... args) {
		uint32_t index;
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
		slot.alive = true;
		slot.value.emplace(std::forward<Args>(args)...);
		++alive_;
		return {index, slot.generation};
	}

	void destroy(Handle<Tag> handle) {
		if (!valid(handle))
			return;
		Slot& slot = slots_[handle.index];
		slot.alive = false;
		slot.value.reset();
		++slot.generation;
		if (slot.generation == 0)
			slot.generation = 1;
		free_.push_back(handle.index);
		--alive_;
	}

	[[nodiscard]] bool valid(Handle<Tag> handle) const noexcept {
		if (!handle || handle.index >= slots_.size())
			return false;
		const Slot& slot = slots_[handle.index];
		return slot.alive && slot.generation == handle.generation;
	}

	[[nodiscard]] T* get(Handle<Tag> handle) noexcept { return valid(handle) ? &*slots_[handle.index].value : nullptr; }

	[[nodiscard]] const T* get(Handle<Tag> handle) const noexcept {
		return valid(handle) ? &*slots_[handle.index].value : nullptr;
	}

	[[nodiscard]] T& operator[](Handle<Tag> handle) noexcept { return *slots_[handle.index].value; }
	[[nodiscard]] const T& operator[](Handle<Tag> handle) const noexcept { return *slots_[handle.index].value; }

	[[nodiscard]] size_t size() const noexcept { return alive_; }
	[[nodiscard]] bool empty() const noexcept { return alive_ == 0; }

	template <class Fn>
	void forEach(Fn&& fn) {
		for (uint32_t index = 0; index < slots_.size(); ++index) {
			Slot& slot = slots_[index];
			if (slot.alive)
				fn(Handle<Tag>{index, slot.generation}, *slot.value);
		}
	}

	void clear() {
		slots_.clear();
		free_.clear();
		alive_ = 0;
	}

private:
	struct Slot {
		std::optional<T> value;
		uint32_t generation = 0;
		bool alive = false;
	};

	std::vector<Slot> slots_;
	std::vector<uint32_t> free_;
	size_t alive_ = 0;
};

} // namespace eos
