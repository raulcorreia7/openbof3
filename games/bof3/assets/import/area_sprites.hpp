#pragma once

#include <bof3/assets/formats/actors.hpp>
#include <bof3/assets/formats/script.hpp>
#include <bof3/assets/formats/texture.hpp>

#include "catalog.hpp"

namespace bof3::assets::import {

inline constexpr usize kMaxScriptedActors = 8;

std::array<Opt<u16>, kMaxScriptedActors> ScriptedActors(const bof3::assets::formats::EmiArchive& archive,
                                                        ByteSpan executable, usize index);
void LoadBattleParty(const CatalogSource& disc, GameContent& content);
void LoadEnemyArt(const CatalogSource& disc, GameContent& content, std::vector<Enemy>* out_catalog = nullptr);

struct SpriteLayer {
    u16 actor;
    usize slot;
    i16 x;
    i16 y;
};

class AreaSprites {
public:
    explicit AreaSprites(const bof3::assets::formats::EmiArchive& archive);
    [[nodiscard]] BattleClip Animation(u16 actor_id, usize slot) const;
    [[nodiscard]] BattleClip LayeredAnimation(Span<const SpriteLayer> layers) const;
    [[nodiscard]] bool Available(u16 actor_id, usize slot) const;
    [[nodiscard]] sim::RenderImage Render(u16 actor_id, usize slot = 0, bool mirror = false, usize frame = 0) const;

private:
    template <class Draw> auto FromArea(u16 actor_id, usize slot, const Draw& draw) const;
    bof3::assets::formats::ActorTable m_table;
    bof3::assets::formats::ScriptTable m_scripts;
    bof3::assets::formats::TextureData m_texture;
    bof3::assets::formats::PaletteData m_colors;
};

} // namespace bof3::assets::import
