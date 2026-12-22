#pragma once

#include <bof3/domain/ui/gfx_primitives.hpp>
#include <bof3/types.hpp>

#include <cstring>

namespace bof3::gfx_ui_ops {

inline constexpr usize kLzssRingSize = 512u;
inline constexpr usize kLzssMaxMatch = 18u;
inline constexpr usize kLzssRingStart = kLzssRingSize - kLzssMaxMatch;
inline constexpr usize kLzssRingMask = kLzssRingSize - 1u;

inline void expand_rgb555(const PrimOps& ops, u8** upload_cursor, const u32* pixels, Rect16 rect) {
    const i32 count = static_cast<i32>(rect.w) * static_cast<i32>(rect.h) * 2;
    u8* dest = *upload_cursor;
    i32 remaining = count;
    while (remaining > 0) {
        u32 color = *pixels++;
        for (i32 i = 0; i < 6; ++i) {
            dest[i] = static_cast<u8>(color & 0x1Fu);
            color >>= (i == 2) ? 6u : 5u;
        }
        dest += 6;
        remaining -= 6;
    }
    ops.load_image(&rect, reinterpret_cast<u32*>(*upload_cursor));
    const i32 aligned = (count & 3) ? (count + (4 - (count % 4))) : count;
    *upload_cursor += aligned;
}

inline void decode_lzss(const PrimOps& ops, u8** upload_cursor, u8* ring, const u32* packed, Rect16 rect) {
    const auto* src = reinterpret_cast<const u8*>(packed + 1);
    u8* dest = *upload_cursor;
    const u32 count = static_cast<u32>(rect.w * rect.h * 2);
    std::memset(ring, 0, kLzssRingStart);
    usize ring_pos = kLzssRingStart;
    u32 written = 0u;
    u16 flags = 0u;
    while (written < count) {
        flags = static_cast<u16>(flags >> 1);
        if ((flags & 0x100u) == 0u) {
            flags = static_cast<u16>(*src++ | 0xFF00u);
        }
        if ((flags & 1u) != 0u) {
            const u8 byte = *src++;
            ++written;
            *dest++ = byte;
            ring[ring_pos] = byte;
            ring_pos = (ring_pos + 1u) & kLzssRingMask;
        } else {
            usize idx = *src++;
            const usize meta = *src++;
            idx |= (meta & 0xF0u) << 4;
            const usize copy_len = (meta & 0x0Fu) + 2u;
            for (usize k = 0; k <= copy_len; ++k) {
                ++written;
                const u8 byte = ring[(idx + k) & kLzssRingMask];
                *dest++ = byte;
                ring[ring_pos] = byte;
                ring_pos = (ring_pos + 1u) & kLzssRingMask;
            }
        }
    }
    ops.load_image(&rect, reinterpret_cast<u32*>(*upload_cursor));
    const u32 aligned = (count & 3u) ? (count + (4u - (count % 4u))) : count;
    *upload_cursor += aligned;
}

inline void update_transfer_queue(const PrimOps& ops, u8* transfer_count, const u16* dest_params, u8* const* sources,
                                  u8** upload_cursor, u8* ring) {
    const u8 count = *transfer_count;
    for (u8 i = 0; i < count; ++i) {
        const auto* record = reinterpret_cast<const u16*>(sources[i]);
        const Rect16 rect{static_cast<i16>(dest_params[i]), static_cast<i16>(dest_params[20u + i]),
                          static_cast<i16>(record[0]), static_cast<i16>(record[1])};
        const auto type = read_at<i32>(reinterpret_cast<const u8*>(record + 2), 0u);
        auto* payload = const_cast<u32*>(reinterpret_cast<const u32*>(record + 4));
        if (type == 1) {
            expand_rgb555(ops, upload_cursor, payload, rect);
        } else if (type == 2) {
            decode_lzss(ops, upload_cursor, ring, payload, rect);
        } else {
            ops.load_image(&rect, payload);
        }
    }
    *transfer_count = 0u;
}

} // namespace bof3::gfx_ui_ops
