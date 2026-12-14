#pragma once

#include "eos/world/entity.h"

namespace eos::world {

// Minimal component interface used by Scene. New world components derive from
// this and are registered lazily through Scene::component<T>(), so adding
// springs/humanoid/expressions does not edit Scene or the render module.
class Component {
public:
	virtual ~Component() = default;
	virtual void remove(Entity entity) noexcept = 0;
	virtual void clear() noexcept = 0;
};

} // namespace eos::world
