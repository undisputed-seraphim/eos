#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "eos/core/handle.h"
#include "eos/core/math.h"

namespace eos::render {

// Local/world transforms with an optional parent. World matrices are resolved
// lazily; any local or parent change bumps a revision, which invalidates all
// cached worlds. Children are not explicitly marked dirty, so this stays
// correct for arbitrary hierarchies without walking subtrees on every edit.
class TransformManager {
public:
	void setLocal(Entity entity, const eos::math::Mat4f& local) noexcept;
	[[nodiscard]] eos::math::Mat4f local(Entity entity) const noexcept;
	void setParent(Entity child, Entity parent) noexcept;
	[[nodiscard]] Entity parent(Entity entity) const noexcept;
	void remove(Entity entity) noexcept;
	void clear() noexcept;
	[[nodiscard]] eos::math::Mat4f world(Entity entity) noexcept;
	void update() noexcept;
	[[nodiscard]] std::size_t size() const noexcept { return alive_; }

private:
	struct Node {
		uint32_t generation = 0;
		eos::math::Mat4f local = eos::math::Mat4f::identity();
		eos::math::Mat4f world = eos::math::Mat4f::identity();
		Entity parent{};
		uint64_t worldRevision = 0;
		bool alive = false;
	};

	[[nodiscard]] Node* find(Entity entity) noexcept;
	[[nodiscard]] const Node* find(Entity entity) const noexcept;
	[[nodiscard]] Node& ensure(Entity entity);
	[[nodiscard]] const eos::math::Mat4f& resolve(Node& node, uint32_t depth) noexcept;

	std::vector<Node> nodes_;
	std::size_t alive_ = 0;
	uint64_t revision_ = 1;
};

} // namespace eos::render
