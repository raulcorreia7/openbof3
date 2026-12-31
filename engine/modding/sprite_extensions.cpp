#include <engine/modding/sprite_extensions.hpp>

// SpriteExtensionRegistry and ParseSpriteExtensionsJson are header-inlined in sprite_extensions.hpp
// so both engine::modding and engine::client can resolve sprite composition layers without
// introducing a circular or duplicate library link dependency.
