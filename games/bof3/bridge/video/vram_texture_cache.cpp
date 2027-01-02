#include "games/bof3/bridge/video/vram_texture_cache.hpp"

#include <engine/core/hash.hpp>

#include "compat_platform.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>

namespace bof3::bridge {
namespace {

using ::core::f32;
using ::core::i32;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

constexpr u32 kByteMask = 0xFFu;
constexpr u64 kHiddenSlotKey = 1ULL << 63u;
constexpr u32 kPagesPerRow = 16u;
constexpr u32 kSlotsPerFullClut = 16u;
constexpr i32 kRgbBytes = 3;
constexpr i32 kRgbaBytes = 4;
constexpr i32 kAlpha = kRgbaBytes - 1;
constexpr usize kDisplayReserveBytes = 640u * 480u * kRgbaBytes;
constexpr usize kPageRgbaBytes = static_cast<usize>(kPageDim) * static_cast<usize>(kPageDim) * kRgbaBytes;

void WriteRgb555(u8* out, u16 px) noexcept {
    constexpr u16 kChannelMask = 0x1Fu;
    constexpr u32 kGreenShift = 5u;
    constexpr u32 kBlueShift = 10u;
    out[0] = Expand5To8(px & kChannelMask);
    out[1] = Expand5To8((px >> kGreenShift) & kChannelMask);
    out[2] = Expand5To8((px >> kBlueShift) & kChannelMask);
    out[kAlpha] = kByteMask;
}

[[nodiscard]] u64 MakeTextureKey(u16 tpage, u16 clut, u32 twin, u8 mask_mode, psx::HiddenSlots hidden_slots) noexcept {
    const u32 tx = tpage & 0x0Fu;
    const u32 ty = (tpage >> 4u) & 1u;
    const u32 raw_bpp = (tpage >> 7u) & 3u;
    const u32 bpp = raw_bpp >= 2u ? 2u : raw_bpp;
    const u32 eff_clut = bpp < 2u ? (static_cast<u32>(clut) & 0x7FFFu) : 0u;
    const u64 base = static_cast<u64>(tx) | (static_cast<u64>(ty) << 4u) | (static_cast<u64>(bpp) << 5u) |
                     (static_cast<u64>(mask_mode & 3u) << 7u) | (static_cast<u64>(eff_clut) << 9u) |
                     (static_cast<u64>(twin) << 25u);
    if (bpp < 2u && !hidden_slots.Empty()) {
        return ::core::Fnv1a64MixU64(base, static_cast<u64>(PackHiddenSlots(hidden_slots))) | kHiddenSlotKey;
    }
    return base;
}

} // namespace

VramTextureCache::VramTextureCache(usize max_cache_slots) : m_max_cache_slots(std::max<usize>(1u, max_cache_slots)) {
    m_page_gen.fill(1u);
    m_clut_slot_gen.fill(1u);
    m_tex_decode_scratch.resize(kPageRgbaBytes, 0u);
    m_display_rgba_scratch.reserve(kDisplayReserveBytes);
    const usize init_cap = std::min(kInitialCacheSlots, m_max_cache_slots);
    m_tex_slots.reserve(init_cap);
    m_tex_by_key.reserve(init_cap * 2u);
}

void VramTextureCache::HardReset() noexcept {
    m_vram.fill(0u);
    ++m_vram_gen;
    m_page_gen.fill(m_vram_gen);
    m_clut_slot_gen.fill(m_vram_gen);
    m_tex_by_key.clear();
    m_tex_slots.clear();
    m_evict_cursor = 0u;
    m_white_uploaded = false;
    m_last_vram_bg_gen = 0u;
    m_last_vram_bg_key = 0u;
}

void VramTextureCache::MarkRectDirty(i32 x, i32 y, i32 w, i32 h) noexcept {
    if (w <= 0 || h <= 0) return;
    const i32 cw = std::min(w, kVramW);
    const i32 ch = std::min(h, kVramH);
    const u64 gen = ++m_vram_gen;

    const u32 sx0 = static_cast<u32>(x) & static_cast<u32>(kVramXMask);
    const u32 sy0 = static_cast<u32>(y) & static_cast<u32>(kVramYMask);

    // Mark touched 64x256 texture page slots (max 16 cols x 2 rows).
    const u32 first_px = sx0 >> 6u;
    const u32 last_px = (sx0 + static_cast<u32>(cw - 1)) >> 6u;
    const u32 first_py = sy0 >> 8u;
    const u32 last_py = (sy0 + static_cast<u32>(ch - 1)) >> 8u;
    for (u32 py = first_py; py <= last_py; ++py) {
        const u32 row_slot = (py & 1u) * kPagesPerRow;
        for (u32 px = first_px; px <= last_px; ++px) {
            m_page_gen[row_slot + (px & (kPagesPerRow - 1u))] = gen;
        }
    }

    // Mark touched 16-halfword CLUT slots on every affected row.
    const u32 first_cx = sx0 >> 4u;
    const u32 last_cx = (sx0 + static_cast<u32>(cw - 1)) >> 4u;
    for (i32 row = 0; row < ch; ++row) {
        const u32 vy = (sy0 + static_cast<u32>(row)) & static_cast<u32>(kVramYMask);
        const usize row_base = static_cast<usize>(vy) * kClutRowSlots;
        for (u32 cx = first_cx; cx <= last_cx; ++cx) {
            m_clut_slot_gen[row_base + (cx & (kClutRowSlots - 1u))] = gen;
        }
    }
}

void VramTextureCache::FillRect(const psx::VideoRect& rect, u8 r, u8 g, u8 b) noexcept {
    const i32 w = std::clamp<i32>(rect.w, 0, kVramW);
    const i32 h = std::clamp<i32>(rect.h, 0, kVramH);
    if (w <= 0 || h <= 0) return;

    const u16 color = PackRgb555(r, g, b);
    const u32 ox = static_cast<u32>(rect.x) & static_cast<u32>(kVramXMask);
    const u32 oy = static_cast<u32>(rect.y) & static_cast<u32>(kVramYMask);
    for (i32 row = 0; row < h; ++row) {
        const usize vy = (oy + static_cast<u32>(row)) & static_cast<u32>(kVramYMask);
        u16* dst_row = m_vram.data() + (vy * psx::kCanonicalVRAMWidth);
        if (ox + static_cast<u32>(w) <= psx::kCanonicalVRAMWidth) {
            std::fill_n(dst_row + ox, static_cast<usize>(w), color);
        } else {
            for (i32 col = 0; col < w; ++col) {
                dst_row[(ox + static_cast<u32>(col)) & static_cast<u32>(kVramXMask)] = color;
            }
        }
    }
    MarkRectDirty(rect.x, rect.y, w, h);
}

void VramTextureCache::FillClampedPixelRect(i32 x0, i32 y0, i32 x1, i32 y1, u16 px) noexcept {
    if (x0 > x1 || y0 > y1 || x0 < 0 || y0 < 0 || x1 >= kVramW || y1 >= kVramH) return;
    for (i32 py = y0; py <= y1; ++py) {
        std::fill_n(m_vram.data() + (static_cast<usize>(py) * psx::kCanonicalVRAMWidth) + static_cast<usize>(x0),
                    x1 - x0 + 1, px);
    }
    MarkRectDirty(x0, y0, x1 - x0 + 1, y1 - y0 + 1);
}

bool VramTextureCache::LoadRect(const psx::VideoRect& rect, const u32* pixels) noexcept {
    if (!RectFitsVram(rect)) return false;
    const u16* src = psx::ResolveLoadImagePointer(pixels);
    if (src == nullptr) return false;

    const auto* bytes = reinterpret_cast<const u8*>(src);
    const usize row_bytes = static_cast<usize>(rect.w) * sizeof(u16);
    i32 first_changed = rect.h;
    i32 end_changed = 0;
    for (i32 row = 0; row < rect.h; ++row) {
        const usize vy = static_cast<usize>(rect.y) + static_cast<usize>(row);
        u16* dst = m_vram.data() + (vy * psx::kCanonicalVRAMWidth) + static_cast<usize>(rect.x);
        const u8* row_src = bytes + static_cast<usize>(row) * row_bytes;
        if (std::memcmp(dst, row_src, row_bytes) == 0) continue;
        std::memcpy(dst, row_src, row_bytes);
        first_changed = std::min(first_changed, row);
        end_changed = row + 1;
    }
    if (end_changed > first_changed) {
        MarkRectDirty(rect.x, rect.y + first_changed, rect.w, end_changed - first_changed);
    }
    return true;
}

void VramTextureCache::StoreRect(const psx::VideoRect& rect, u32* pixels) const noexcept {
    if (pixels == nullptr || !RectFitsVram(rect)) return;
    auto* bytes = reinterpret_cast<u8*>(pixels);
    const usize row_bytes = static_cast<usize>(rect.w) * sizeof(u16);
    for (i32 row = 0; row < rect.h; ++row) {
        const usize vy = static_cast<usize>(rect.y) + static_cast<usize>(row);
        const u16* src = m_vram.data() + (vy * psx::kCanonicalVRAMWidth) + static_cast<usize>(rect.x);
        std::memcpy(bytes + (static_cast<usize>(row) * row_bytes), src, row_bytes);
    }
}

void VramTextureCache::MoveRect(const psx::VideoRect& rect, u32 dst_x, u32 dst_y) noexcept {
    if (rect.w <= 0 || rect.h <= 0) return;
    const i32 w = std::min<i32>(rect.w, kVramW);
    const i32 h = std::min<i32>(rect.h, kVramH);
    const u32 sx0 = static_cast<u32>(rect.x) & static_cast<u32>(kVramXMask);
    const u32 sy0 = static_cast<u32>(rect.y) & static_cast<u32>(kVramYMask);
    const u32 dx0 = dst_x & static_cast<u32>(kVramXMask);
    const u32 dy0 = dst_y & static_cast<u32>(kVramYMask);

    std::array<u16, psx::kCanonicalVRAMWidth> row_buf{};
    for (i32 row = 0; row < h; ++row) {
        const usize sy = (sy0 + static_cast<u32>(row)) & static_cast<u32>(kVramYMask);
        const usize dy = (dy0 + static_cast<u32>(row)) & static_cast<u32>(kVramYMask);
        const u16* src_row = m_vram.data() + (sy * psx::kCanonicalVRAMWidth);
        u16* dst_row = m_vram.data() + (dy * psx::kCanonicalVRAMWidth);
        for (i32 col = 0; col < w; ++col) {
            row_buf[static_cast<usize>(col)] = src_row[(sx0 + static_cast<u32>(col)) & static_cast<u32>(kVramXMask)];
        }
        for (i32 col = 0; col < w; ++col) {
            dst_row[(dx0 + static_cast<u32>(col)) & static_cast<u32>(kVramXMask)] = row_buf[static_cast<usize>(col)];
        }
    }
    MarkRectDirty(static_cast<i32>(dx0), static_cast<i32>(dy0), w, h);
}

void VramTextureCache::ReadVram(u32 x, u32 y, u32 w, u32 h, u16* dst) const noexcept {
    if (dst == nullptr || w == 0u || h == 0u) return;
    const u32 cw = std::min<u32>(w, static_cast<u32>(kVramW));
    const u32 ch = std::min<u32>(h, static_cast<u32>(kVramH));
    for (u32 row = 0u; row < ch; ++row) {
        const usize vy = (y + row) & static_cast<u32>(kVramYMask);
        const u16* src_row = m_vram.data() + (vy * psx::kCanonicalVRAMWidth);
        for (u32 col = 0u; col < cw; ++col) {
            dst[(static_cast<usize>(row) * cw) + col] = src_row[(x + col) & static_cast<u32>(kVramXMask)];
        }
    }
}

void VramTextureCache::CaptureSnapshot(std::vector<u8>& vram_out) const {
    vram_out.resize(psx::kCanonicalVRAMBytes);
    if constexpr (std::endian::native == std::endian::little) {
        std::memcpy(vram_out.data(), m_vram.data(), psx::kCanonicalVRAMBytes);
    } else {
        for (usize i = 0u; i < m_vram.size(); ++i) {
            psx::compat::WriteLe16(vram_out.data() + (i * sizeof(u16)), m_vram[i]);
        }
    }
}

void VramTextureCache::RestoreSnapshot(std::span<const u8> vram_in) noexcept {
    psx::compat::CopyLe16ToNative(vram_in, m_vram);
    ++m_vram_gen;
    m_page_gen.fill(m_vram_gen);
    m_clut_slot_gen.fill(m_vram_gen);
    m_last_vram_bg_gen = 0u;
}

void VramTextureCache::EnsureWhiteTexture(const sdk::HostServiceTable& services) {
    if (m_white_uploaded || !sdk::SupportsRender(&services) || services.render->upload_texture == nullptr) return;
    static constexpr std::array<u8, 16u> kWhitePixels{
        255u, 255u, 255u, 255u, 255u, 255u, 255u, 255u, 255u, 255u, 255u, 255u, 255u, 255u, 255u, 255u,
    };
    const sdk::TextureUpload tex{
        kWhiteTextureId, 2u, 2u, kWhitePixels.data(), kWhitePixels.size(), true, sdk::kTextureFormatRGBA8, 0u,
    };
    if (services.render->upload_texture(services.host, &tex)) {
        m_white_uploaded = true;
    }
}

u64 VramTextureCache::ComputePageGen(u32 tx, u32 ty, u32 bpp) const noexcept {
    const u32 cols = 1u << std::min(bpp, 2u);
    const u32 row_base = (ty & 1u) * kPagesPerRow;
    u64 max_gen = 0u;
    for (u32 i = 0u; i < cols; ++i) {
        max_gen = std::max(max_gen, m_page_gen[row_base + ((tx + i) & (kPagesPerRow - 1u))]);
    }
    return max_gen;
}

u64 VramTextureCache::ComputeClutGen(u32 bpp, u16 clut) const noexcept {
    if (bpp >= 2u) return 0u;
    const u32 clut_x_slot = static_cast<u32>(clut) & 0x3Fu;
    const u32 clut_y = (static_cast<u32>(clut) >> 6u) & 0x1FFu;
    const usize row_base = static_cast<usize>(clut_y) * kClutRowSlots;
    if (bpp == 0u) return m_clut_slot_gen[row_base + clut_x_slot];
    u64 max_gen = 0u;
    for (u32 i = 0u; i < kSlotsPerFullClut; ++i) {
        max_gen = std::max(max_gen, m_clut_slot_gen[row_base + ((clut_x_slot + i) & (kClutRowSlots - 1u))]);
    }
    return max_gen;
}

void VramTextureCache::DecodeTexturePageRgba8(u16 tpage, u16 clut, u32 twin, StpMaskMode mask_mode,
                                              psx::HiddenSlots hidden_slots, bool& out_has_stp0,
                                              bool& out_has_stp1) noexcept {
    const i32 page_x = static_cast<i32>(tpage & 0x0Fu) * 64;
    const i32 page_y = static_cast<i32>((tpage >> 4u) & 1u) * 256;
    const u32 bpp = (tpage >> 7u) & 3u;
    const i32 clut_x = static_cast<i32>(clut & 0x3Fu) * 16;
    const i32 clut_y = static_cast<i32>((clut >> 6u) & 0x1FFu);

    const i32 keep_u = static_cast<i32>(twin & kByteMask);
    const i32 keep_v = static_cast<i32>((twin >> 8u) & kByteMask);
    const i32 set_u = static_cast<i32>((twin >> 16u) & kByteMask);
    const i32 set_v = static_cast<i32>((twin >> 24u) & kByteMask);

    const u16* clut_row = m_vram.data() + (static_cast<usize>(clut_y & kVramYMask) * psx::kCanonicalVRAMWidth);
    u8* dst = m_tex_decode_scratch.data();
    const auto decode = [mask_mode](u8* out, u16 px, bool& stp0, bool& stp1) noexcept {
        if (px == 0u) {
            std::fill_n(out, kRgbaBytes, u8{});
            return;
        }
        const bool stp = (px & 0x8000u) != 0u;
        stp0 |= !stp;
        stp1 |= stp;
        if ((mask_mode == StpMaskMode::Stp0Only && stp) || (mask_mode == StpMaskMode::Stp1Only && !stp)) {
            std::fill_n(out, kRgbaBytes, u8{});
            return;
        }
        WriteRgb555(out, px);
    };

    bool has_stp0 = false;
    bool has_stp1 = false;
    const auto write_page = [&](auto write) noexcept {
        for (i32 v = 0; v < kPageDim; ++v) {
            const i32 ev = (v & keep_v) | set_v;
            const u16* row =
                m_vram.data() + (static_cast<usize>((page_y + ev) & kVramYMask) * psx::kCanonicalVRAMWidth);
            u8* out_row = dst + (static_cast<usize>(v) * static_cast<usize>(kPageDim) * kRgbaBytes);
            for (i32 u = 0; u < kPageDim; ++u) {
                write(out_row + static_cast<usize>(u) * kRgbaBytes, row, (u & keep_u) | set_u);
            }
        }
        out_has_stp0 = has_stp0;
        out_has_stp1 = has_stp1;
    };

    if (bpp >= 2u) {
        write_page(
            [&](u8* out, const u16* row, i32 u) { decode(out, row[(page_x + u) & kVramXMask], has_stp0, has_stp1); });
        return;
    }

    struct Texel {
        std::array<u8, kRgbaBytes> rgba{};
        bool stp0 = false;
        bool stp1 = false;
    };
    // STP coverage depends on the sampled indices, including texels rejected by the mask.
    const auto write_indexed = [&](u8* out, const Texel& texel) {
        has_stp0 |= texel.stp0;
        has_stp1 |= texel.stp1;
        std::memcpy(out, texel.rgba.data(), texel.rgba.size());
    };
    std::array<Texel, 256> palette{};
    const i32 entries = bpp == 0u ? 16 : 256;
    for (i32 i = 0; i < entries; ++i) {
        if (!hidden_slots.Contains(static_cast<u32>(i))) {
            auto& texel = palette[static_cast<usize>(i)];
            decode(texel.rgba.data(), clut_row[(clut_x + i) & kVramXMask], texel.stp0, texel.stp1);
        }
    }
    if (bpp == 0u) {
        write_page([&](u8* out, const u16* row, i32 u) {
            const u16 packed = row[(page_x + (u >> 2)) & kVramXMask];
            constexpr i32 kIndexBits = 4;
            constexpr i32 kTexelsPerWord = 4;
            constexpr u16 kIndexMask = (1u << kIndexBits) - 1u;
            write_indexed(out, palette[(packed >> ((u % kTexelsPerWord) * kIndexBits)) & kIndexMask]);
        });
    } else {
        write_page([&](u8* out, const u16* row, i32 u) {
            const auto* bytes = reinterpret_cast<const u8*>(row);
            write_indexed(out, palette[bytes[((page_x << 1) + u) & ((kVramW * 2) - 1)]]);
        });
    }
}

std::optional<VramTextureCache::IndexedCell> VramTextureCache::Indexed(u16 tpage, u16 clut, u32 twin, f32 left,
                                                                       f32 right) const noexcept {
    const u32 bpp = (tpage >> 7u) & 3u;
    if (bpp >= 2u || twin != psx::GPURegisters::kDefaultWindow || left < 0.f || right > kPageDim) return {};
    if (left != static_cast<f32>(static_cast<i32>(left)) || right != static_cast<f32>(static_cast<i32>(right)))
        return {};
    const i32 page_x = static_cast<i32>(tpage & 0x0Fu) * 64;
    const i32 page_y = static_cast<i32>((tpage >> 4u) & 1u) * kPageDim;
    if (bpp == 1u && right > static_cast<f32>((kVramW - page_x) * 2)) return {};
    const auto* page = m_vram.data() + page_y * kVramW + page_x;
    constexpr auto kClutShift = std::countr_zero(kClutRowSlots);
    const auto* palette = m_vram.data() + static_cast<usize>((clut >> kClutShift) & kVramYMask) * kVramW;
    return IndexedCell{reinterpret_cast<const u8*>(page), palette,
                       static_cast<i32>((clut & (kClutRowSlots - 1u)) * kSlotsPerFullClut), bpp == 0u};
}

u16 VramTextureCache::SampleTexelRgb555(u16 tpage, u16 clut, u32 twin, f32 u_f, f32 v_f,
                                        psx::HiddenSlots hidden) const noexcept {
    const i32 page_x = static_cast<i32>(tpage & 0x0Fu) * 64;
    const i32 page_y = static_cast<i32>((tpage >> 4u) & 1u) * 256;
    const u32 bpp = (tpage >> 7u) & 3u;
    const i32 u = std::clamp<i32>(static_cast<i32>(u_f), 0, kPageDim - 1);
    const i32 v = std::clamp<i32>(static_cast<i32>(v_f), 0, kPageDim - 1);
    const i32 eu = (u & static_cast<i32>(twin & kByteMask)) | static_cast<i32>((twin >> 16u) & kByteMask);
    const i32 ev = (v & static_cast<i32>((twin >> 8u) & kByteMask)) | static_cast<i32>((twin >> 24u) & kByteMask);
    const u16* src_row = m_vram.data() + (static_cast<usize>((page_y + ev) & kVramYMask) * psx::kCanonicalVRAMWidth);
    if (bpp >= 2u) return src_row[(page_x + eu) & kVramXMask];
    const i32 clut_x = static_cast<i32>(clut & 0x3Fu) * 16;
    const i32 clut_y = static_cast<i32>((clut >> 6u) & 0x1FFu);
    const u16* clut_row = m_vram.data() + (static_cast<usize>(clut_y & kVramYMask) * psx::kCanonicalVRAMWidth);
    if (bpp == 0u) {
        const u16 packed = src_row[(page_x + (eu >> 2)) & kVramXMask];
        const u32 idx = (static_cast<u32>(packed) >> ((static_cast<u32>(eu) & 3u) << 2u)) & 0x0Fu;
        return hidden.Contains(idx) ? 0u : clut_row[(clut_x + static_cast<i32>(idx)) & kVramXMask];
    }
    const auto* src_bytes = reinterpret_cast<const u8*>(src_row);
    const u8 idx = src_bytes[((page_x << 1) + eu) & ((kVramW * 2) - 1)];
    return hidden.Contains(idx) ? 0u : clut_row[(clut_x + static_cast<i32>(idx)) & kVramXMask];
}
u32 VramTextureCache::SelectEvictionVictim() noexcept {
    const usize count = m_tex_slots.size();
    if (count == 0u) return 0u;
    const usize start = m_evict_cursor % count;
    u32 victim = static_cast<u32>(start);
    u64 oldest_frame = m_tex_slots[start].last_used_frame;
    for (usize offset = 1u; offset < count; ++offset) {
        const usize idx = (start + offset) % count;
        const u64 used = m_tex_slots[idx].last_used_frame;
        if (used < oldest_frame) {
            oldest_frame = used;
            victim = static_cast<u32>(idx);
        }
    }
    m_evict_cursor = (static_cast<usize>(victim) + 1u) % count;
    return victim;
}

std::optional<TexCacheSlot> VramTextureCache::ResolveTexture(const sdk::HostServiceTable& services, u16 tpage, u16 clut,
                                                             u32 twin, StpMaskMode mask_mode,
                                                             psx::HiddenSlots hidden_slots, u64 frame_counter) {
    if (!sdk::SupportsRender(&services) || services.render->upload_texture == nullptr) return std::nullopt;

    const u32 tx = tpage & 0x0Fu;
    const u32 ty = (tpage >> 4u) & 1u;
    const u32 bpp = (tpage >> 7u) & 3u;
    const u64 key = MakeTextureKey(tpage, clut, twin, static_cast<u8>(mask_mode), hidden_slots);
    const u64 cur_page_gen = ComputePageGen(tx, ty, bpp >= 2u ? 2u : bpp);
    const u64 cur_clut_gen = ComputeClutGen(bpp >= 2u ? 2u : bpp, clut);

    u32 slot_idx = 0u;
    bool append_new = false;
    bool evict_existing = false;
    if (const auto it = m_tex_by_key.find(key); it != m_tex_by_key.end()) {
        slot_idx = it->second;
        TexCacheSlot& slot = m_tex_slots[slot_idx];
        slot.last_used_frame = frame_counter;
        if (slot.page_gen == cur_page_gen && slot.clut_gen == cur_clut_gen) {
            ++m_tex_cache_hits;
            return slot;
        }
    } else if (m_tex_slots.size() < m_max_cache_slots) {
        slot_idx = static_cast<u32>(m_tex_slots.size());
        append_new = true;
    } else {
        slot_idx = SelectEvictionVictim();
        evict_existing = true;
    }

    bool has_stp0 = false;
    bool has_stp1 = false;
    DecodeTexturePageRgba8(tpage, clut, twin, mask_mode, hidden_slots, has_stp0, has_stp1);

    const u64 tex_id = kPsxTexIdBase + static_cast<u64>(slot_idx);
    const sdk::TextureUpload upload{
        tex_id,
        static_cast<u32>(kPageDim),
        static_cast<u32>(kPageDim),
        m_tex_decode_scratch.data(),
        m_tex_decode_scratch.size(),
        true,
        sdk::kTextureFormatRGBA8,
        0u,
    };
    if (!services.render->upload_texture(services.host, &upload)) return std::nullopt;

    if (append_new) {
        m_tex_slots.emplace_back();
    } else if (evict_existing) {
        if (m_tex_slots[slot_idx].occupied) m_tex_by_key.erase(m_tex_slots[slot_idx].key);
        ++m_tex_cache_evictions;
    }
    m_tex_by_key[key] = slot_idx;

    TexCacheSlot& slot = m_tex_slots[slot_idx];
    slot.key = key;
    slot.tex_id = tex_id;
    slot.page_gen = cur_page_gen;
    slot.clut_gen = cur_clut_gen;
    slot.last_used_frame = frame_counter;
    slot.occupied = true;
    slot.has_stp0 = has_stp0;
    slot.has_stp1 = has_stp1;
    ++m_tex_cache_uploads;
    return slot;
}

bool VramTextureCache::UploadDisplayTexture(const sdk::HostServiceTable& services, bool rgb24, i32 disp_x, i32 disp_y,
                                            i32 disp_w, i32 disp_h) {
    if (!sdk::SupportsRender(&services) || services.render->upload_texture == nullptr) return false;
    const i32 w = std::clamp<i32>(disp_w, 1, 640);
    const i32 h = std::clamp<i32>(disp_h, 1, 480);
    const u64 bg_key = (static_cast<u64>(rgb24 ? 1u : 0u) << 48u) | (static_cast<u64>(disp_x & 0x3FF) << 32u) |
                       (static_cast<u64>(disp_y & 0x1FF) << 20u) | (static_cast<u64>(w) << 10u) | static_cast<u64>(h);
    if (m_last_vram_bg_gen == m_vram_gen && m_last_vram_bg_key == bg_key) return true;

    const usize total_bytes = static_cast<usize>(w) * static_cast<usize>(h) * kRgbaBytes;
    m_display_rgba_scratch.resize(total_bytes);
    u8* dst = m_display_rgba_scratch.data();

    if (rgb24) {
        const i32 byte_mask = (kVramW * 2) - 1;
        const i32 start_byte = (disp_x & kVramXMask) * 2;
        for (i32 row = 0; row < h; ++row) {
            const auto vy = static_cast<usize>((disp_y + row) & kVramYMask);
            const auto* src_bytes = reinterpret_cast<const u8*>(m_vram.data() + (vy * psx::kCanonicalVRAMWidth));
            u8* out_row = dst + (static_cast<usize>(row) * static_cast<usize>(w) * kRgbaBytes);
            for (i32 col = 0; col < w; ++col) {
                const i32 boff = start_byte + (col * kRgbBytes);
                out_row[col * kRgbaBytes + 0] = src_bytes[boff & byte_mask];
                out_row[col * kRgbaBytes + 1] = src_bytes[(boff + 1) & byte_mask];
                out_row[col * kRgbaBytes + 2] = src_bytes[(boff + 2) & byte_mask];
                out_row[col * kRgbaBytes + kAlpha] = kByteMask;
            }
        }
    } else {
        for (i32 row = 0; row < h; ++row) {
            const auto vy = static_cast<usize>((disp_y + row) & kVramYMask);
            const u16* src_row = m_vram.data() + (vy * psx::kCanonicalVRAMWidth);
            u8* out_row = dst + (static_cast<usize>(row) * static_cast<usize>(w) * kRgbaBytes);
            for (i32 col = 0; col < w; ++col) {
                const u16 px = src_row[(disp_x + col) & kVramXMask];
                WriteRgb555(out_row + col * kRgbaBytes, px);
            }
        }
    }

    const sdk::TextureUpload upload{
        kDisplayVramTextureId,
        static_cast<u32>(w),
        static_cast<u32>(h),
        m_display_rgba_scratch.data(),
        total_bytes,
        true,
        sdk::kTextureFormatRGBA8,
        0u,
    };
    if (!services.render->upload_texture(services.host, &upload)) return false;
    m_last_vram_bg_gen = m_vram_gen;
    m_last_vram_bg_key = bg_key;
    return true;
}

} // namespace bof3::bridge
