#pragma once

#include <content/retail/actors.hpp>
#include <content/retail/script.hpp>
#include <content/retail/texture.hpp>

#include "catalog.hpp"

namespace bof3::legacy {

std::array<Opt<u16>, 8> scripted_actors(const content::retail::EmiArchive& archive, ByteSpan executable, usize index);
void load_battle_party(const CatalogSource& disc, GameContent& content);
void load_enemy_art(const CatalogSource& disc, GameContent& content);

struct SpriteLayer {
    u16 actor;
    usize slot;
    i16 x;
    i16 y;
};

class AreaSprites {
public:
    explicit AreaSprites(const content::retail::EmiArchive& archive);
    [[nodiscard]] BattleClip animation(u16 actor_id, usize slot) const;
    [[nodiscard]] BattleClip layered_animation(Span<const SpriteLayer> layers) const;
    [[nodiscard]] bool available(u16 actor_id, usize slot) const;
    [[nodiscard]] engine::sim::RenderImage render(u16 actor_id, usize slot = 0, bool mirror = false,
                                                  usize frame = 0) const;

private:
    template <class Draw> auto from_area(u16 actor_id, usize slot, const Draw& draw) const;
    content::retail::ActorTable table;
    content::retail::ScriptTable scripts;
    content::retail::TextureData texture;
    content::retail::PaletteData colors;
};

} // namespace bof3::legacy
