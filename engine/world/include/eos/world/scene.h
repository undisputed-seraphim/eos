#pragma once

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <type_traits>
#include <typeindex>

#include "eos/world/camera.h"
#include "eos/world/component.h"
#include "eos/world/entity.h"
#include "eos/world/light.h"
#include "eos/world/renderable.h"
#include "eos/world/skeleton.h"
#include "eos/world/transform.h"

namespace eos::world {

// A set of entities plus the environment. The built-in transform, renderable
// and skeleton managers are direct members on every hot path; extension
// components stay in a lazy type-indexed registry.
class Scene {
public:
	// Scenes are pinned: instances hold a pointer to the scene they were
	// instantiated into, so moving a scene must not silently dangle it.
	Scene() = default;
	~Scene() = default;
	Scene(const Scene&) = delete;
	Scene& operator=(const Scene&) = delete;
	Scene(Scene&&) = delete;
	Scene& operator=(Scene&&) = delete;

	// Monotonic identity so caches keyed on a scene cannot alias a destroyed
	// scene whose storage address was reused.
	[[nodiscard]] uint64_t id() const noexcept { return id_; }

	[[nodiscard]] Entity create() { return entities_.create(); }

	// Destroys this entity's components. Transform children are re-rooted to
	// world space rather than destroyed with it.
	void destroy(Entity entity) noexcept {
		transforms_.remove(entity);
		renderables_.remove(entity);
		skeletons_.remove(entity);
		for (auto& entry : components_)
			entry.second->remove(entity);
		entities_.destroy(entity);
	}

	void clear() noexcept {
		transforms_.clear();
		renderables_.clear();
		skeletons_.clear();
		for (auto& entry : components_)
			entry.second->clear();
		components_.clear();
		entities_.clear();
	}

	template <class T>
	T& component() {
		static_assert(std::is_base_of_v<Component, T>, "world components derive from eos::world::Component");
		if constexpr (std::is_same_v<T, TransformManager>)
			return transforms_;
		else if constexpr (std::is_same_v<T, RenderableManager>)
			return renderables_;
		else if constexpr (std::is_same_v<T, SkeletonManager>)
			return skeletons_;
		else {
			const auto key = std::type_index(typeid(T));
			const auto found = components_.find(key);
			if (found != components_.end())
				return *static_cast<T*>(found->second.get());
			auto created = std::make_unique<T>();
			T& value = *created;
			components_.emplace(key, std::move(created));
			return value;
		}
	}

	template <class T>
	[[nodiscard]] const T& component() const {
		static_assert(std::is_base_of_v<Component, T>, "world components derive from eos::world::Component");
		if constexpr (std::is_same_v<T, TransformManager>)
			return transforms_;
		else if constexpr (std::is_same_v<T, RenderableManager>)
			return renderables_;
		else if constexpr (std::is_same_v<T, SkeletonManager>)
			return skeletons_;
		else {
			const auto key = std::type_index(typeid(T));
			const auto found = components_.find(key);
			if (found != components_.end())
				return *static_cast<const T*>(found->second.get());
			static const T empty{};
			return empty;
		}
	}

	template <class T>
	[[nodiscard]] T* findComponent() noexcept {
		static_assert(std::is_base_of_v<Component, T>, "world components derive from eos::world::Component");
		if constexpr (std::is_same_v<T, TransformManager>)
			return &transforms_;
		else if constexpr (std::is_same_v<T, RenderableManager>)
			return &renderables_;
		else if constexpr (std::is_same_v<T, SkeletonManager>)
			return &skeletons_;
		else {
			const auto key = std::type_index(typeid(T));
			const auto found = components_.find(key);
			return found != components_.end() ? static_cast<T*>(found->second.get()) : nullptr;
		}
	}

	template <class T>
	[[nodiscard]] const T* findComponent() const noexcept {
		static_assert(std::is_base_of_v<Component, T>, "world components derive from eos::world::Component");
		if constexpr (std::is_same_v<T, TransformManager>)
			return &transforms_;
		else if constexpr (std::is_same_v<T, RenderableManager>)
			return &renderables_;
		else if constexpr (std::is_same_v<T, SkeletonManager>)
			return &skeletons_;
		else {
			const auto key = std::type_index(typeid(T));
			const auto found = components_.find(key);
			return found != components_.end() ? static_cast<const T*>(found->second.get()) : nullptr;
		}
	}

	[[nodiscard]] EntityManager& entities() noexcept { return entities_; }
	[[nodiscard]] const EntityManager& entities() const noexcept { return entities_; }
	[[nodiscard]] TransformManager& transforms() noexcept { return transforms_; }
	[[nodiscard]] const TransformManager& transforms() const noexcept { return transforms_; }
	[[nodiscard]] RenderableManager& renderables() noexcept { return renderables_; }
	[[nodiscard]] const RenderableManager& renderables() const noexcept { return renderables_; }
	[[nodiscard]] SkeletonManager& skeletons() noexcept { return skeletons_; }
	[[nodiscard]] const SkeletonManager& skeletons() const noexcept { return skeletons_; }

	Camera camera;
	LightManager lights;

private:
	[[nodiscard]] static uint64_t allocateId() noexcept {
		static std::atomic<uint64_t> next{1};
		return next.fetch_add(1, std::memory_order_relaxed);
	}

	uint64_t id_ = allocateId();
	EntityManager entities_;
	TransformManager transforms_;
	RenderableManager renderables_;
	SkeletonManager skeletons_;
	std::map<std::type_index, std::unique_ptr<Component>> components_;
};

} // namespace eos::world
