#pragma once

#include <bof3/domain/state/record_io.hpp>
#include <bof3/types.hpp>

#include <cstring>

namespace bof3::gfx_ui_ops {

// Verified LP64 PSX primitive sizes and field offsets (P_TAG = 8-byte ptr + len/code).
inline constexpr usize kPrimTagCodeOffset = 0x0Bu;
inline constexpr usize kPrimRgbOffset = 0x08u;
inline constexpr usize kPrimSizeRect = 0x08u;
inline constexpr usize kPrimSizeDrMode = 0x10u;
inline constexpr usize kPrimSizeTile = 0x14u;
inline constexpr usize kPrimSizeLineF2 = 0x14u;
inline constexpr usize kPrimSizeLineF4 = 0x20u;
inline constexpr usize kPrimSizeSprt = 0x18u;
inline constexpr usize kPrimSizeSprt8 = 0x14u;
inline constexpr usize kPrimSizePolyF4 = 0x1Cu;
inline constexpr usize kPrimSizePolyFt4 = 0x2Cu;
inline constexpr usize kPrimSizePolyGt4 = 0x38u;

inline constexpr u32 kPrimArenaBase = 0x80028FCCu;
inline constexpr u32 kPrimBufferStride = 0x9000u;
inline constexpr u32 kGfxLayerTop = 0u;
inline constexpr u32 kGfxLayerUi = 1u;

inline constexpr u16 kTpageDepth4Bit = 0u;
inline constexpr u16 kTpageAbrHalf = 0u;
inline constexpr u16 kTpageAbrAdd = 1u;
inline constexpr u16 kFontTpageX = 960u;
inline constexpr u16 kFontTpageY = 0u;
inline constexpr u16 kAreaTpageX = 320u;
inline constexpr u16 kStagePaletteY = 480u;
inline constexpr i16 kUiTexwinY = 240;

// MessageWindowBlock offsets relative to g_UIMessagePhase (MessageState + 0x28).
inline constexpr usize kMsgBlockRowOffsetIndex = 0x00u;
inline constexpr usize kMsgBlockTextX = 0x04u;
inline constexpr usize kMsgBlockTextY = 0x06u;
inline constexpr usize kMsgBlockCueCounter = 0x10u;

template <typename T> [[nodiscard]] inline T read_at(const u8* base, usize offset) noexcept {
    return bof3::domain::state::read_at<T>(base, offset);
}

template <typename T> inline void write_at(u8* base, usize offset, T value) noexcept {
    bof3::domain::state::write_at<T>(base, offset, value);
}

[[nodiscard]] constexpr u16 make_tpage(u16 tp, u16 abr, u16 x, u16 y) noexcept {
    return static_cast<u16>(((tp & 3u) << 7) | ((abr & 3u) << 5) | ((y & 0x100u) >> 4) | ((x & 0x3FFu) >> 6) |
                            ((y & 0x200u) << 2));
}

[[nodiscard]] constexpr u16 make_clut(u16 x, u16 y) noexcept {
    return static_cast<u16>((static_cast<u32>(y) << 6) | ((static_cast<u32>(x) >> 4) & 0x3Fu));
}

inline void set_semi_trans(u8* prim, bool enable) noexcept {
    auto code = read_at<u8>(prim, kPrimTagCodeOffset);
    code = enable ? static_cast<u8>(code | 0x02u) : static_cast<u8>(code & ~0x02u);
    write_at<u8>(prim, kPrimTagCodeOffset, code);
}

inline void set_rgb(u8* prim, usize offset, u8 r, u8 g, u8 b) noexcept {
    prim[offset] = r;
    prim[offset + 1u] = g;
    prim[offset + 2u] = b;
}

inline void set_xy(u8* prim, usize offset, i16 x, i16 y) noexcept {
    write_at<i16>(prim, offset, x);
    write_at<i16>(prim, offset + 2u, y);
}

struct Rect16 {
    i16 x{};
    i16 y{};
    i16 w{};
    i16 h{};
};

struct PrimOps {
    u8** cursor = nullptr;
    u8* arena_end = nullptr;
    u8** ot_heads = nullptr;
    void (*cat_prim)(void* ot, void* prim) = nullptr;
    void (*add_draw_mode)(i32 tpage) = nullptr;
    void (*add_layer_draw_mode)(u32 layer, i32 tpage) = nullptr;
    void (*set_line_f2)(void* prim) = nullptr;
    void (*set_line_f4)(void* prim) = nullptr;
    void (*set_poly_f4)(void* prim) = nullptr;
    void (*set_poly_ft4)(void* prim) = nullptr;
    void (*set_poly_gt4)(void* prim) = nullptr;
    void (*set_sprt)(void* prim) = nullptr;
    void (*set_tile)(void* prim) = nullptr;
    void (*set_draw_mode)(void* prim, i32 dfe, i32 dtd, i32 tpage, const Rect16* tw) = nullptr;
    void (*clear_image)(const Rect16* rect, u8 r, u8 g, u8 b) = nullptr;
    void (*load_image)(const Rect16* rect, u32* data) = nullptr;
};

inline void add_prim(const PrimOps& ops, u32 ot_index, usize prim_size) {
    u8* const prim = *ops.cursor;
    const auto size = static_cast<u8>(prim_size);
    if (prim + size < ops.arena_end) {
        const u32 idx = ot_index & 0xFFu;
        ops.cat_prim(ops.ot_heads[idx], prim);
        ops.ot_heads[idx] = prim;
        *ops.cursor = prim + size;
    }
}

inline void clear_rect(const PrimOps& ops, i16 x, i16 y, i16 width, i16 height) {
    const Rect16 rect{x, y, width, height};
    ops.clear_image(&rect, 0u, 0u, 0u);
}

inline void draw_line(const PrimOps& ops, i16 x0, i16 y0, i16 x1, i16 y1, u8 r, u8 g, u8 b, i32 blend) {
    const auto tpage = static_cast<i32>(make_tpage(kTpageDepth4Bit, static_cast<u16>(blend), 896u, 256u));
    ops.add_draw_mode(tpage);
    u8* const line = *ops.cursor;
    ops.set_line_f2(line);
    set_xy(line, 0x0Cu, x0, y0);
    set_xy(line, 0x10u, x1, y1);
    set_rgb(line, kPrimRgbOffset, r, g, b);
    set_semi_trans(line, true);
    add_prim(ops, kGfxLayerUi, kPrimSizeLineF2);
}

inline void emit_draw_mode_with_rect(const PrimOps& ops, i16 rx, i16 ry, i16 rw, i16 rh, i32 tpage) {
    const Rect16 rect{rx, ry, rw, rh};
    std::memcpy(*ops.cursor, &rect, sizeof(rect));
    *ops.cursor += kPrimSizeRect;
    ops.set_draw_mode(*ops.cursor, 0, 0, tpage, reinterpret_cast<const Rect16*>(*ops.cursor - kPrimSizeRect));
    add_prim(ops, kGfxLayerUi, kPrimSizeDrMode);
}

} // namespace bof3::gfx_ui_ops
