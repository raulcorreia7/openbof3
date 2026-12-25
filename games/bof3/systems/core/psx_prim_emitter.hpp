#pragma once

#include <bof3/assets/schema/types.hpp>
#include <engine/core/math.hpp>
#include <engine/core/types.hpp>
#include <openbof/contract.hpp>

#include <ankerl/unordered_dense.h>
#include <array>
#include <vector>

namespace bof3::overlays {

using ::core::u8;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::i32;
using ::core::f32;
using ::core::usize;
using ::core::Span;
using ::core::Opt;
using ::core::Vec2;
using ::core::Vec3;
inline constexpr usize kPsxPaletteFadeSlots = 16u;
inline constexpr usize kPsxTriVertexCount = 3u;
inline constexpr usize kPsxQuadVertexCount = 4u;
inline constexpr u8 kPsxGouraudNeutral = 0x80u;
inline constexpr f32 kPsxGouraudScale = 1.0f / 128.0f;
inline constexpr u8 kPsxAbrMask = 0x03u;
inline constexpr u32 kPsxPaletteKeyShift = 16u;
inline constexpr u32 kPsxPaletteCoordMask = 0xFFFFu;

enum class PsxPrimKind : u8 {
    PolyG3 = 0,
    PolyG4,
    PolyFt4,
    Sprt,
};

enum class PsxAbrMode : u8 {
    HalfAlpha = 0,       // ABR 0: 0.5*B + 0.5*F
    Additive = 1,        // ABR 1: 1.0*B + 1.0*F
    Subtractive = 2,     // ABR 2: 1.0*B - 1.0*F
    QuarterAdditive = 3, // ABR 3: 1.0*B + 0.25*F
};

struct PsxVertex {
    Vec3 position{0.0f};
    Vec2 uv{0.0f};
    u8 r = kPsxGouraudNeutral;
    u8 g = kPsxGouraudNeutral;
    u8 b = kPsxGouraudNeutral;
    u8 a = 0xFFu;
};

struct PsxPrimitive {
    PsxPrimKind kind = PsxPrimKind::PolyG4;
    std::array<PsxVertex, 4> verts{};
    u64 texture_id = 0u;
    i32 ot_z = 0;
    u32 layer = 1u;
    PsxAbrMode abr = PsxAbrMode::HalfAlpha;
    bool semi_transparent = false;
    bool stp = false;
};

struct PaletteFadeSlot {
    u64 owner_id = 0u;
    i32 red = 0;
    i32 green = 0;
    i32 blue = 0;
    u32 flags = 0u;
    bool in_use = false;
};

struct CellPaletteOverride {
    u16 cell_x = 0u;
    u16 cell_y = 0u;
    u16 palette_id = 0u;
};

// PS1 GTE/GPU primitive emitter supporting POLY_G3/G4/FT4/SPRT, 2x Gouraud modulation,
// ABR 0..3 semi-transparency, STP bit propagation, GFX_PaletteAllocFade, and Area_CellSetPalette.
class PsxPrimEmitter {
public:
    static constexpr u32 kFadeSlotFlagInUse = 1u;
    static constexpr i32 kInvalidFadeSlot = -1;

    void BeginFrame() noexcept;

    void EmitPolyG3(const std::array<PsxVertex, kPsxTriVertexCount>& verts, i32 ot_z, u32 layer,
                    bool semi_transparent = false, PsxAbrMode abr = PsxAbrMode::HalfAlpha, bool stp = false);

    void EmitPolyG4(const std::array<PsxVertex, kPsxQuadVertexCount>& verts, i32 ot_z, u32 layer,
                    bool semi_transparent = false, PsxAbrMode abr = PsxAbrMode::HalfAlpha, bool stp = false);

    void EmitPolyFt4(const std::array<PsxVertex, kPsxQuadVertexCount>& verts, u64 texture_id, i32 ot_z, u32 layer,
                     bool semi_transparent = false, PsxAbrMode abr = PsxAbrMode::HalfAlpha, bool stp = false);

    void EmitSprt(Vec3 origin, Vec2 size, Vec2 uv0, Vec2 uv1, u64 texture_id, i32 ot_z, u32 layer,
                  u8 r = kPsxGouraudNeutral, u8 g = kPsxGouraudNeutral, u8 b = kPsxGouraudNeutral,
                  bool semi_transparent = false, PsxAbrMode abr = PsxAbrMode::HalfAlpha, bool stp = false);

    // Converts a PS1 0..255 Gouraud channel to linear 2x-modulated intensity (0x80 -> 1.0, 0xFF -> ~1.992).
    [[nodiscard]] static constexpr f32 DecodeGouraud2x(u8 channel) noexcept {
        return static_cast<f32>(channel) * kPsxGouraudScale;
    }

    // Maps PS1 ABR 0..3 + semi-transparent + STP flag to openbof blend mode.
    [[nodiscard]] static constexpr u8 ResolveBlendMode(bool semi_transparent, PsxAbrMode abr, bool stp) noexcept {
        if (!semi_transparent && !stp) {
            return openbof::kBlendAlpha;
        }
        switch (abr) {
        case PsxAbrMode::Additive:
            return openbof::kBlendAdditive;
        case PsxAbrMode::Subtractive:
            return openbof::kBlendSubtractive;
        case PsxAbrMode::QuarterAdditive:
            return openbof::kBlendQuarterAdditive;
        case PsxAbrMode::HalfAlpha:
            return openbof::kBlendAlpha;
        }
        return openbof::kBlendAlpha;
    }

    // Retail GFX_PaletteAllocFade / GFX_PaletteFreeFade 16-slot fade table.
    [[nodiscard]] i32 AllocPaletteFade(u64 owner_id, i32 red, i32 green, i32 blue, u32 fade_flags) noexcept;
    void FreePaletteFade(i32 slot) noexcept;
    void FreePaletteFadeByOwner(u64 owner_id) noexcept;
    [[nodiscard]] const PaletteFadeSlot* GetPaletteFade(i32 slot) const noexcept;
    [[nodiscard]] usize ActivePaletteFadeCount() const noexcept;

    // Retail Area_CellSetPalette / Area_CellClearPalette cell palette override table.
    void CellSetPalette(u16 cell_x, u16 cell_y, u16 palette_id);
    void CellClearPalette(u16 cell_x, u16 cell_y);
    [[nodiscard]] Opt<u16> CellGetPalette(u16 cell_x, u16 cell_y) const noexcept;
    void ClearCellPalettes() noexcept { m_cell_palettes.clear(); }
    [[nodiscard]] usize CellPaletteOverrideCount() const noexcept { return m_cell_palettes.size(); }

    // Sorts queued primitives back-to-front by OT depth (descending ot_z) and builds MeshDraw batches.
    void FlushToMeshDraws(std::vector<openbof::MeshVertex>& out_vertices, std::vector<u32>& out_indices,
                          std::vector<openbof::MeshDraw>& out_draws);

    [[nodiscard]] Span<const PsxPrimitive> Primitives() const noexcept { return m_prims; }
    [[nodiscard]] usize PrimitiveCount() const noexcept { return m_prims.size(); }

private:
    [[nodiscard]] static constexpr u32 PackCellKey(u16 cell_x, u16 cell_y) noexcept {
        return (static_cast<u32>(cell_y) << kPsxPaletteKeyShift) | (static_cast<u32>(cell_x) & kPsxPaletteCoordMask);
    }

    std::vector<PsxPrimitive> m_prims{};
    std::array<PaletteFadeSlot, kPsxPaletteFadeSlots> m_palette_fades{};
    ankerl::unordered_dense::map<u32, u16> m_cell_palettes{};
};

} // namespace bof3::overlays
