#pragma once

#include <bof3/assets/schema/ui_art.hpp>
#include <engine/core/math.hpp>
#include <engine/core/scalars.hpp>
#include <openbof/sdk/host_bridge.hpp>

#include <array>

namespace bof3::ui {

using ::core::u8;
using ::core::u16;
using ::core::u32;
using ::core::f32;
using ::core::usize;
using ::core::ByteSpan;
using ::core::Span;
using ::core::Vec4;
enum class FacialMood : u8 {
    Neutral = 0,
    Happy,
    Sad,
    Angry,
    Surprised,
    Determined,
    Blink,
};

enum class Viseme : u8 {
    Silence = 0,
    OpenA,
    OpenO,
    MidE,
    RoundU,
    ClosedM,
    FricativeF,
    DentalT,
};

inline constexpr u32 kPortraitActorCount = 7u;
inline constexpr u32 kPortraitWidthPx = 40u;
inline constexpr u32 kPortraitHeightPx = 48u;
inline constexpr u32 kPortraitSheetColumns = 6u;

enum class PortraitActor : u8 {
    Ryu = 0,
    Nina = 1,
    Rei = 2,
    Teepo = 3,
    Momo = 4,
    Peco = 5,
    Garr = 6,
};

struct PortraitAtlasEntry {
    PortraitActor actor = PortraitActor::Ryu;
    u32 sheet_slot = 0u;
    u32 clut_index = 0u;
};

// Retail FIRST.EMI portrait atlas layout (40x48 4bpp cells, 6 columns).
inline constexpr std::array<PortraitAtlasEntry, kPortraitActorCount> kRetailPortraitEntries{{
    {PortraitActor::Ryu, 3u, 11u},
    {PortraitActor::Nina, 9u, 15u},
    {PortraitActor::Rei, 5u, 13u},
    {PortraitActor::Teepo, 4u, 12u},
    {PortraitActor::Momo, 1u, 1u},
    {PortraitActor::Peco, 8u, 14u},
    {PortraitActor::Garr, 2u, 10u},
}};

struct PortraitExpressionState {
    PortraitActor actor = PortraitActor::Ryu;
    FacialMood mood = FacialMood::Neutral;
    Viseme viseme = Viseme::Silence;
    bool blinking = false;
    bool flip_horizontal = false;
};

struct PortraitDrawSpec {
    usize art_index = 0u;
    Vec4 tint{1.0f, 1.0f, 1.0f, 1.0f};
    f32 mouth_open_ratio = 0.0f;
    f32 eye_close_ratio = 0.0f;
    f32 shake_x_px = 0.0f;
    f32 bounce_y_px = 0.0f;
    bool flip_horizontal = false;
};

// Decodes a single 40x48 4bpp PS1 portrait cell from raw 4bpp VRAM page + 16-entry BGR555 CLUT into RGBA8.
[[nodiscard]] sim::RenderImage DecodePortraitCell4bpp(ByteSpan page_4bpp, u32 page_stride_bytes,
                                                      Span<const u16> clut_bgr555, u32 cell_slot);

// Resolves a portrait actor + facial mood/viseme into concrete presentation parameters.
[[nodiscard]] PortraitDrawSpec BuildPortraitDrawSpec(const PortraitExpressionState& expr, u32 tick) noexcept;

// Emits a dialogue portrait + facial-expression overlays (eye blink / lip-sync mouth / mood tint) into frame.
bool DrawDialoguePortrait(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, const ViewportCanvas& canvas,
                          const PortraitExpressionState& expr, f32 lx, f32 ly, f32 height_px, u32 tick, u32 layer);

} // namespace bof3::ui
