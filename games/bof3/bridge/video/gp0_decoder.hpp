#pragma once

// GP0 primitive/rect/line decoder, mirrored-UV unwrapping, widescreen guard
// configuration, and double-buffered display-page primitive recording.

#include <engine/core/scalars.hpp>

#include "games/bof3/bridge/scene/scene_hooks.hpp"
#include "gpu/scene.h"
#include "gpu/video.h"

#include <array>
#include <sdk/game_api.hpp>
#include <span>
#include <vector>

namespace bof3::bridge {

class VramTextureCache;

struct Gp0DecodeContext {
    psx::GPURegisters& gpu;
    VramTextureCache& vram;
    std::array<DisplayPageBuffer, 2u>& pages;
    ::core::i32& last_drawn_page;
    ::core::u8& restored_hold_frames;
    psx::SceneLayer scene_layer = psx::SceneLayer::Inactive;
    psx::DrawBucket draw_bucket = psx::DrawBucket::Unknown;
    bool viewport_clip = false;
};

class Gp0Decoder {
public:
    Gp0Decoder() { m_line_scratch.reserve(64u); }

    [[nodiscard]] static ::core::i32 ActiveDrawPageIndex(const psx::GPURegisters& gpu) noexcept {
        if (gpu.disp_h > psx::GPURegisters::kDefaultHeight) return 0;
        return gpu.area_start_y >= psx::GPURegisters::kDefaultHeight ? 1 : 0;
    }

    [[nodiscard]] static bool IsOffscreenDrawTarget(const psx::GPURegisters& gpu) noexcept {
        const ::core::i32 base_w = gpu.disp_w > 0 ? gpu.disp_w : psx::kRetailViewportWidth;
        return gpu.area_start_x >= base_w || gpu.area_start_y >= 2 * psx::GPURegisters::kDefaultHeight ||
               gpu.area_end_x < gpu.area_start_x || gpu.area_end_y < gpu.area_start_y;
    }

    static void ConfigureWidescreen(::core::u32 viewport_w, ::core::u32 viewport_h, bool vanilla,
                                    bool wide_boss_framing = true) noexcept;

    ::core::i32 PushPrim(Gp0DecodeContext& ctx, const ::core::u32* packets, ::core::i32 max_len);

private:
    struct LinePoint {
        ::core::i16 x = 0;
        ::core::i16 y = 0;
        ::core::u32 color = 0u;
    };

    [[nodiscard]] static DisplayPageBuffer& PreparePageForDraw(Gp0DecodeContext& ctx) noexcept;
    static void PopulatePrimOwnerMeta(const Gp0DecodeContext& ctx, DisplayPageBuffer& page, RecordedPrim& prim,
                                      const psx::PrimitiveOwner& owner) noexcept;

    static ::core::i32 DecodePolygon(Gp0DecodeContext& ctx, std::span<const ::core::u32> words);
    static ::core::i32 DecodeRect(Gp0DecodeContext& ctx, std::span<const ::core::u32> words);
    ::core::i32 DecodeLine(Gp0DecodeContext& ctx, std::span<const ::core::u32> words);
    static void EmitLineQuad(const Gp0DecodeContext& ctx, DisplayPageBuffer& page, ::core::u8 code,
                             const LinePoint& start, const LinePoint& end);

    std::vector<LinePoint> m_line_scratch;
};

} // namespace bof3::bridge
