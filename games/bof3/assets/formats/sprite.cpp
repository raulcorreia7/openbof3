#include <bof3/assets/formats/sprite.hpp>
#include <engine/core/scalars.hpp>

#include "wire.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <utility>

namespace bof3::assets::formats {
namespace {

using namespace wire;

constexpr u32 kLzssFlagSentinel = 0x100u;
constexpr u32 kLzssOffsetHiBit = 0x100u;
constexpr u32 kLzssOffsetLoMask = 0xFFu;
constexpr u32 kLzssOffsetHiShift = 4u;
constexpr u32 kLzssLengthShift = 8u;
constexpr u32 kLzssLengthMask = 0x0Fu;
constexpr u32 kLzssMinMatch = 3u;
constexpr usize kLzssHeaderBytes = 4u;
constexpr usize kLzssWindowSize = 512u;
constexpr u32 kLzssWindowMask = 511u;
constexpr u64 kLzssInitialCursor = 494u;
constexpr u64 kLzssMaxOutputPerByte = 9u;
constexpr u64 kLzssOutputRoundBias = 8u;
constexpr u32 kSheetStoragePacked = 1u;
constexpr u32 kSheetStorageLzss = 2u;
constexpr usize kSheetTypeOffset = 4u;
constexpr usize kSheetHeaderBytes = 8u;
constexpr u64 kPackedPixelsPerGroup = 6u;
constexpr u64 kPackedGroupRoundBias = 5u;
constexpr u64 kPackedGroupBytes = 4u;
constexpr usize kPackedPixelsPerHalfword = 3u;
constexpr u32 kPackedPixelBits = 5u;
constexpr u16 kPackedPixelMask = 31u;
constexpr u32 kSpriteSectionHeaderBytes = 16u;
constexpr u32 kSpriteMultiSectionOffset = 12u;
constexpr u32 kSpriteOffsetWidth = 4u;
constexpr usize kSpritePaletteBytes = kSpritePaletteColorCount * sizeof(u16);
constexpr usize kSpritePartCount = 4u;
constexpr usize kSpritePartClips = 2u;
constexpr usize kSpritePartRecords = 3u;
constexpr usize kSpriteRecordBytes = 3u;

void Check(bool valid) {
    if (!valid) throw std::runtime_error("invalid sprite table or record");
}

// Section and sheet tables use relative offsets in strictly increasing order.
std::vector<Bytes> Split(Bytes bytes, u32 width) {
    auto offset = [&](usize pos) { return width == 2 ? Read16(bytes, pos) : Read32(bytes, pos); };
    auto first = offset(0);
    Check(first > 0 && first % width == 0 && first < bytes.size());
    std::vector<Bytes> parts;
    for (usize i = 0; i < first; i += width) {
        auto start = offset(i);
        auto end = i + width < first ? offset(i + width) : bytes.size();
        Check(start < end && end <= bytes.size());
        parts.push_back(bytes.subspan(start, end - start));
    }
    return parts;
}

// Token layout and ring bounds for both validation and expansion.
template <class Literal, class Copy> void ScanLzss(Bytes body, u64 count, Literal literal, Copy copy) {
    Check(Read32(body, 0) == count);
    usize at = kLzssHeaderBytes;
    u64 written = 0;
    u32 flags = 0;
    while (written < count) {
        if (flags <= 1) flags = kLzssFlagSentinel | Octet(body, at++);
        if (flags & 1) {
            Check(at < body.size());
            literal(std::to_integer<u8>(body[at++]), written);
            ++written;
        } else {
            auto ref = Read16(body, at);
            at += 2;
            const u32 start = (ref & kLzssOffsetLoMask) | ((ref >> kLzssOffsetHiShift) & kLzssOffsetHiBit);
            const u32 length = kLzssMinMatch + ((ref >> kLzssLengthShift) & kLzssLengthMask);
            // A wrapped ring index only lowers the position, so the first copied byte bounds every byte of the run.
            Check(start < kLzssInitialCursor + written && length <= count - written);
            copy(start, length, written);
            written += length;
        }
        flags >>= 1;
    }
}

void CheckLzss(Bytes body, u64 count) {
    ScanLzss(body, count, [](u8, u64) {}, [](u32, u32, u64) {});
}

std::vector<u8> LzssPixels(Bytes body, u64 count) {
    // Each compressed byte after the header yields at most nine output bytes.
    Check(body.size() >= kLzssHeaderBytes + (count + kLzssOutputRoundBias) / kLzssMaxOutputPerByte &&
          Read32(body, 0) == count);
    std::vector<u8> pixels(static_cast<usize>(count));
    std::array<u8, kLzssWindowSize> window{};
    ScanLzss(
        body, count,
        [&](u8 value, u64 at) {
            window[(kLzssInitialCursor + at) & kLzssWindowMask] = value;
            pixels[static_cast<usize>(at)] = value;
        },
        [&](u32 start, u32 length, u64 at) {
            for (u32 i = 0; i < length; ++i) {
                const u8 value = window[(start + i) & kLzssWindowMask];
                window[(kLzssInitialCursor + at + i) & kLzssWindowMask] = value;
                pixels[static_cast<usize>(at + i)] = value;
            }
        });
    return pixels;
}

SpriteSheet Sheet(Bytes bytes) {
    auto w = Read16(bytes, 0);
    auto h = Read16(bytes, 2);
    auto type = Read32(bytes, kSheetTypeOffset);
    auto body = bytes.subspan(kSheetHeaderBytes);
    auto count = u64{w} * h * 2;
    Check(count != 0);
    if (type == kSheetStorageLzss)
        CheckLzss(body, count);
    else
        Check(body.size() >= (type == kSheetStoragePacked
                                  ? (count + kPackedGroupRoundBias) / kPackedPixelsPerGroup * kPackedGroupBytes
                                  : count));
    return {w, h, type, {body.begin(), body.end()}};
}

void ReadAnimations(Bytes bytes, SpriteSection& result) {
    auto first = Read16(bytes, 0);
    Check(first > 0 && first % 2 == 0 && first < bytes.size());
    std::vector<usize> starts;
    for (u32 i = 0; i < first; i += 2) {
        auto start = Read16(bytes, i);
        Check(start >= first && start < bytes.size());
        starts.push_back(start);
    }
    std::ranges::sort(starts);
    starts.erase(std::ranges::unique(starts).begin(), starts.end());
    for (u32 i = 0; i < first; i += 2) {
        auto slot = std::ranges::lower_bound(starts, Read16(bytes, i)) - starts.begin();
        result.animation_slots.push_back(static_cast<u16>(slot));
    }
    starts.push_back(bytes.size());
    for (usize i = 1; i < starts.size(); ++i)
        result.animations.push_back(ParseAnimation(bytes.subspan(starts[i - 1], starts[i] - starts[i - 1])).clip);
}

SpriteSection Section(Bytes bytes) {
    Check(Read32(bytes, 0) == kSpriteSectionHeaderBytes);
    auto parts = Split(bytes, kSpriteOffsetWidth);
    SpriteSection result;
    for (auto image : Split(parts[0], kSpriteOffsetWidth)) result.sheets.push_back(Sheet(image));
    for (auto colors : Split(parts[1], kSpriteOffsetWidth)) {
        Check(colors.size() == kSpritePaletteBytes);
        auto& palette = result.palettes.emplace_back();
        for (u32 i = 0; i < palette.size(); ++i) palette[i] = Read16(colors, 2 * i);
    }
    ReadAnimations(parts[kSpritePartClips], result);

    auto records = parts[kSpritePartRecords];
    auto used = records.size();
    while (used && records[used - 1] == std::byte{}) --used;
    usize pos = 0;
    for (; pos < used && records.size() - pos >= kSpriteRecordBytes; pos += kSpriteRecordBytes) {
        auto image = Octet(records, pos);
        auto clip = Octet(records, pos + 1);
        auto mirror = Octet(records, pos + 2);
        if (image >= result.sheets.size() || clip >= result.animation_slots.size() || mirror > 1) break;
        result.records.push_back({image, clip, mirror});
    }
    result.tail.assign(records.begin() + pos, records.end());
    return result;
}

template <class Parts, class Write> void Table(Buffer& out, const Parts& parts, u32 width, Write write) {
    auto start = out.size();
    out.resize(start + parts.size() * width);
    auto cursor = start;
    for (const auto& part : parts) {
        auto offset = out.size() - start;
        for (u32 i = 0; i < width; ++i) out[cursor++] = static_cast<std::byte>(offset >> (wire::kBitsPerByte * i));
        write(out, part);
    }
}

void WriteSection(Buffer& out, const SpriteSection& section) {
    std::array<Buffer, kSpritePartCount> parts;
    Table(parts[0], section.sheets, kSpriteOffsetWidth, [](Buffer& bytes, const SpriteSheet& image) {
        Put16(bytes, image.width_words);
        Put16(bytes, image.height);
        Put32(bytes, image.storage);
        Append(bytes, image.body);
    });
    Table(parts[1], section.palettes, kSpriteOffsetWidth, [](Buffer& bytes, const auto& colors) {
        for (auto word : colors) Put16(bytes, word);
    });
    Buffer clips;
    std::vector<u16> offsets;
    for (const auto& clip : section.animations) {
        offsets.push_back(static_cast<u16>(section.animation_slots.size() * 2 + clips.size()));
        Append(clips, EncodeAnimation({clip}));
    }
    for (auto slot : section.animation_slots) Put16(parts[kSpritePartClips], offsets[slot]);
    Append(parts[kSpritePartClips], clips);
    for (auto r : section.records)
        parts[kSpritePartRecords].insert(parts[kSpritePartRecords].end(),
                                         {std::byte{r.sheet}, std::byte{r.animation}, std::byte{r.mirror}});
    Append(parts[kSpritePartRecords], section.tail);
    Table(out, parts, kSpriteOffsetWidth, [](Buffer& bytes, const Buffer& part) { Append(bytes, part); });
}

} // namespace

std::vector<u8> DecodeSpriteSheet(const SpriteSheet& sheet) {
    const u64 total = u64{sheet.width_words} * 2 * sheet.height;
    Check(total != 0 && total <= std::numeric_limits<usize>::max());
    const auto count = static_cast<usize>(total);
    if (sheet.storage == kSheetStoragePacked) {
        Check(sheet.body.size() >= (total + kPackedGroupRoundBias) / kPackedPixelsPerGroup * kPackedGroupBytes);
        std::vector<u8> pixels(count);
        for (usize i = 0, at = 0; i < count; i += kPackedPixelsPerHalfword, at += 2) {
            const u16 word = std::to_integer<u16>(sheet.body[at]) |
                             (u16{std::to_integer<u8>(sheet.body[at + 1])} << wire::kBitsPerByte);
            pixels[i] = static_cast<u8>(word & kPackedPixelMask);
            if (i + 1 < count) pixels[i + 1] = static_cast<u8>((word >> kPackedPixelBits) & kPackedPixelMask);
            if (i + 2 < count) pixels[i + 2] = static_cast<u8>((word >> (2 * kPackedPixelBits)) & kPackedPixelMask);
        }
        return pixels;
    }
    Check(sheet.storage == kSheetStorageLzss);
    return LzssPixels(sheet.body, total);
}

SpriteData ParseSprite(wire::Bytes payload) {
    SpriteData data;
    if (wire::Read32(payload, 0) == kSpriteMultiSectionOffset) {
        for (auto bytes : Split(payload, kSpriteOffsetWidth)) data.m_sections.push_back(Section(bytes));
    } else {
        data.m_sections.push_back(Section(payload));
    }
    return data;
}

wire::Buffer EncodeSprite(const SpriteData& sprite) {
    wire::Buffer out;
    if (sprite.Sections().size() == 1)
        WriteSection(out, sprite.Sections().front());
    else
        Table(out, sprite.Sections(), kSpriteOffsetWidth, WriteSection);
    return out;
}

} // namespace bof3::assets::formats
