#pragma once

#include <bof3/assets/schema/types.hpp>

namespace bof3::domain::battle::command_grid_icon {

inline constexpr u8 kSlotNone = 0xFFu;
inline constexpr u8 kDefaultSheetPage = 0x1Eu;
inline constexpr u8 kDefaultSheetRow = 0u;
inline constexpr u8 kDefaultActiveFlags = 0x80u;
inline constexpr u8 kDefaultClutSelect = 0x1Bu;
inline constexpr u8 kDefaultDrawLayer = 1u;
inline constexpr u8 kDefaultPalette8Bit = 1u;
inline constexpr i32 kDefaultScriptSection = 2;
inline constexpr u8 kDefaultScriptRecord = 0xFFu;

struct IconState {
    u8 header_mode{};
    u8 arg_count{};
    u8 timer{};
    u8 active_flags{};
    u8 sheet_page{};
    u8 sheet_row{};
    u8 clut_select{};
    u8 palette_8bit{};
    u8 draw_layer{};
    u8 mirror{};
    u8 rotation{};
    i32 script_section{};
    i32 pos_z{};
    u8 script_record{};
};

struct Host {
    void* user{};
    IconState (*read_self)(void* user){};
    void (*write_self)(void* user, const IconState& state){};
    i16 (*panel_row_base)(void* user){};
    void (*set_panel_saved_row)(void* user, i16 row){};
    u8 (*combo_entry)(void* user, i32 row_index, u8 col_index){};
    void (*select_script)(void* user, u8 slot){};
};

inline void StartIcon(Host& h) noexcept {
    IconState s = h.read_self(h.user);
    s.draw_layer = kDefaultDrawLayer;
    s.sheet_page = kDefaultSheetPage;
    s.sheet_row = kDefaultSheetRow;
    s.active_flags = kDefaultActiveFlags;
    s.clut_select = kDefaultClutSelect;
    s.palette_8bit = kDefaultPalette8Bit;
    s.rotation = 0u;
    s.script_section = kDefaultScriptSection;
    s.mirror = 0u;
    s.script_record = kDefaultScriptRecord;
    s.pos_z = 0;

    const i16 row_base = h.panel_row_base(h.user);
    const u8 slot = h.combo_entry(h.user, static_cast<i32>(row_base) + static_cast<i32>(s.arg_count), s.timer);
    if (slot != kSlotNone) {
        h.select_script(h.user, slot);
    }
    h.set_panel_saved_row(h.user, row_base);
    s.header_mode = static_cast<u8>(s.header_mode + 1u);
    h.write_self(h.user, s);
}

} // namespace bof3::domain::battle::command_grid_icon
