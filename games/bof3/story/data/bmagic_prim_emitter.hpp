#pragma once

// [bof3:bmagic.prim_emitter] Source: BMAGIC (emi/bmagic/ :: PsxPrimEmitter, Area_CellSetPalette)
// Shared PSX GTE/GPU primitive emitter contract for battle/boss/bmagic overlays.
// Covers POLY_G3, POLY_G4, POLY_FT4, SPRT, GFX_PaletteAllocFade, Area_CellSetPalette,
// ABR 0..3 semi-transparency, STP, and 2x Gouraud modulation.

#include <bof3/assets/schema/types.hpp>

#include <array>
#include <span>
#include <vector>

namespace bof3::story::spells {

using ::core::i16;
using ::core::i8;
using ::core::u16;
using ::core::u8;
using ::core::usize;
enum class AbrMode : u8 {
    Average = 0,     // 0.5*B + 0.5*F
    Additive = 1,    // 1.0*B + 1.0*F
    Subtractive = 2, // 1.0*B - 1.0*F
    QuarterAdd = 3,  // 1.0*B + 0.25*F
};

enum class PsxPrimKind : u8 {
    PolyG3 = 0,
    PolyG4 = 1,
    PolyFt4 = 2,
    Sprt = 3,
    PaletteFade = 4,
    CellSetPalette = 5,
};

struct PsxVertex2D {
    i16 x = 0;
    i16 y = 0;
    u8 r = 128u;
    u8 g = 128u;
    u8 b = 128u;
    u8 u = 0u;
    u8 v = 0u;
};

struct PsxPrimCommand {
    PsxPrimKind kind = PsxPrimKind::PolyG3;
    std::array<PsxVertex2D, 4> verts{};
    u16 tpage = 0u;
    u16 clut = 0u;
    u16 width = 0u;
    u16 height = 0u;
    AbrMode abr = AbrMode::Average;
    bool stp = false;
    bool gouraud_2x = true;
    // PaletteFade / CellSetPalette parameters:
    u16 cell_index = 0u;
    u16 palette_index = 0u;
    i8 fade_delta = 0;
    u8 fade_frames = 0u;
};

class PsxPrimEmitter {
public:
    void Clear() noexcept { m_commands.clear(); }
    [[nodiscard]] std::span<const PsxPrimCommand> Commands() const noexcept { return m_commands; }
    [[nodiscard]] usize Size() const noexcept { return m_commands.size(); }

    void EmitPolyG3(const PsxVertex2D& v0, const PsxVertex2D& v1, const PsxVertex2D& v2, AbrMode abr = AbrMode::Average,
                    bool stp = false, bool gouraud_2x = true) {
        PsxPrimCommand cmd{};
        cmd.kind = PsxPrimKind::PolyG3;
        cmd.verts[0] = v0;
        cmd.verts[1] = v1;
        cmd.verts[2] = v2;
        cmd.abr = abr;
        cmd.stp = stp;
        cmd.gouraud_2x = gouraud_2x;
        m_commands.push_back(cmd);
    }

    void EmitPolyG4(const PsxVertex2D& v0, const PsxVertex2D& v1, const PsxVertex2D& v2, const PsxVertex2D& v3,
                    AbrMode abr = AbrMode::Average, bool stp = false, bool gouraud_2x = true) {
        PsxPrimCommand cmd{};
        cmd.kind = PsxPrimKind::PolyG4;
        cmd.verts = {v0, v1, v2, v3};
        cmd.abr = abr;
        cmd.stp = stp;
        cmd.gouraud_2x = gouraud_2x;
        m_commands.push_back(cmd);
    }

    void EmitPolyFt4(const PsxVertex2D& v0, const PsxVertex2D& v1, const PsxVertex2D& v2, const PsxVertex2D& v3,
                     u16 tpage, u16 clut, AbrMode abr = AbrMode::Average, bool stp = false, bool gouraud_2x = true) {
        PsxPrimCommand cmd{};
        cmd.kind = PsxPrimKind::PolyFt4;
        cmd.verts = {v0, v1, v2, v3};
        cmd.tpage = tpage;
        cmd.clut = clut;
        cmd.abr = abr;
        cmd.stp = stp;
        cmd.gouraud_2x = gouraud_2x;
        m_commands.push_back(cmd);
    }

    void EmitSprt(const PsxVertex2D& pos, u16 width, u16 height, u16 clut, AbrMode abr = AbrMode::Average,
                  bool stp = false) {
        PsxPrimCommand cmd{};
        cmd.kind = PsxPrimKind::Sprt;
        cmd.verts[0] = pos;
        cmd.width = width;
        cmd.height = height;
        cmd.clut = clut;
        cmd.abr = abr;
        cmd.stp = stp;
        m_commands.push_back(cmd);
    }

    void EmitPaletteAllocFade(u16 palette_index, i8 fade_delta, u8 fade_frames) {
        PsxPrimCommand cmd{};
        cmd.kind = PsxPrimKind::PaletteFade;
        cmd.palette_index = palette_index;
        cmd.fade_delta = fade_delta;
        cmd.fade_frames = fade_frames;
        m_commands.push_back(cmd);
    }

    void EmitAreaCellSetPalette(u16 cell_index, u16 palette_index) {
        PsxPrimCommand cmd{};
        cmd.kind = PsxPrimKind::CellSetPalette;
        cmd.cell_index = cell_index;
        cmd.palette_index = palette_index;
        m_commands.push_back(cmd);
    }

private:
    std::vector<PsxPrimCommand> m_commands{};
};

} // namespace bof3::story::spells
