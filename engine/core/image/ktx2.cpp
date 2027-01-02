#include <engine/core/bytes.hpp>
#include <engine/core/checked.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/vfs/async_vfs.hpp>

#include "../format/codecs.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

namespace core::detail {

namespace {

constexpr u32 kVkFormatR8Unorm = 9u;
constexpr u32 kVkFormatR8Srgb = 15u;
constexpr u32 kVkFormatR8G8Unorm = 16u;
constexpr u32 kVkFormatR8G8Srgb = 22u;
constexpr u32 kVkFormatR8G8B8Unorm = 23u;
constexpr u32 kVkFormatR8G8B8Srgb = 29u;
constexpr u32 kVkFormatB8G8R8Unorm = 30u;
constexpr u32 kVkFormatB8G8R8Srgb = 36u;
constexpr u32 kVkFormatR8G8B8A8Unorm = 37u;
constexpr u32 kVkFormatR8G8B8A8Srgb = 43u;
constexpr u32 kVkFormatB8G8R8A8Unorm = 44u;
constexpr u32 kVkFormatB8G8R8A8Srgb = 50u;
constexpr u8 kRgbChannels = 3u;
constexpr u32 kCubemapFaceCount = 6u;
constexpr u32 kMaxSupercompressionScheme = 3u;
constexpr u32 kKtx2SupercompNone = 0u;
constexpr u32 kKtx2SupercompZstd = 2u;
constexpr u64 kMaxKtx2TotalUncompressedBytes = kDefaultMaxImagePixels * u64{kRgbaChannels};
constexpr usize kKtx2MagicBytes = 12u;
constexpr usize kKtx2HeaderBytes = 80u;
constexpr usize kKtx2LevelEntryBytes = 24u;
constexpr usize kHdrVkFormatOff = 12u, kHdrTypeSizeOff = 16u, kHdrWidthOff = 20u;
constexpr usize kHdrHeightOff = 24u, kHdrDepthOff = 28u, kHdrLayerCountOff = 32u;
constexpr usize kHdrFaceCountOff = 36u, kHdrLevelCountOff = 40u, kHdrSupercompOff = 44u;
constexpr usize kHdrDfdOff = 48u, kHdrDfdSize = 52u, kHdrKvdOff = 56u, kHdrKvdSize = 60u;
constexpr usize kHdrSgdOff = 64u, kHdrSgdSize = 72u;
constexpr usize kRgbaBlueChannelIdx = 2u;
constexpr usize kRgbaAlphaChannelIdx = 3u;

struct KTX2UncompressedLayout {
    u8 channels = 0;
    bool bgr = false;
};

constexpr std::array<u8, kRgbaChannels> kIdentitySwizzle{0u, 1u, 2u, 3u};

struct Ktx2Transform {
    std::array<u8, kRgbaChannels> swizzle = kIdentitySwizzle;
    bool flip_x = false;
    bool flip_y = false;
};

// KTX 2.0 sections 5.2 and 5.4 require NUL-terminated values for these two keys.
[[nodiscard]] bool ParseTransformKey(StrView key, StrView value, Ktx2Transform& transform) noexcept {
    if (key == "KTXorientation") {
        if (value.size() != sizeof("rd") || value.back() != '\0') return false;
        transform.flip_x = value[0] == 'l';
        transform.flip_y = value[1] == 'u';
        return (transform.flip_x || value[0] == 'r') && (transform.flip_y || value[1] == 'd');
    }
    if (key != "KTXswizzle") return true;
    if (value.size() != kRgbaChannels + 1u || value.back() != '\0') return false;
    constexpr StrView kSources = "rgba01";
    for (usize i = 0u; i < kRgbaChannels; ++i) {
        const auto channel = kSources.find(value[i]);
        if (channel == StrView::npos) return false;
        transform.swizzle[i] = static_cast<u8>(channel);
    }
    return true;
}

[[nodiscard]] bool ParseTransformEntries(ByteSpan bytes, Ktx2Transform& transform) noexcept {
    ByteReader reader{bytes};
    StrView previous;
    while (reader.Remaining() != 0u) {
        const auto length = reader.Le<u32>();
        if (!length) return false;
        const auto data = reader.Take(*length);
        const auto padding = reader.Take((sizeof(u32) - *length % sizeof(u32)) % sizeof(u32));
        if (!data || !padding || std::ranges::any_of(*padding, [](byte b) { return b != byte{}; })) return false;
        const StrView entry{reinterpret_cast<const char*>(data->data()), data->size()};
        const auto end = entry.find('\0');
        const auto key = entry.substr(0u, end);
        // KTX 2.0 section 3.11 requires unique keys in ascending Unicode order.
        if (end == StrView::npos || key <= previous || !ParseTransformKey(key, entry.substr(end + 1u), transform))
            return false;
        previous = key;
    }
    return true;
}

[[nodiscard]] bool ReadKtx2Transform(ByteSpan raw, const DecodedKTX2Header& hdr, Ktx2Transform& transform) noexcept {
    const u32 offset = LoadLe<u32>(raw.data() + kHdrKvdOff);
    const u32 length = LoadLe<u32>(raw.data() + kHdrKvdSize);
    if (length == 0u) return offset == 0u;
    const u64 table_end = kKtx2HeaderBytes + hdr.levels.size() * kKtx2LevelEntryBytes;
    const u64 dfd_end = u64{LoadLe<u32>(raw.data() + kHdrDfdOff)} + LoadLe<u32>(raw.data() + kHdrDfdSize);
    const u64 end = u64{offset} + length;
    if (offset % sizeof(u32) != 0u || offset < table_end || offset < dfd_end || end > raw.size()) return false;
    if (LoadLe<u64>(raw.data() + kHdrSgdOff) != 0u || LoadLe<u64>(raw.data() + kHdrSgdSize) != 0u) return false;
    if (std::ranges::any_of(hdr.levels, [end](const auto& level) { return level.byte_offset < end; })) return false;
    return ParseTransformEntries(raw.subspan(offset, length), transform);
}

void ApplyKtx2Transform(std::span<byte> rgba, usize width, usize height, const Ktx2Transform& transform) noexcept {
    const usize stride = width * kRgbaChannels;
    if (transform.flip_y) {
        for (usize y = 0u; y < height / 2u; ++y) {
            byte* row = rgba.data() + y * stride;
            std::swap_ranges(row, row + stride, rgba.data() + (height - 1u - y) * stride);
        }
    }
    if (transform.flip_x) {
        for (usize y = 0u; y < height; ++y) {
            byte* row = rgba.data() + y * stride;
            for (usize x = 0u; x < width / 2u; ++x) {
                byte* pixel = row + x * kRgbaChannels;
                std::swap_ranges(pixel, pixel + kRgbaChannels, row + (width - 1u - x) * kRgbaChannels);
            }
        }
    }
    if (transform.swizzle == kIdentitySwizzle) return;
    for (usize i = 0u; i < rgba.size(); i += kRgbaChannels) {
        const std::array sources{rgba[i], rgba[i + 1u], rgba[i + 2u], rgba[i + 3u], byte{0}, byte{255}};
        for (usize c = 0u; c < kRgbaChannels; ++c) rgba[i + c] = sources[transform.swizzle[c]];
    }
}

[[nodiscard]] constexpr KTX2UncompressedLayout Ktx2UncompressedLayout(u32 vk_format) noexcept {
    switch (vk_format) {
    case kVkFormatR8Unorm:
    case kVkFormatR8Srgb:
        return {1u, false};
    case kVkFormatR8G8Unorm:
    case kVkFormatR8G8Srgb:
        return {2u, false};
    case kVkFormatR8G8B8Unorm:
    case kVkFormatR8G8B8Srgb:
        return {kRgbChannels, false};
    case kVkFormatB8G8R8Unorm:
    case kVkFormatB8G8R8Srgb:
        return {kRgbChannels, true};
    case kVkFormatR8G8B8A8Unorm:
    case kVkFormatR8G8B8A8Srgb:
        return {static_cast<u8>(kRgbaChannels), false};
    case kVkFormatB8G8R8A8Unorm:
    case kVkFormatB8G8R8A8Srgb:
        return {static_cast<u8>(kRgbaChannels), true};
    default:
        return {};
    }
}

[[nodiscard]] bool Ktx2ExpectedLevelBytes(const DecodedKTX2Header& hdr, u32 level, u32 channels, u64& out) noexcept {
    const u64 width = std::max<u64>(1u, static_cast<u64>(hdr.pixel_width) >> level);
    const u64 height = std::max<u64>(1u, static_cast<u64>(hdr.pixel_height) >> level);
    const u64 depth = hdr.pixel_depth == 0u ? 1u : std::max<u64>(1u, static_cast<u64>(hdr.pixel_depth) >> level);
    const u64 layers = std::max(1u, hdr.layer_count);
    const u64 faces = std::max(1u, hdr.face_count);

    auto total = core::CheckedMul(width, height);
    if (total) total = core::CheckedMul(*total, depth);
    if (total) total = core::CheckedMul(*total, layers);
    if (total) total = core::CheckedMul(*total, faces);
    if (total) total = core::CheckedMul(*total, static_cast<u64>(channels));
    if (!total) return false;
    out = *total;
    return true;
}

void ExpandKtx2Rgba8(ByteSpan source, u64 pixel_count, KTX2UncompressedLayout layout, std::vector<byte>& out) {
    const auto pixels = static_cast<usize>(pixel_count);
    out.resize(pixels * kRgbaChannels);
    const auto* src = reinterpret_cast<const u8*>(source.data());
    for (usize i = 0; i < pixels; ++i) {
        const u8* p = src + i * layout.channels;
        u8 r = p[0];
        u8 g = layout.channels >= 2u ? p[1] : 0u;
        u8 b = layout.channels >= kRgbChannels ? p[2] : 0u;
        const u8 a = layout.channels == kRgbaChannels ? p[kRgbaAlphaChannelIdx] : 0xFFu;
        if (layout.bgr) std::swap(r, b);

        byte* dst = out.data() + i * kRgbaChannels;
        dst[0] = static_cast<byte>(r);
        dst[1] = static_cast<byte>(g);
        dst[2] = static_cast<byte>(b);
        dst[kRgbaAlphaChannelIdx] = static_cast<byte>(a);
    }
}
[[nodiscard]] bool ValidateKtx2Header(const DecodedKTX2Header& hdr) noexcept {
    const u32 max_dimension = std::max({hdr.pixel_width, hdr.pixel_height, hdr.pixel_depth});
    return ImageDimensionsAllowed(hdr.pixel_width, hdr.pixel_height) && hdr.pixel_depth <= kDefaultMaxImageDimension &&
           (hdr.face_count <= 1u || hdr.face_count == kCubemapFaceCount) &&
           hdr.supercompression_scheme <= kMaxSupercompressionScheme &&
           !std::cmp_greater(hdr.level_count, std::bit_width(max_dimension));
}

[[nodiscard]] bool ValidateKtx2LevelEntry(const DecodedKTX2Header& hdr, u32 level_index, KTX2UncompressedLayout layout,
                                          const DecodedKTX2Level& lvl, usize level_table_end, usize raw_size,
                                          u64& total_uncompressed) noexcept {
    if (lvl.byte_offset < level_table_end || lvl.byte_offset > raw_size || lvl.byte_length == 0u ||
        lvl.byte_length > raw_size - lvl.byte_offset) {
        return false;
    }
    if (hdr.supercompression_scheme == kKtx2SupercompNone && lvl.uncompressed_byte_length != lvl.byte_length) {
        return false;
    }
    if (hdr.supercompression_scheme == kKtx2SupercompZstd &&
        (lvl.uncompressed_byte_length == 0u || lvl.uncompressed_byte_length > kMaxKtx2TotalUncompressedBytes)) {
        return false;
    }
    if (hdr.supercompression_scheme == kKtx2SupercompNone || hdr.supercompression_scheme == kKtx2SupercompZstd) {
        const auto next_total = core::CheckedAdd(total_uncompressed, lvl.uncompressed_byte_length);
        if (!next_total || *next_total > kMaxKtx2TotalUncompressedBytes) return false;
        total_uncompressed = *next_total;
        if (layout.channels != 0u) {
            u64 expected_bytes = 0u;
            if (!Ktx2ExpectedLevelBytes(hdr, level_index, layout.channels, expected_bytes) ||
                lvl.uncompressed_byte_length != expected_bytes ||
                (hdr.supercompression_scheme == kKtx2SupercompNone && lvl.byte_length != expected_bytes)) {
                return false;
            }
        }
    }
    return true;
}

[[nodiscard]] bool ValidateKtx2LevelNonOverlap(const std::vector<DecodedKTX2Level>& levels) {
    if (levels.size() <= 1u) return true;
    std::vector<std::pair<u64, u64>> spans;
    spans.reserve(levels.size());
    for (const auto& lvl : levels) {
        const auto end = core::CheckedAdd(lvl.byte_offset, lvl.byte_length);
        if (!end) return false;
        spans.emplace_back(lvl.byte_offset, *end);
    }
    std::ranges::sort(spans);
    for (usize i = 1u; i < spans.size(); ++i) {
        if (spans[i].first < spans[i - 1u].second) return false;
    }
    return true;
}

[[nodiscard]] bool ParseKtx2Levels(ByteSpan raw, DecodedKTX2Header& hdr, KTX2UncompressedLayout layout) {
    const u32 level_entries = std::max(1u, hdr.level_count);
    if (level_entries > (raw.size() - kKtx2HeaderBytes) / kKtx2LevelEntryBytes) return false;
    const usize level_table_end = kKtx2HeaderBytes + static_cast<usize>(level_entries) * kKtx2LevelEntryBytes;

    hdr.levels.reserve(level_entries);
    u64 total_uncompressed = 0u;
    for (u32 i = 0; i < level_entries; ++i) {
        const usize off = kKtx2HeaderBytes + static_cast<usize>(i) * kKtx2LevelEntryBytes;
        const DecodedKTX2Level lvl{
            core::LoadLe<u64>(raw.data() + off),
            core::LoadLe<u64>(raw.data() + off + 8u),
            core::LoadLe<u64>(raw.data() + off + 16u),
        };
        if (!ValidateKtx2LevelEntry(hdr, i, layout, lvl, level_table_end, raw.size(), total_uncompressed)) {
            return false;
        }
        hdr.levels.push_back(lvl);
    }
    return ValidateKtx2LevelNonOverlap(hdr.levels);
}

[[nodiscard]] bool DecodeColorLevel(ByteSpan slice, KTX2UncompressedLayout layout, bool compressed, usize pixels,
                                    std::vector<byte>& out) {
    const bool native_rgba = layout.channels == kRgbaChannels && !layout.bgr;
    if (!compressed) {
        if (native_rgba)
            out.assign(slice.begin(), slice.end());
        else
            ExpandKtx2Rgba8(slice, pixels, layout, out);
        return true;
    }

    const usize expected = pixels * layout.channels;
    auto inflated = io::ZstdDecompress(slice, expected);
    if (!inflated || inflated->size() != expected) return false;
    if (native_rgba)
        out = std::move(*inflated);
    else
        ExpandKtx2Rgba8(*inflated, pixels, layout, out);
    return true;
}

[[nodiscard]] bool DecodeColorLevels(ByteSpan raw, DecodedKTX2Header& hdr, KTX2UncompressedLayout layout) {
    // Preserve opaque containers for the format registry. Only single 2D surfaces have CPU pixels.
    if (layout.channels == 0u || hdr.pixel_depth != 0u || hdr.layer_count != 0u || hdr.face_count > 1u) return true;
    const bool compressed = hdr.supercompression_scheme == kKtx2SupercompZstd;
    if (!compressed && hdr.supercompression_scheme != kKtx2SupercompNone) return true;
    Ktx2Transform transform;
    if (!ReadKtx2Transform(raw, hdr, transform)) return false;
    hdr.source_rg = layout.channels == 2u && transform.swizzle[kRgbaBlueChannelIdx] == kRgbaBlueChannelIdx;
    hdr.additional_mips.reserve(hdr.levels.size() - 1u);
    for (u32 lvl_idx = 0u; lvl_idx < hdr.levels.size(); ++lvl_idx) {
        const auto& lvl = hdr.levels[lvl_idx];
        const ByteSpan slice = raw.subspan(static_cast<usize>(lvl.byte_offset), static_cast<usize>(lvl.byte_length));
        const u32 width = std::max(1u, hdr.pixel_width >> lvl_idx);
        const u32 height = std::max(1u, hdr.pixel_height >> lvl_idx);
        auto& pixels = lvl_idx == 0u ? hdr.rgba8_level0 : hdr.additional_mips.emplace_back(width, height).rgba8;
        if (!DecodeColorLevel(slice, layout, compressed, static_cast<usize>(width) * height, pixels)) return false;
        ApplyKtx2Transform(pixels, width, height, transform);
    }
    return true;
}
} // namespace

Expected<DecodedKTX2Header, AssetError> DecodeKtx2Levels(ByteSpan raw) {
    static constexpr u8 kKtx2Magic[kKtx2MagicBytes] = {0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32,
                                                       0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};
    if (raw.size() < kKtx2HeaderBytes || std::memcmp(raw.data(), kKtx2Magic, kKtx2MagicBytes) != 0) {
        return std::unexpected(AssetError::DecodeFailed);
    }

    auto read_u32 = [&](usize off) noexcept -> u32 { return core::LoadLe<u32>(raw.data() + off); };

    DecodedKTX2Header hdr{};
    hdr.vk_format = read_u32(kHdrVkFormatOff);
    hdr.type_size = read_u32(kHdrTypeSizeOff);
    hdr.pixel_width = read_u32(kHdrWidthOff);
    hdr.pixel_height = read_u32(kHdrHeightOff);
    hdr.pixel_depth = read_u32(kHdrDepthOff);
    hdr.layer_count = read_u32(kHdrLayerCountOff);
    hdr.face_count = read_u32(kHdrFaceCountOff);
    hdr.level_count = read_u32(kHdrLevelCountOff);
    hdr.supercompression_scheme = read_u32(kHdrSupercompOff);

    if (!ValidateKtx2Header(hdr)) {
        return std::unexpected(AssetError::DecodeFailed);
    }
    const KTX2UncompressedLayout layout = Ktx2UncompressedLayout(hdr.vk_format);
    if (!ParseKtx2Levels(raw, hdr, layout) || !DecodeColorLevels(raw, hdr, layout)) {
        return std::unexpected(AssetError::DecodeFailed);
    }

    return hdr;
}

} // namespace core::detail
