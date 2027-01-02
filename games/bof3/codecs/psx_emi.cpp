#include <bof3/assets/formats/emi.hpp>
#include <bof3/psx/emi.h>

#include "psx_internal.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <vector>

namespace {

constexpr core::usize kLz77HeaderBytes = 6u;
constexpr core::u16 kLz77Marker = 0xFFFFu;
constexpr core::u8 kLz77End = 0xFFu;
constexpr core::u32 kLz77MaxRawBytes = 0x200000u;
constexpr core::u8 kLz77LitFlag = 0x10u;
constexpr core::u8 kLz77LitMask = 0x1Fu;
constexpr core::u32 kLz77LitBase = 32u;
constexpr core::u32 kLz77LitExtThresh = 16u;
constexpr core::u32 kLz77LitMax = 271u;
constexpr core::u8 kLz77DistHiMask = 0xE0u;
constexpr core::u32 kLz77DistHiShift = 3u;
constexpr core::u32 kLz77DistBase = 2048u;
constexpr core::u8 kLz77LenMask = 0x0Fu;
constexpr core::u32 kLz77MinMatch = 3u;
constexpr core::u32 kLz77MatchExtThresh = 18u;
constexpr core::u32 kLz77MaxMatch = 273u;
constexpr core::u32 kByteMask = 0xFFu;
constexpr core::u32 kByteShift1 = 8u;
constexpr core::u32 kByteShift2 = 16u;
constexpr core::u32 kByteShift3 = 24u;

constexpr core::usize kLzssHeaderBytes = 4u;
constexpr core::usize kLzssWindowSize = 512u;
constexpr core::u32 kLzssWindowMask = 511u;
constexpr core::u32 kLzssInitCursor = 494u;
constexpr core::u32 kLzssMinMatch = 3u;
constexpr core::u32 kLzssMaxMatch = 18u;
constexpr core::u32 kLzssFlagBits = 8u;
constexpr core::u32 kLzssFlagSentinel = 0x100u;
constexpr core::u32 kLzssOffsetHiShift = 4u;
constexpr core::u32 kLzssOffsetHiBit = 0x100u;
constexpr core::u32 kLzssLenShift = 8u;
constexpr core::u32 kLzssLenMask = 0x0Fu;
constexpr core::usize kByteIndex3 = 3u;
constexpr core::usize kLz77MarkerOff = 4u;
constexpr core::u32 kLzssOffsetHiStoreShift = 12u;

[[nodiscard]] core::u16 ReadU16Le(const core::u8* p) noexcept {
    return static_cast<core::u16>(p[0]) | static_cast<core::u16>(static_cast<core::u16>(p[1]) << kByteShift1);
}

[[nodiscard]] core::u32 ReadU32Le(const core::u8* p) noexcept {
    return static_cast<core::u32>(p[0]) | (static_cast<core::u32>(p[1]) << kByteShift1) |
           (static_cast<core::u32>(p[2]) << kByteShift2) | (static_cast<core::u32>(p[kByteIndex3]) << kByteShift3);
}

void PutU16Le(std::vector<core::u8>& out, core::u16 v) {
    out.push_back(static_cast<core::u8>(static_cast<core::u32>(v) & kByteMask));
    out.push_back(static_cast<core::u8>((static_cast<core::u32>(v) >> kByteShift1) & kByteMask));
}

void PutU32Le(std::vector<core::u8>& out, core::u32 v) {
    for (core::u32 shift = 0u; shift <= kByteShift3; shift += kByteShift1) {
        out.push_back(static_cast<core::u8>((v >> shift) & kByteMask));
    }
}

void EmitLz77Literal(std::vector<core::u8>& out, const core::u8* data, core::usize len) {
    if (len < kLz77LitExtThresh) {
        out.push_back(static_cast<core::u8>(kLz77LitFlag | (kLz77LitBase - static_cast<core::u32>(len))));
    } else {
        out.push_back(kLz77LitFlag);
        out.push_back(static_cast<core::u8>(len - kLz77LitExtThresh));
    }
    out.insert(out.end(), data, data + len);
}

void EmitLz77Match(std::vector<core::u8>& out, core::u32 dist, core::u32 len) {
    const core::u32 enc_dist = kLz77DistBase - dist;
    const auto hi = static_cast<core::u8>((enc_dist >> kLz77DistHiShift) & kLz77DistHiMask);
    const auto lo = static_cast<core::u8>(enc_dist & kByteMask);
    const core::u32 capped = std::min(len, kLz77MaxMatch);
    if (capped < kLz77MatchExtThresh) {
        out.push_back(static_cast<core::u8>(hi | (capped - kLz77MinMatch)));
        out.push_back(lo);
    } else {
        out.push_back(static_cast<core::u8>(hi | kLz77LenMask));
        out.push_back(lo);
        out.push_back(static_cast<core::u8>(capped - kLz77MatchExtThresh));
    }
}

void FindLz77Match(const core::u8* src, core::usize size, core::usize pos, core::u32& best_dist, core::u32& best_len) {
    best_dist = 0u;
    best_len = 0u;
    const core::usize max_dist = std::min<core::usize>(pos, kLz77DistBase);
    const core::usize max_len = std::min<core::usize>(size - pos, kLz77MaxMatch);
    if (max_len < kLz77MinMatch) return;
    for (core::usize d = 1u; d <= max_dist; ++d) {
        core::usize len = 0u;
        while (len < max_len && src[pos - d + len] == src[pos + len]) ++len;
        if (len >= kLz77MinMatch && len > best_len) {
            best_len = static_cast<core::u32>(len);
            best_dist = static_cast<core::u32>(d);
            if (len == max_len) return;
        }
    }
}

[[nodiscard]] std::vector<core::u8> EncodeLz77Impl(const core::u8* src, core::usize size) {
    std::vector<core::u8> out;
    out.reserve(kLz77HeaderBytes + size + 1u);
    PutU32Le(out, static_cast<core::u32>(size));
    PutU16Le(out, kLz77Marker);
    core::usize pos = 0u;
    core::usize lit_start = 0u;
    auto flush_lit = [&] {
        while (lit_start < pos) {
            const core::usize chunk = std::min<core::usize>(pos - lit_start, kLz77LitMax);
            EmitLz77Literal(out, src + lit_start, chunk);
            lit_start += chunk;
        }
    };
    while (pos < size) {
        core::u32 dist = 0u;
        core::u32 len = 0u;
        FindLz77Match(src, size, pos, dist, len);
        if (len >= kLz77MinMatch) {
            flush_lit();
            EmitLz77Match(out, dist, len);
            pos += len;
            lit_start = pos;
        } else {
            ++pos;
        }
    }
    flush_lit();
    out.push_back(kLz77End);
    return out;
}

[[nodiscard]] bof3_status_t DecodeLz77Impl(const core::u8* src, core::usize src_len, std::vector<core::u8>& out) {
    if (src_len < kLz77HeaderBytes + 1u || ReadU16Le(src + kLz77MarkerOff) != kLz77Marker) {
        return BOF3_STATUS_CORRUPT_DATA;
    }
    const core::u32 raw_size = ReadU32Le(src);
    if (raw_size == 0u || raw_size > kLz77MaxRawBytes) return BOF3_STATUS_CORRUPT_DATA;
    out.clear();
    out.reserve(raw_size);
    core::usize pos = kLz77HeaderBytes;
    while (pos < src_len && src[pos] != kLz77End) {
        const core::u8 ctrl = src[pos++];
        if ((ctrl & kLz77LitFlag) != 0u) {
            core::u32 len = kLz77LitBase - (ctrl & kLz77LitMask);
            if (len == kLz77LitExtThresh) {
                if (pos >= src_len) return BOF3_STATUS_CORRUPT_DATA;
                len += src[pos++];
            }
            if (len > raw_size - out.size() || len > src_len - pos) return BOF3_STATUS_CORRUPT_DATA;
            out.insert(out.end(), src + pos, src + pos + len);
            pos += len;
        } else {
            if (pos >= src_len) return BOF3_STATUS_CORRUPT_DATA;
            const core::u32 dist =
                kLz77DistBase - ((static_cast<core::u32>(ctrl & kLz77DistHiMask) << kLz77DistHiShift) | src[pos++]);
            core::u32 len = kLz77MinMatch + (ctrl & kLz77LenMask);
            if (len == kLz77MatchExtThresh) {
                if (pos >= src_len) return BOF3_STATUS_CORRUPT_DATA;
                len += src[pos++];
            }
            if (dist == 0u || dist > out.size() || len > raw_size - out.size()) return BOF3_STATUS_CORRUPT_DATA;
            for (core::u32 i = 0u; i < len; ++i) out.push_back(out[out.size() - dist]);
        }
    }
    if (pos >= src_len || src[pos] != kLz77End || out.size() != raw_size) return BOF3_STATUS_CORRUPT_DATA;
    return BOF3_STATUS_OK;
}

[[nodiscard]] std::vector<core::u8> EncodeLzssImpl(const core::u8* src, core::usize size) {
    std::vector<core::u8> out;
    out.reserve(kLzssHeaderBytes + size + size / kLzssFlagBits + 2u);
    PutU32Le(out, static_cast<core::u32>(size));
    std::array<core::u8, kLzssWindowSize> window{};
    core::usize pos = 0u;
    while (pos < size) {
        const core::usize flag_pos = out.size();
        out.push_back(0u);
        core::u8 flags = 0u;
        for (core::u32 bit = 0u; bit < kLzssFlagBits && pos < size; ++bit) {
            core::u32 best_len = 0u;
            core::u32 best_start = 0u;
            const core::usize max_len = std::min<core::usize>(size - pos, kLzssMaxMatch);
            if (max_len >= kLzssMinMatch) {
                for (core::u32 off = 0u; off < kLzssWindowSize; ++off) {
                    const core::u32 cursor = (kLzssInitCursor + static_cast<core::u32>(pos)) & kLzssWindowMask;
                    if (off == cursor) continue;
                    core::u32 len = 0u;
                    while (len < max_len && window[(off + len) & kLzssWindowMask] == src[pos + len]) ++len;
                    if (len >= kLzssMinMatch && len > best_len) {
                        best_len = len;
                        best_start = off;
                    }
                }
            }
            if (best_len >= kLzssMinMatch) {
                const auto ref = static_cast<core::u16>(
                    (best_start & kByteMask) |
                    (((best_start & kLzssOffsetHiBit) != 0u ? 1u : 0u) << kLzssOffsetHiStoreShift) |
                    ((best_len - kLzssMinMatch) << kLzssLenShift));
                PutU16Le(out, ref);
                for (core::u32 i = 0u; i < best_len; ++i) {
                    window[(kLzssInitCursor + pos + i) & kLzssWindowMask] = src[pos + i];
                }
                pos += best_len;
            } else {
                flags |= static_cast<core::u8>(1u << bit);
                const core::u8 val = src[pos];
                window[(kLzssInitCursor + pos) & kLzssWindowMask] = val;
                out.push_back(val);
                ++pos;
            }
        }
        out[flag_pos] = flags;
    }
    return out;
}

[[nodiscard]] bof3_status_t DecodeLzssImpl(const core::u8* src, core::usize src_len, std::vector<core::u8>& out) {
    if (src_len < kLzssHeaderBytes) return BOF3_STATUS_CORRUPT_DATA;
    const core::u32 count = ReadU32Le(src);
    if (count > kLz77MaxRawBytes) return BOF3_STATUS_CORRUPT_DATA;
    out.assign(count, 0u);
    std::array<core::u8, kLzssWindowSize> window{};
    core::usize at = kLzssHeaderBytes;
    core::u64 written = 0u;
    core::u32 flags = 0u;
    while (written < count) {
        if (flags <= 1u) {
            if (at >= src_len) return BOF3_STATUS_CORRUPT_DATA;
            flags = kLzssFlagSentinel | src[at++];
        }
        if ((flags & 1u) != 0u) {
            if (at >= src_len) return BOF3_STATUS_CORRUPT_DATA;
            const core::u8 v = src[at++];
            window[(kLzssInitCursor + written) & kLzssWindowMask] = v;
            out[static_cast<core::usize>(written++)] = v;
        } else {
            if (src_len - at < 2u) return BOF3_STATUS_CORRUPT_DATA;
            const core::u16 ref = ReadU16Le(src + at);
            at += 2u;
            const core::u32 ref_u32 = ref;
            const core::u32 start = (ref_u32 & kByteMask) | ((ref_u32 >> kLzssOffsetHiShift) & kLzssOffsetHiBit);
            const core::u32 len = kLzssMinMatch + ((ref_u32 >> kLzssLenShift) & kLzssLenMask);
            if (len > count - written) return BOF3_STATUS_CORRUPT_DATA;
            for (core::u32 i = 0u; i < len; ++i) {
                const core::u8 v = window[(start + i) & kLzssWindowMask];
                window[(kLzssInitCursor + written + i) & kLzssWindowMask] = v;
                out[static_cast<core::usize>(written + i)] = v;
            }
            written += len;
        }
        flags >>= 1u;
    }
    return BOF3_STATUS_OK;
}

} // namespace

extern "C" {

bof3_status_t BOF3_ABI_CALL bof3_emi_inspect(bof3_bytes_view_t archive, bof3_emi_info_t* out_info) {
    if (out_info == nullptr || !psx_codecs::ValidView(archive) ||
        !psx_codecs::HeaderOk(&out_info->header, sizeof(*out_info))) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const auto bytes = psx_codecs::ToByteSpan(archive);
        const auto parsed = bof3::assets::formats::ParseEmiToc(bytes, bytes.size());
        std::memset(out_info, 0, sizeof(*out_info));
        out_info->header = psx_codecs::MakeHeader(sizeof(*out_info));
        out_info->entry_count = static_cast<core::u32>(parsed.entries.size());
        out_info->header_sectors = 1u;
        out_info->total_bytes = static_cast<core::u32>(bytes.size());
        out_info->flags = parsed.version;
        return BOF3_STATUS_OK;
    });
}

bof3_status_t BOF3_ABI_CALL bof3_emi_entry_info(bof3_bytes_view_t archive, core::u32 index,
                                                bof3_emi_entry_t* out_entry) {
    if (out_entry == nullptr || !psx_codecs::ValidView(archive) ||
        !psx_codecs::HeaderOk(&out_entry->header, sizeof(*out_entry))) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const auto bytes = psx_codecs::ToByteSpan(archive);
        const auto parsed = bof3::assets::formats::ParseEmiToc(bytes, bytes.size());
        if (index >= parsed.entries.size()) return BOF3_STATUS_NOT_FOUND;
        const auto& e = parsed.entries[index];
        std::memset(out_entry, 0, sizeof(*out_entry));
        out_entry->header = psx_codecs::MakeHeader(sizeof(*out_entry));
        out_entry->index = index;
        out_entry->type = e.file_type;
        out_entry->sector_offset = static_cast<core::u32>(e.offset / bof3::assets::formats::kEmiSectorSize);
        out_entry->size_bytes = e.size;
        out_entry->load_addr = e.ram_ptr;
        out_entry->flags = BOF3_EMI_ENTRY_FLAG_SECTOR_ALIGNED;
        return BOF3_STATUS_OK;
    });
}

bof3_status_t BOF3_ABI_CALL bof3_emi_extract_entry(bof3_bytes_view_t archive, core::u32 index,
                                                   bof3_mut_bytes_view_t out_payload, core::usize* out_required) {
    if (out_required == nullptr || !psx_codecs::ValidView(archive) || !psx_codecs::ValidMutView(out_payload)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const auto bytes = psx_codecs::ToByteSpan(archive);
        const auto parsed = bof3::assets::formats::ParseEmiToc(bytes, bytes.size());
        if (index >= parsed.entries.size()) return BOF3_STATUS_NOT_FOUND;
        const auto& e = parsed.entries[index];
        return psx_codecs::CopySized(bytes.subspan(static_cast<core::usize>(e.offset), e.size), out_payload,
                                     out_required);
    });
}

bof3_status_t BOF3_ABI_CALL bof3_emi_rebuild(bof3_bytes_view_t archive, const bof3_emi_replacement_t* replacements,
                                             core::usize replacement_count, bof3_mut_bytes_view_t out_archive,
                                             core::usize* out_required) {
    if (out_required == nullptr || !psx_codecs::ValidView(archive) || !psx_codecs::ValidMutView(out_archive) ||
        (replacement_count > 0u && replacements == nullptr)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        std::vector<bof3::assets::formats::EmiReplacement> reps;
        reps.reserve(replacement_count);
        for (core::usize i = 0u; i < replacement_count; ++i) {
            if (!psx_codecs::HeaderOk(&replacements[i].header, sizeof(replacements[i])) ||
                !psx_codecs::ValidView(replacements[i].payload)) {
                return BOF3_STATUS_INVALID_ARGUMENT;
            }
            reps.push_back({replacements[i].index, psx_codecs::ToByteSpan(replacements[i].payload)});
        }
        const auto rebuilt = bof3::assets::formats::RebuildEmi(psx_codecs::ToByteSpan(archive), reps);
        return psx_codecs::CopySized(core::ByteSpan{rebuilt}, out_archive, out_required);
    });
}

bof3_status_t BOF3_ABI_CALL bof3_lz77_decode(bof3_bytes_view_t encoded, bof3_mut_bytes_view_t out_decoded,
                                             core::usize* out_required) {
    if (out_required == nullptr || !psx_codecs::ValidView(encoded) || !psx_codecs::ValidMutView(out_decoded)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        std::vector<core::u8> decoded;
        if (const bof3_status_t st = DecodeLz77Impl(encoded.data, encoded.size, decoded); st != BOF3_STATUS_OK) {
            return st;
        }
        return psx_codecs::CopySized(
            core::ByteSpan{reinterpret_cast<const core::byte*>(decoded.data()), decoded.size()}, out_decoded,
            out_required);
    });
}

bof3_status_t BOF3_ABI_CALL bof3_lz77_encode(bof3_bytes_view_t decoded, bof3_mut_bytes_view_t scratch,
                                             bof3_mut_bytes_view_t out_encoded, core::usize* out_required) {
    (void)scratch;
    if (out_required == nullptr || !psx_codecs::ValidView(decoded) || !psx_codecs::ValidMutView(scratch) ||
        !psx_codecs::ValidMutView(out_encoded)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    if (decoded.size == 0u || decoded.size > kLz77MaxRawBytes) return BOF3_STATUS_INVALID_ARGUMENT;
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const auto encoded = EncodeLz77Impl(decoded.data, decoded.size);
        return psx_codecs::CopySized(
            core::ByteSpan{reinterpret_cast<const core::byte*>(encoded.data()), encoded.size()}, out_encoded,
            out_required);
    });
}

bof3_status_t BOF3_ABI_CALL bof3_lzss_decode(bof3_bytes_view_t encoded, bof3_mut_bytes_view_t out_decoded,
                                             core::usize* out_required) {
    if (out_required == nullptr || !psx_codecs::ValidView(encoded) || !psx_codecs::ValidMutView(out_decoded)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        std::vector<core::u8> decoded;
        if (const bof3_status_t st = DecodeLzssImpl(encoded.data, encoded.size, decoded); st != BOF3_STATUS_OK) {
            return st;
        }
        return psx_codecs::CopySized(
            core::ByteSpan{reinterpret_cast<const core::byte*>(decoded.data()), decoded.size()}, out_decoded,
            out_required);
    });
}

bof3_status_t BOF3_ABI_CALL bof3_lzss_encode(bof3_bytes_view_t decoded, bof3_mut_bytes_view_t scratch,
                                             bof3_mut_bytes_view_t out_encoded, core::usize* out_required) {
    (void)scratch;
    if (out_required == nullptr || !psx_codecs::ValidView(decoded) || !psx_codecs::ValidMutView(scratch) ||
        !psx_codecs::ValidMutView(out_encoded)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    if (decoded.size > kLz77MaxRawBytes) return BOF3_STATUS_INVALID_ARGUMENT;
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const auto encoded = EncodeLzssImpl(decoded.data, decoded.size);
        return psx_codecs::CopySized(
            core::ByteSpan{reinterpret_cast<const core::byte*>(encoded.data()), encoded.size()}, out_encoded,
            out_required);
    });
}

} // extern "C"
