#pragma once

#include <bof3/domain/memory_io.hpp>

namespace bof3::domain::cd {

inline constexpr u32 kLz77ControlLiteralFlag = 1u << 4;
inline constexpr u32 kLz77ControlEnd = 0xFFu;
inline constexpr u32 kLz77LiteralLenMask = 0x1Fu;
inline constexpr u32 kLz77MatchDistMask = 0xE0u;
inline constexpr u32 kLz77MatchLenMask = 0x0Fu;
inline constexpr u32 kLz77ScratchpadBase = 0x1F800000u;
inline constexpr u32 kLz77HeaderSize = 6u;
inline constexpr u32 kLz77ScratchSize = 0x400u;
inline constexpr u32 kLz77WindowBytes = 0x800u;
inline constexpr u32 kLz77MatchDistShift = 3u;
inline constexpr u32 kLz77MatchMinLen = 3u;
inline constexpr u32 kLz77MatchExtMarker = 15u;
inline constexpr u32 kLz77LiteralLenBase = 0x20u;
inline constexpr u32 kLz77LiteralExtMarker = 16u;
inline constexpr i32 kLz77EndStatus = 15;

inline constexpr u32 kLz77StateMain = 0u;
inline constexpr u32 kLz77StateMatchOffset = 4u;
inline constexpr u32 kLz77StateLiteralTail = 8u;
inline constexpr u32 kLz77StateMatchLength = 12u;
inline constexpr u32 kLz77StateLiteralLength = 16u;

inline constexpr usize kCtxDestOffset = 0x00u;
inline constexpr usize kCtxSrcOffset = 0x08u;
inline constexpr usize kCtxReservedOffset = 0x0Cu;
inline constexpr usize kCtxStateOffset = 0x10u;
inline constexpr usize kCtxPendingOffset = 0x14u;
inline constexpr usize kCtxLimitOffset = 0x18u;
inline constexpr usize kCtxCopyEntryOffset = 0x1Cu;

inline u8* lz77_copy_bytes(u8* dest, const u8* src, u32 count) noexcept {
    if (count == 0u) {
        return dest;
    }
    const auto dest_addr = reinterpret_cast<uptr>(dest);
    const auto src_addr = reinterpret_cast<uptr>(src);
    if (src_addr >= dest_addr) {
        if (src_addr == dest_addr) {
            return dest + count;
        }
        if (src_addr - dest_addr >= count) {
            std::memcpy(dest, src, count);
            return dest + count;
        }
        std::memmove(dest, src, count);
        return dest + count;
    }
    const uptr dist = dest_addr - src_addr;
    if (dist >= count) {
        std::memcpy(dest, src, count);
        return dest + count;
    }
    if (dist == 1u) {
        std::memset(dest, *src, count);
        return dest + count;
    }
    u32 copied = static_cast<u32>(dist);
    std::memcpy(dest, src, copied);
    while (copied < count) {
        const u32 remaining = count - copied;
        const u32 chunk = remaining < copied ? remaining : copied;
        std::memcpy(dest + copied, dest, chunk);
        copied += chunk;
    }
    return dest + count;
}

struct Lz77Ops {
    u8* (*host_ptr)(u32) = nullptr;
    u32 (*guest_addr)(const void*) = nullptr;
};

struct Lz77Cursor {
    u8* dest = nullptr;
    u8* src = nullptr;
    u8* limit = nullptr;
    u8* match = nullptr;
    u32 ctrl = 0u;
    u32 len = 0u;
};

inline void lz77_decode_begin(const Lz77Ops& ops, u8* ctx, u8* dest) noexcept {
    write_at<u32>(ctx, kCtxDestOffset, ops.guest_addr(dest));
    write_at<u32>(ctx, kCtxSrcOffset, ops.guest_addr(ops.host_ptr(kLz77ScratchpadBase + kLz77HeaderSize)));
    write_at<u32>(ctx, kCtxLimitOffset, ops.guest_addr(ops.host_ptr(kLz77ScratchpadBase + kLz77ScratchSize)));
    write_at<u32>(ctx, kCtxCopyEntryOffset, ops.guest_addr(nullptr));
    write_at<u32>(ctx, kCtxStateOffset, kLz77StateMain);
    write_at<u32>(ctx, kCtxReservedOffset, 0u);
}

inline i32 lz77_literal_step(const Lz77Ops& ops, u8* ctx, Lz77Cursor& cur) noexcept {
    const u32 avail = static_cast<u32>(cur.limit - cur.src);
    if (cur.len > avail) {
        write_at<u32>(ctx, kCtxPendingOffset, cur.len - avail);
        if (cur.src != cur.limit) {
            cur.dest = lz77_copy_bytes(cur.dest, cur.src, avail);
        }
        write_at<u32>(ctx, kCtxDestOffset, ops.guest_addr(cur.dest));
        write_at<u32>(ctx, kCtxStateOffset, kLz77StateLiteralTail);
        return 0;
    }
    cur.dest = lz77_copy_bytes(cur.dest, cur.src, cur.len);
    cur.src += cur.len;
    write_at<u32>(ctx, kCtxStateOffset, kLz77StateMain);
    return -1;
}

inline i32 lz77_match_step(const Lz77Ops& ops, u8* ctx, Lz77Cursor& cur, bool have_ctrl) noexcept {
    if (!have_ctrl && cur.src == cur.limit) {
        write_at<u32>(ctx, kCtxPendingOffset, cur.ctrl);
        write_at<u32>(ctx, kCtxDestOffset, ops.guest_addr(cur.dest));
        write_at<u32>(ctx, kCtxStateOffset, kLz77StateMatchOffset);
        return 0;
    }
    const u32 back = kLz77WindowBytes - (((cur.ctrl & kLz77MatchDistMask) << kLz77MatchDistShift) | *cur.src++);
    cur.match = cur.dest - back;
    cur.len = cur.ctrl & kLz77MatchLenMask;
    if (cur.len == kLz77MatchExtMarker) {
        if (cur.src == cur.limit) {
            write_at<u32>(ctx, kCtxSrcOffset, ops.guest_addr(cur.match));
            write_at<u32>(ctx, kCtxDestOffset, ops.guest_addr(cur.dest));
            write_at<u32>(ctx, kCtxStateOffset, kLz77StateMatchLength);
            return 0;
        }
        cur.len += *cur.src++;
    }
    cur.dest = lz77_copy_bytes(cur.dest, cur.match, cur.len + kLz77MatchMinLen);
    return -1;
}

inline i32 lz77_resume_state(const Lz77Ops& ops, u8* ctx, Lz77Cursor& cur) noexcept {
    const u32 state = read_at<u32>(ctx, kCtxStateOffset);
    if (state == kLz77StateMatchOffset) {
        cur.src = ops.host_ptr(kLz77ScratchpadBase);
        cur.ctrl = read_at<u32>(ctx, kCtxPendingOffset);
        return lz77_match_step(ops, ctx, cur, true);
    }
    if (state == kLz77StateLiteralTail) {
        cur.src = ops.host_ptr(kLz77ScratchpadBase);
        cur.len = read_at<u32>(ctx, kCtxPendingOffset);
        cur.dest = lz77_copy_bytes(cur.dest, cur.src, cur.len);
        cur.src += cur.len;
        write_at<u32>(ctx, kCtxStateOffset, kLz77StateMain);
        return -1;
    }
    if (state == kLz77StateMatchLength) {
        cur.src = ops.host_ptr(kLz77ScratchpadBase);
        cur.match = ops.host_ptr(read_at<u32>(ctx, kCtxSrcOffset));
        cur.len = kLz77MatchExtMarker + *cur.src++;
        cur.dest = lz77_copy_bytes(cur.dest, cur.match, cur.len + kLz77MatchMinLen);
        return -1;
    }
    if (state == kLz77StateLiteralLength) {
        cur.src = ops.host_ptr(kLz77ScratchpadBase);
        cur.len = kLz77LiteralExtMarker + *cur.src++;
        return lz77_literal_step(ops, ctx, cur);
    }
    return -1;
}

inline i32 lz77_decode_step(const Lz77Ops& ops, u8* ctx) noexcept {
    Lz77Cursor cur{
        .dest = ops.host_ptr(read_at<u32>(ctx, kCtxDestOffset)),
        .src = ops.host_ptr(read_at<u32>(ctx, kCtxSrcOffset)),
        .limit = ops.host_ptr(read_at<u32>(ctx, kCtxLimitOffset)),
    };
    i32 rc = lz77_resume_state(ops, ctx, cur);
    while (rc < 0 && cur.src != cur.limit) {
        cur.ctrl = *cur.src++;
        if ((cur.ctrl & kLz77ControlLiteralFlag) == 0u) {
            rc = lz77_match_step(ops, ctx, cur, false);
            continue;
        }
        if (cur.ctrl == kLz77ControlEnd) {
            write_at<u32>(ctx, kCtxDestOffset, ops.guest_addr(cur.dest));
            write_at<u32>(ctx, kCtxStateOffset, kLz77StateMain);
            return kLz77EndStatus;
        }
        cur.len = kLz77LiteralLenBase - (cur.ctrl & kLz77LiteralLenMask);
        if (cur.len == kLz77LiteralExtMarker) {
            if (cur.src == cur.limit) {
                write_at<u32>(ctx, kCtxDestOffset, ops.guest_addr(cur.dest));
                write_at<u32>(ctx, kCtxStateOffset, kLz77StateLiteralLength);
                return 0;
            }
            cur.len += *cur.src++;
        }
        rc = lz77_literal_step(ops, ctx, cur);
    }
    if (rc >= 0) {
        return rc;
    }
    write_at<u32>(ctx, kCtxDestOffset, ops.guest_addr(cur.dest));
    write_at<u32>(ctx, kCtxStateOffset, kLz77StateMain);
    write_at<u32>(ctx, kCtxSrcOffset, ops.guest_addr(ops.host_ptr(kLz77ScratchpadBase)));
    return 0;
}

} // namespace bof3::domain::cd
