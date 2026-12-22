#pragma once

#include <bof3/domain/world/field_layout.hpp>

#include <cstring>

namespace bof3::domain::world {

using PaletteLoadFn = void (*)(u8*, i32);

inline constexpr usize kActorSpriteSectionOffset = 0x50u;

inline constexpr usize kPartyMemberFlagsOffset = 0x00u;
inline constexpr usize kPartyMemberChrOffset = 0x84u;
inline constexpr usize kPartyMemberCharIndexOffset = 0x14Cu;
inline constexpr usize kCharacterStride = 0xA4u;
inline constexpr usize kCharacterStatusOffset = 0x0Cu;
inline constexpr usize kSaveCharactersOffset = 0x90u;
inline constexpr usize kSavePartyOrderOffset = 0x682u;
inline constexpr usize kPaletteStageEntryStride = 0x40u;

inline constexpr u8 kPaletteTypeCells2 = 2u;
inline constexpr u8 kPartyMemberOccupied = 1u;
inline constexpr u8 kStatusPoisoned = 0x80u;
inline constexpr u8 kGameRequestShop = 6u;

struct PartySpritesContext {
    u8* game = nullptr;
    u8* save_data = nullptr;
    const u8* emi_loaded_char = nullptr;
    const u8* party_archive_members = nullptr;
    const u8* char_footprint_flags = nullptr;
    const u8* char_slot = nullptr;
    const u8* area_draw_mode = nullptr;
    const u8* sys_threads = nullptr;
    u32 char_sprites_base_addr = 0u;
    u32 palette_stage_addr = 0u;
    PtrFn set_self = nullptr;
    PtrFn free_fade_target = nullptr;
    PaletteLoadFn palette_load = nullptr;
    VoidFn battlers_reset = nullptr;
    VoidFn set_field_flags_by_status = nullptr;
    AllocFadeFn alloc_fade = nullptr;
    HostPtrFn host_ptr = nullptr;
};

inline void reload_member_palette(u8* member, usize slot, const PartySpritesContext& ctx) {
    ctx.free_fade_target(member);
    auto* stage = static_cast<u8*>(ctx.host_ptr(ctx.palette_stage_addr));
    ctx.palette_load(stage + slot * kPaletteStageEntryStride, 0);
}

inline void load_party_member_sprite(u8* self, i32 character_id, i32 party_slot, const PartySpritesContext& ctx) {
    const auto key = static_cast<u8>(character_id & 0xFF);
    const u8* entry = ctx.party_archive_members + static_cast<usize>(*ctx.emi_loaded_char & 0x7Fu) * 3u;
    u8 index = 0u;
    while (index < 3u && entry[index] != key) {
        ++index;
    }
    auto* sprites_base = static_cast<u8*>(ctx.host_ptr(ctx.char_sprites_base_addr));
    const auto section_off = read_at<u32>(sprites_base, static_cast<usize>(index) * 4u);
    write_at<u16>(self, kActorScriptSectionOffset, index);
    write_at<u8>(self, kActorActiveFlagsOffset, 1u);
    write_at<u8*>(self, kActorSpriteSectionOffset, sprites_base + section_off);
    const auto slot = static_cast<u8>(party_slot & 0xFF);
    write_at<u8>(self, kActorClutSelectOffset, static_cast<u8>(slot + 0x78u));
    write_at<u8>(self, kActorPalette8BitOffset, kPaletteTypeCells2);
    write_at<u8>(self, kActorSheetPageOffset, 5u);
    write_at<u8>(self, kActorSheetRowOffset, static_cast<u8>(slot * 0x50u));
    const u8 footprint = ctx.char_footprint_flags[key];
    write_at<u8>(self, kActorRotationOffset, footprint);
    write_at<u8>(self, kActorDrawLayerOffset, *ctx.area_draw_mode);
    write_at<u32>(self, kActorVoiceFlagsRawOffset, footprint != 0u ? 1u : 0u);
    write_at<u32>(self, kActorTintFlagsOffset, 0u);
    reload_member_palette(self, slot, ctx);
}

inline void build_party_battlers(u32 order, const PartySpritesContext& ctx) {
    if (ctx.sys_threads[kThread0RequestOffset] != kGameRequestShop) {
        ctx.battlers_reset();
    }
    const auto party_size = read_at<u8>(ctx.game, kGamePartySizeOffset);
    const u8* order_row = ctx.save_data + kSavePartyOrderOffset + static_cast<usize>(order & 0xFFu) * 3u;
    for (u8 i = 0u; i < party_size; ++i) {
        u8* battler = ctx.game + static_cast<usize>(i) * kPartyMemberStride;
        write_at<u8*>(ctx.game, kGameCurrentOffset, battler);
        ctx.set_self(battler);
        write_at<u8>(battler, kPartyMemberFlagsOffset, kPartyMemberOccupied);
        write_at<u8>(battler, kActorVarsOffset + 2u, i);
        const u8 char_id = order_row[i];
        load_party_member_sprite(battler, char_id, i, ctx);
        write_at<u8>(battler, kActorScaleFlagOffset, 0u);
        write_at<i32>(battler, kActorScaleXOffset, 65536);
        write_at<i32>(battler, kActorScaleYOffset, 65536);
        const u8 slot = ctx.char_slot[char_id];
        write_at<u8>(battler, kPartyMemberCharIndexOffset, slot);
        std::memcpy(battler + kPartyMemberChrOffset,
                    ctx.save_data + kSaveCharactersOffset + static_cast<usize>(slot) * kCharacterStride,
                    kCharacterStride);
        write_at<u8>(battler, kPartyMemberStatusFieldFlagsOffset,
                     static_cast<u8>(read_at<u8>(battler, kPartyMemberStatusFieldFlagsOffset) & 0xFEu));
        if ((order & 0xFFu) != 0u) {
            const auto status =
                read_at<u16>(ctx.save_data, kSaveCharactersOffset + static_cast<usize>(slot) * kCharacterStride +
                                                kCharacterStatusOffset);
            if ((status & kStatusPoisoned) != 0u) {
                (void)ctx.alloc_fade(battler, -4, -8, 0, 0);
            }
        } else {
            ctx.set_field_flags_by_status();
        }
    }
}

inline void load_party_palettes(const PartySpritesContext& ctx) {
    const auto party_size = read_at<u8>(ctx.game, kGamePartySizeOffset);
    for (u8 i = 0u; i < party_size; ++i) {
        u8* work = ctx.game + static_cast<usize>(i) * kPartyMemberStride;
        ctx.set_self(work);
        reload_member_palette(work, i, ctx);
    }
}

} // namespace bof3::domain::world
