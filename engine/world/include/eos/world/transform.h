#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

#include "eos/core/handle.h"
#include "eos/core/math.h"
#include "eos/world/component.h"

namespace eos::world {

class Component;

// Local/world transforms with an optional parent. World matrices are resolved
// lazily in topological order. A local edit marks only that node dirty; the
// update pass then propagates recomputation to its descendants, so a parent
// move invalidates its subtree without walking it at edit time and an
// unrelated branch keeps its cached world matrix.
class TransformManager : public Component {
public:
	void setLocal(Entity entity, const eos::math::Mat4f& local) noexcept;
	[[nodiscard]] eos::math::Mat4f local(Entity entity) const noexcept;
	void setParent(Entity child, Entity parent) noexcept;
	[[nodiscard]] Entity parent(Entity entity) const noexcept;
	void remove(Entity entity) noexcept override;
	void clear() noexcept override;
	[[nodiscard]] eos::math::Mat4f world(Entity entity) noexcept;
	// Cached world matrix without triggering an update; for const readers.
	[[nodiscard]] eos::math::Mat4f world(Entity entity) const noexcept;
	void update() noexcept;
	[[nodiscard]] std::size_t size() const noexcept { return alive_; }

	// Diagnostics for dirty-update tests and profiling.
	[[nodiscard]] std::size_t dirtyCount() const noexcept { return dirtyCount_; }
	[[nodiscard]] std::size_t lastUpdatedCount() const noexcept { return lastUpdatedCount_; }
	// Bumps once whenever update() recomputes at least one world matrix. Bone
	// palettes use this to skip rebuilding when no joint moved.
	[[nodiscard]] uint64_t revision() const noexcept { return revision_; }
	[[nodiscard]] uint64_t worldRevision(Entity entity) const noexcept;

private:
	struct Node {
		uint32_t generation = 0;
		eos::math::Mat4f local = eos::math::Mat4f::identity();
		eos::math::Mat4f world = eos::math::Mat4f::identity();
		Entity parent{};
		std::vector<Entity> children;
		bool alive = false;
		bool dirty = true;
		bool updated = false;
		uint64_t revision = 0;
	};

	[[nodiscard]] Node* find(Entity entity) noexcept;
	[[nodiscard]] const Node* find(Entity entity) const noexcept;
	[[nodiscard]] Node& ensure(Entity entity);
	[[nodiscard]] bool isAncestor(Entity ancestor, Entity entity) const noexcept;
	void markDirty(Node& node) noexcept;
	void detach(Node& node, Entity self) noexcept;
	void rebuildOrder();

	mutable std::recursive_mutex mutex_;
	std::vector<Node> nodes_;
	std::vector<uint32_t> order_;
	std::size_t alive_ = 0;
	std::size_t dirtyCount_ = 0;
	std::size_t lastUpdatedCount_ = 0;
	uint64_t revision_ = 0;
	bool orderDirty_ = true;
};

} // namespace eos::world
