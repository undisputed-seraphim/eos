#pragma once

#include "eos/core/handle.h"

namespace eos::world {

// Render-resource handles are world-facing component references. The concrete
// storages live in the renderer registries and use core::SlotMap with the same
// tag types.
struct MeshTag {};
struct MaterialTag {};
struct TextureTag {};
struct SkinTag {};
struct CharacterTag {};
struct EdgeGroupTag {};

using MeshHandle = eos::Handle<MeshTag>;
using MaterialHandle = eos::Handle<MaterialTag>;
using TextureHandle = eos::Handle<TextureTag>;
using SkinHandle = eos::Handle<SkinTag>;
using CharacterHandle = eos::Handle<CharacterTag>;
using EdgeGroupHandle = eos::Handle<EdgeGroupTag>;

} // namespace eos::world
