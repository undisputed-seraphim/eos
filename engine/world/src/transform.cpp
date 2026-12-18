#include "eos/world/transform.h"

#include <algorithm>

namespace eos::world {

void TransformManager::setLocal(Entity entity, const eos::math::Mat4f& local) noexcept {
	std::lock_guard lock(mutex_);
	if (!entity)
		return;
	Node& node = ensure(entity);
	if (node.local.data == local.data)
		return;
	node.local = local;
	markDirty(node);
}

eos::math::Mat4f TransformManager::local(Entity entity) const noexcept {
	std::lock_guard lock(mutex_);
	const Node* node = find(entity);
	return node != nullptr ? node->local : eos::math::Mat4f::identity();
}

void TransformManager::setParent(Entity child, Entity parent) noexcept {
	std::lock_guard lock(mutex_);
	if (!child || child == parent)
		return;
	(void)ensure(child);
	if (parent)
		(void)ensure(parent);

	Node* childNode = find(child);
	if (childNode == nullptr)
		return;
	Node* parentNode = parent ? find(parent) : nullptr;
	if (parentNode != nullptr && isAncestor(child, parent))
		return;
	if (childNode->parent == parent)
		return;

	detach(*childNode, child);
	childNode->parent = parent;
	if (parentNode != nullptr)
		parentNode->children.push_back(child);
	markDirty(*childNode);
	orderDirty_ = true;
}

Entity TransformManager::parent(Entity entity) const noexcept {
	std::lock_guard lock(mutex_);
	const Node* node = find(entity);
	return node != nullptr ? node->parent : Entity{};
}

void TransformManager::remove(Entity entity) noexcept {
	std::lock_guard lock(mutex_);
	Node* node = find(entity);
	if (node == nullptr)
		return;

	// Children become roots; their cached worlds and all of their descendants
	// must be recomputed.
	for (Entity child : node->children) {
		if (Node* childNode = find(child); childNode != nullptr) {
			childNode->parent = {};
			markDirty(*childNode);
		}
	}
	node->children.clear();
	detach(*node, entity);

	if (node->dirty)
		--dirtyCount_;
	node->alive = false;
	node->generation = 0;
	node->parent = {};
	node->dirty = false;
	node->updated = false;
	--alive_;
	orderDirty_ = true;
}

void TransformManager::clear() noexcept {
	std::lock_guard lock(mutex_);
	nodes_.clear();
	order_.clear();
	alive_ = 0;
	dirtyCount_ = 0;
	lastUpdatedCount_ = 0;
	orderDirty_ = true;
}

eos::math::Mat4f TransformManager::world(Entity entity) noexcept {
	std::lock_guard lock(mutex_);
	update();
	const Node* node = find(entity);
	return node != nullptr ? node->world : eos::math::Mat4f::identity();
}

eos::math::Mat4f TransformManager::world(Entity entity) const noexcept {
	const Node* node = find(entity);
	return node != nullptr ? node->world : eos::math::Mat4f::identity();
}

uint64_t TransformManager::worldRevision(Entity entity) const noexcept {
	std::lock_guard lock(mutex_);
	const Node* node = find(entity);
	return node != nullptr ? node->revision : 0;
}

void TransformManager::update() noexcept {
	std::lock_guard lock(mutex_);
	if (dirtyCount_ == 0) {
		lastUpdatedCount_ = 0;
		return;
	}
	if (orderDirty_)
		rebuildOrder();

	lastUpdatedCount_ = 0;
	bool changed = false;
	for (uint32_t index : order_) {
		if (index >= nodes_.size())
			continue;
		Node& node = nodes_[index];
		if (!node.alive)
			continue;

		const Node* parentNode = node.parent ? find(node.parent) : nullptr;
		const bool parentAlive = parentNode != nullptr && parentNode->alive;
		const bool parentUpdated = parentAlive && parentNode->updated;
		if (!node.dirty && !parentUpdated) {
			node.updated = false;
			continue;
		}

		node.world = (parentAlive ? parentNode->world : eos::math::Mat4f::identity()) * node.local;
		if (node.dirty) {
			node.dirty = false;
			--dirtyCount_;
		}
		node.updated = true;
		++node.revision;
		++lastUpdatedCount_;
		changed = true;
	}
	if (changed)
		++revision_;
}

TransformManager::Node* TransformManager::find(Entity entity) noexcept {
	if (!entity || entity.index >= nodes_.size())
		return nullptr;
	Node& node = nodes_[entity.index];
	if (!node.alive || node.generation != entity.generation)
		return nullptr;
	return &node;
}

const TransformManager::Node* TransformManager::find(Entity entity) const noexcept {
	if (!entity || entity.index >= nodes_.size())
		return nullptr;
	const Node& node = nodes_[entity.index];
	if (!node.alive || node.generation != entity.generation)
		return nullptr;
	return &node;
}

TransformManager::Node& TransformManager::ensure(Entity entity) {
	if (entity.index >= nodes_.size())
		nodes_.resize(entity.index + 1);

	Node& node = nodes_[entity.index];
	if (node.alive && node.generation == entity.generation)
		return node;

	if (node.alive) {
		// The slot was reused without remove(): orphan the old children and
		// detach the old node before resetting it.
		for (Entity child : node.children) {
			if (Node* childNode = find(child); childNode != nullptr) {
				childNode->parent = {};
				markDirty(*childNode);
			}
		}
		detach(node, Entity{entity.index, node.generation});
		if (node.dirty)
			--dirtyCount_;
		--alive_;
	}

	node = Node{};
	node.generation = entity.generation;
	node.alive = true;
	node.dirty = false;
	++alive_;
	markDirty(node);
	orderDirty_ = true;
	return node;
}

bool TransformManager::isAncestor(Entity ancestor, Entity entity) const noexcept {
	Entity current = entity;
	std::size_t guard = 0;
	while (current && guard++ <= nodes_.size()) {
		if (current == ancestor)
			return true;
		const Node* node = find(current);
		if (node == nullptr)
			return false;
		current = node->parent;
	}
	return false;
}

void TransformManager::markDirty(Node& node) noexcept {
	if (node.dirty)
		return;
	node.dirty = true;
	++dirtyCount_;
}

void TransformManager::detach(Node& node, Entity self) noexcept {
	if (!node.parent)
		return;
	if (Node* oldParent = find(node.parent); oldParent != nullptr) {
		auto& children = oldParent->children;
		const auto it = std::find(children.begin(), children.end(), self);
		if (it != children.end())
			children.erase(it);
	}
	node.parent = {};
}

void TransformManager::rebuildOrder() {
	order_.clear();
	order_.reserve(alive_);
	if (nodes_.empty()) {
		orderDirty_ = false;
		return;
	}

	std::vector<uint8_t> visited(nodes_.size(), 0);
	std::vector<uint32_t> stack;
	stack.reserve(alive_);

	const auto pushChildren = [&](uint32_t index) {
		const auto& children = nodes_[index].children;
		for (auto it = children.rbegin(); it != children.rend(); ++it) {
			if (const Node* child = find(*it); child != nullptr) {
				const auto childIndex = static_cast<uint32_t>(child - nodes_.data());
				if (!visited[childIndex])
					stack.push_back(childIndex);
			}
		}
	};

	for (uint32_t index = 0; index < nodes_.size(); ++index) {
		if (!nodes_[index].alive || visited[index])
			continue;
		const Node* parentNode = nodes_[index].parent ? find(nodes_[index].parent) : nullptr;
		if (parentNode != nullptr && parentNode->alive)
			continue;

		stack.push_back(index);
		while (!stack.empty()) {
			const uint32_t current = stack.back();
			stack.pop_back();
			if (visited[current])
				continue;
			visited[current] = 1;
			order_.push_back(current);
			pushChildren(current);
		}
	}

	// A cycle or a dangling parented node can leave nodes unreachable from a
	// root. Keep them alive in index order; setParent rejects cycles, so this is
	// only a defensive fallback.
	for (uint32_t index = 0; index < nodes_.size(); ++index) {
		if (nodes_[index].alive && !visited[index])
			order_.push_back(index);
	}
	orderDirty_ = false;
}

} // namespace eos::world
