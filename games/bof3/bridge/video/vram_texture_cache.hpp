#pragma once

// Canonical 1024x512 15-bit software VRAM, dirty-rect generation tracking,
// and bounded LRU/clock-evicting RGBA8/CLUT/STP/painted-shadow GPU texture cache.

#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>

#include "gpu/video.h"

#include <ankerl/unordered_dense.h>
#include <array>
#include <optional>
#include <sdk/game_api.hpp>
#include <span>
#include <vector>

namespace bof3::bridge {

inline constexpr ::core::i32 kVramW = static_cast<::core::i32>(psx::kCanonicalVRAMWidth);
inline constexpr ::core::i32 kVramH = static_cast<::core::i32>(psx::kCanonicalVRAMHeight);
inline constexpr ::core::i32 kVramXMask = kVramW - 1;
inline constexpr ::core::i32 kVramYMask = kVramH - 1;
inline constexpr ::core::i32 kPageDim = 256;
inline constexpr ::core::f32 kInvPageDim = 1.0f / 256.0f;

inline constexpr ::core::u64 kWhiteTextureId = 0x5053580000000001ULL;
inline constexpr ::core::u64 kDisplayVramTextureId = 0x5053580000000002ULL;
inline constexpr ::core::u64 kMovieTextureId = 0x5053580000000003ULL;
inline constexpr ::core::u64 kPsxTexIdBase = 0x5053580000001000ULL;

enum class StpMaskMode : ::core::u8 {
    AllOpaque = 0u,
    Stp0Only = 1u,
    Stp1Only = 2u,
};

struct TexCacheSlot {
    ::core::u64 key = 0u;
    ::core::u64 tex_id = 0u;
    ::core::u64 page_gen = 0u;
    ::core::u64 clut_gen = 0u;
    ::core::u64 last_used_frame = 0u;
    bool occupied = false;
    bool has_stp0 = false;
    bool has_stp1 = false;
};

[[nodiscard]] constexpr ::core::u8 Expand5To8(::core::u16 c5) noexcept {
    return static_cast<::core::u8>((c5 << 3u) | (c5 >> 2u));
}

[[nodiscard]] constexpr ::core::u16 PackRgb555(::core::u8 r, ::core::u8 g, ::core::u8 b) noexcept {
    return static_cast<::core::u16>((static_cast<::core::u16>(r >> 3u)) | (static_cast<::core::u16>(g >> 3u) << 5u) |
                                    (static_cast<::core::u16>(b >> 3u) << 10u));
}

[[nodiscard]] constexpr bool RectFitsVram(const psx::VideoRect& r) noexcept {
    return r.x >= 0 && r.y >= 0 && r.w > 0 && r.h > 0 && r.x + r.w <= kVramW && r.y + r.h <= kVramH;
}

[[nodiscard]] constexpr ::core::u32 PackHiddenSlots(psx::HiddenSlots hs) noexcept {
    return static_cast<::core::u32>(hs.first) | (static_cast<::core::u32>(hs.last) << 8u) |
           (static_cast<::core::u32>(hs.second_first) << 16u) | (static_cast<::core::u32>(hs.second_last) << 24u);
}

class VramTextureCache {
public:
    static constexpr ::core::usize kVramTexels = psx::kCanonicalVRAMWidth * psx::kCanonicalVRAMHeight;
    static constexpr ::core::usize kPageSlots = 32u;    // 16 x 2 blocks of 64x256 halfwords
    static constexpr ::core::usize kClutRowSlots = 64u; // 64 x 16-halfword CLUT slots per row
    static constexpr ::core::usize kClutTotalSlots = psx::kCanonicalVRAMHeight * kClutRowSlots;
    static constexpr ::core::usize kInitialCacheSlots = 256u; // Initial reservation; grows dynamically up to cap.
    static constexpr ::core::usize kMaxCacheSlots = 2048u;    // ~512 MiB soft cap (256 KiB RGBA8 per slot).

    explicit VramTextureCache(::core::usize max_cache_slots = kMaxCacheSlots);

    void HardReset() noexcept;

    void MarkRectDirty(::core::i32 x, ::core::i32 y, ::core::i32 w, ::core::i32 h) noexcept;
    void FillRect(const psx::VideoRect& rect, ::core::u8 r, ::core::u8 g, ::core::u8 b) noexcept;
    void FillClampedPixelRect(::core::i32 x0, ::core::i32 y0, ::core::i32 x1, ::core::i32 y1, ::core::u16 px) noexcept;
    bool LoadRect(const psx::VideoRect& rect, const ::core::u32* pixels) noexcept;
    void StoreRect(const psx::VideoRect& rect, ::core::u32* pixels) const noexcept;
    void MoveRect(const psx::VideoRect& rect, ::core::u32 dst_x, ::core::u32 dst_y) noexcept;
    void ReadVram(::core::u32 x, ::core::u32 y, ::core::u32 w, ::core::u32 h, ::core::u16* dst) const noexcept;

    void CaptureSnapshot(std::vector<::core::u8>& vram_out) const;
    void RestoreSnapshot(std::span<const ::core::u8> vram_in) noexcept;

    void EnsureWhiteTexture(const sdk::HostServiceTable& services);
    // Returns resolved slot by value so dynamic cache growth can never leave dangling pointers.
    [[nodiscard]] std::optional<TexCacheSlot> ResolveTexture(const sdk::HostServiceTable& services, ::core::u16 tpage,
                                                             ::core::u16 clut, ::core::u32 twin, StpMaskMode mask_mode,
                                                             psx::HiddenSlots hidden_slots, ::core::u64 frame_counter);
    [[nodiscard]] bool UploadDisplayTexture(const sdk::HostServiceTable& services, bool rgb24, ::core::i32 disp_x,
                                            ::core::i32 disp_y, ::core::i32 disp_w, ::core::i32 disp_h);
    struct IndexedCell {
        const ::core::u8* pixels;
        const ::core::u16* palette;
        ::core::i32 clut_x;
        bool packed;
        [[nodiscard]] ::core::u8 Index(::core::i32 x, ::core::i32 y) const noexcept {
            const auto* row = pixels + y * (2 * kVramW);
            if (!packed) return row[x];
            return static_cast<::core::u8>((static_cast<::core::u32>(row[x / 2]) >> ((x & 1) * 4)) & 0xFu);
        }
        [[nodiscard]] ::core::u16 Color(::core::u8 index) const noexcept {
            return palette[(clut_x + index) & kVramXMask];
        }
    };
    [[nodiscard]] std::optional<IndexedCell> Indexed(::core::u16 tpage, ::core::u16 clut, ::core::u32 twin,
                                                     ::core::f32 left, ::core::f32 right) const noexcept;
    [[nodiscard]] ::core::u16 SampleTexelRgb555(::core::u16 tpage, ::core::u16 clut, ::core::u32 twin, ::core::f32 u_f,
                                                ::core::f32 v_f, psx::HiddenSlots hidden = {}) const noexcept;

    [[nodiscard]] ::core::Span<const ::core::u16> Vram() const noexcept { return m_vram; }
    [[nodiscard]] ::core::u64 Hits() const noexcept { return m_tex_cache_hits; }
    [[nodiscard]] ::core::u64 Uploads() const noexcept { return m_tex_cache_uploads; }
    [[nodiscard]] ::core::u64 Evictions() const noexcept { return m_tex_cache_evictions; }
    [[nodiscard]] ::core::usize Size() const noexcept { return m_tex_slots.size(); }
    [[nodiscard]] ::core::usize MaxSlots() const noexcept { return m_max_cache_slots; }

private:
    [[nodiscard]] ::core::u32 SelectEvictionVictim() noexcept;
    [[nodiscard]] ::core::u64 ComputePageGen(::core::u32 tx, ::core::u32 ty, ::core::u32 bpp) const noexcept;
    [[nodiscard]] ::core::u64 ComputeClutGen(::core::u32 bpp, ::core::u16 clut) const noexcept;
    void DecodeTexturePageRgba8(::core::u16 tpage, ::core::u16 clut, ::core::u32 twin, StpMaskMode mask_mode,
                                psx::HiddenSlots hidden_slots, bool& out_has_stp0, bool& out_has_stp1) noexcept;

    std::array<::core::u16, kVramTexels> m_vram{};
    std::array<::core::u64, kPageSlots> m_page_gen{};
    std::array<::core::u64, kClutTotalSlots> m_clut_slot_gen{};
    ::core::u64 m_vram_gen = 1u;

    std::vector<TexCacheSlot> m_tex_slots;
    ankerl::unordered_dense::map<::core::u64, ::core::u32> m_tex_by_key;
    std::vector<::core::u8> m_tex_decode_scratch;
    std::vector<::core::u8> m_display_rgba_scratch;
    bool m_white_uploaded = false;
    ::core::u64 m_last_vram_bg_gen = 0u;
    ::core::u64 m_last_vram_bg_key = 0u;
    ::core::u64 m_tex_cache_hits = 0u;
    ::core::u64 m_tex_cache_uploads = 0u;
    ::core::u64 m_tex_cache_evictions = 0u;
    ::core::usize m_max_cache_slots = kMaxCacheSlots;
    ::core::usize m_evict_cursor = 0u;
};

} // namespace bof3::bridge
