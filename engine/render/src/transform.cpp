#include "eos/render/transform.h"

namespace eos::render {
namespace {

constexpr uint32_t kMaxParentDepth = 64;

} // namespace

void TransformManager::setLocal(Entity entity, const eos::math::Mat4f& local) noexcept {
	if (!entity)
		return;
	Node& node = ensure(entity);
	node.local = local;
	++revision_;
}

eos::math::Mat4f TransformManager::local(Entity entity) const noexcept {
	const Node* node = find(entity);
	return node != nullptr ? node->local : eos::math::Mat4f::identity();
}

void TransformManager::setParent(Entity child, Entity parent) noexcept {
	if (!child || child == parent)
		return;
	Node& node = ensure(child);
	node.parent = parent;
	++revision_;
}

Entity TransformManager::parent(Entity entity) const noexcept {
	const Node* node = find(entity);
	return node != nullptr ? node->parent : Entity{};
}

void TransformManager::remove(Entity entity) noexcept {
	Node* node = find(entity);
	if (node == nullptr)
		return;
	node->alive = false;
	node->generation = 0;
	node->parent = {};
	++revision_;
	--alive_;
}

void TransformManager::clear() noexcept {
	nodes_.clear();
	alive_ = 0;
	++revision_;
}

eos::math::Mat4f TransformManager::world(Entity entity) noexcept {
	Node* node = find(entity);
	return node != nullptr ? resolve(*node, 0) : eos::math::Mat4f::identity();
}

void TransformManager::update() noexcept {
	for (Node& node : nodes_) {
		if (node.alive)
			(void)resolve(node, 0);
	}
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
	if (!node.alive || node.generation != entity.generation) {
		node = Node{};
		node.generation = entity.generation;
		node.alive = true;
		++alive_;
	}
	return node;
}

const eos::math::Mat4f& TransformManager::resolve(Node& node, uint32_t depth) noexcept {
	if (node.worldRevision == revision_)
		return node.world;

	eos::math::Mat4f parentWorld = eos::math::Mat4f::identity();
	if (node.parent && depth < kMaxParentDepth) {
		if (Node* parentNode = find(node.parent))
			parentWorld = resolve(*parentNode, depth + 1);
	}

	node.world = parentWorld * node.local;
	node.worldRevision = revision_;
	return node.world;
}

} // namespace eos::render
