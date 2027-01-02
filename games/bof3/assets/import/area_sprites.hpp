#pragma once

#include <bof3/assets/formats/actors.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/script.hpp>
#include <bof3/assets/formats/texture.hpp>
#include <bof3/assets/schema/content.hpp>
#include <engine/core/memory/lru_cache.hpp>

#include <memory>
#include <vector>

namespace bof3::assets::import {

struct SpriteLayer {
    u16 actor;
    usize slot;
    i16 x;
    i16 y;
};

struct FieldSpriteClip {
    u32 actor_id;
    usize slot;
    Str source;
    i32 origin_x;
    i32 origin_y;
    u64 revision;
    std::shared_ptr<const std::vector<byte>> pixels;
    BattleClip animation;
};

struct ScrollRamp {
    u8 mode;
    u8 facing;
    u8 steps;
    i16 height;
};

[[nodiscard]] Opt<ScrollRamp> CameraScrollRamp(::core::ByteSpan emi, ::core::ByteSpan executable, u16 area, u8 index);

// The returned route borrows the mounted area overlay.
[[nodiscard]] ::core::ByteSpan SoloPartyRoute(::core::ByteSpan emi, ::core::ByteSpan executable, u16 area, u8 scene,
                                              u32 leader);

class FieldPartySprites {
public:
    [[nodiscard]] bool Attach(StrView path, ::core::ByteSpan bytes);
    [[nodiscard]] const FieldSpriteClip* Find(u32 id, u16 slot) const;
    [[nodiscard]] static StrView BattleArchive(u32 id) noexcept;
    [[nodiscard]] bool AttachBattleReady(u32 id, ::core::ByteSpan bytes);
    [[nodiscard]] const FieldSpriteClip* BattleReady(u32 id) const noexcept {
        return id < m_ready.size() ? m_ready[id].get() : nullptr;
    }

private:
    struct Member;
    std::vector<std::shared_ptr<const Member>> m_members{};
    std::vector<std::shared_ptr<const FieldSpriteClip>> m_ready{};
};

class AreaSprites {
public:
    explicit AreaSprites(const bof3::assets::formats::EmiArchive& archive);
    [[nodiscard]] static std::shared_ptr<const AreaSprites> TryLoad(const formats::EmiArchive& archive);
    // Borrowed until the next lookup. Projected frames retain their own reference to the pixels.
    [[nodiscard]] const FieldSpriteClip* FieldClip(StrView path, u16 actor_id, u16 slot) const;
    static constexpr u16 kGuardianActor = 464u;
    [[nodiscard]] const FieldSpriteClip* BattleSprite(StrView path, u16 actor_id, u16 slot) const;
    [[nodiscard]] BattleClip Animation(u16 actor_id, usize slot) const;
    [[nodiscard]] BattleClip LayeredAnimation(Span<const SpriteLayer> layers) const;
    [[nodiscard]] bool Available(u16 actor_id, usize slot) const;
    [[nodiscard]] sim::RenderImage Render(u16 actor_id, usize slot = 0, bool mirror = false, usize frame = 0) const;

private:
    [[nodiscard]] const FieldSpriteClip* LoadPose(StrView path, u16 actor_id, u16 slot, bool complete) const;
    template <class Draw> auto FromArea(u16 actor_id, usize slot, const Draw& draw) const;
    bof3::assets::formats::ActorTable m_table;
    bof3::assets::formats::ScriptTable m_scripts;
    bof3::assets::formats::TextureData m_texture;
    bof3::assets::formats::PaletteData m_colors;
    mutable Opt<::core::BoundedLRUCache<u64, Opt<FieldSpriteClip>>> m_field_clips{};
};

} // namespace bof3::assets::import
