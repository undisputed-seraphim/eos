#pragma once

#include <map>
#include <memory>
#include <typeindex>

#include "eos/world/camera.h"
#include "eos/world/component.h"
#include "eos/world/entity.h"
#include "eos/world/light.h"
#include "eos/world/renderable.h"
#include "eos/world/skeleton.h"
#include "eos/world/transform.h"

namespace eos::world {

// A set of entities plus the environment. Component managers are registered
// lazily through the component hook, so world extensions (springs, humanoid,
// expressions) do not require editing Scene or the render module.
class Scene {
public:
	[[nodiscard]] Entity create() { return entities_.create(); }

	// Destroys this entity's components. Transform children are re-rooted to
	// world space rather than destroyed with it.
	void destroy(Entity entity) noexcept {
		for (auto& entry : components_)
			entry.second->remove(entity);
		entities_.destroy(entity);
	}

	void clear() noexcept {
		for (auto& entry : components_)
			entry.second->clear();
		entities_.clear();
	}

	template <class T>
	T& component() {
		static_assert(std::is_base_of_v<Component, T>, "world components derive from eos::world::Component");
		const auto key = std::type_index(typeid(T));
		const auto found = components_.find(key);
		if (found != components_.end())
			return *static_cast<T*>(found->second.get());
		auto created = std::make_unique<T>();
		T& value = *created;
		components_.emplace(key, std::move(created));
		return value;
	}

	template <class T>
	[[nodiscard]] const T& component() const {
		static_assert(std::is_base_of_v<Component, T>, "world components derive from eos::world::Component");
		const auto key = std::type_index(typeid(T));
		const auto found = components_.find(key);
		if (found != components_.end())
			return *static_cast<const T*>(found->second.get());
		static const T empty{};
		return empty;
	}

	template <class T>
	[[nodiscard]] T* findComponent() noexcept {
		const auto key = std::type_index(typeid(T));
		const auto found = components_.find(key);
		return found != components_.end() ? static_cast<T*>(found->second.get()) : nullptr;
	}

	template <class T>
	[[nodiscard]] const T* findComponent() const noexcept {
		const auto key = std::type_index(typeid(T));
		const auto found = components_.find(key);
		return found != components_.end() ? static_cast<const T*>(found->second.get()) : nullptr;
	}

	[[nodiscard]] EntityManager& entities() noexcept { return entities_; }
	[[nodiscard]] const EntityManager& entities() const noexcept { return entities_; }
	[[nodiscard]] TransformManager& transforms() noexcept { return component<TransformManager>(); }
	[[nodiscard]] const TransformManager& transforms() const noexcept { return component<TransformManager>(); }
	[[nodiscard]] RenderableManager& renderables() noexcept { return component<RenderableManager>(); }
	[[nodiscard]] const RenderableManager& renderables() const noexcept { return component<RenderableManager>(); }
	[[nodiscard]] SkeletonManager& skeletons() noexcept { return component<SkeletonManager>(); }
	[[nodiscard]] const SkeletonManager& skeletons() const noexcept { return component<SkeletonManager>(); }

	Camera camera;
	LightManager lights;

private:
	EntityManager entities_;
	std::map<std::type_index, std::unique_ptr<Component>> components_;
};

} // namespace eos::world
