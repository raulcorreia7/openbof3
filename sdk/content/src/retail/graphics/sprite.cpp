#include <content/retail/sprite.hpp>
#include <foundation/base/scalars.hpp>

#include "../wire/wire.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <utility>

namespace content::retail {
namespace {

using namespace wire;

constexpr u32 kLzssFlagSentinel = 0x100u;
constexpr u32 kLzssOffsetHiBit = 0x100u;

void check(bool valid) {
    if (!valid) throw std::runtime_error("invalid sprite table or record");
}

// Section and sheet tables use relative offsets in strictly increasing order.
std::vector<Bytes> split(Bytes bytes, u32 width) {
    auto offset = [&](usize pos) { return width == 2 ? read16(bytes, pos) : read32(bytes, pos); };
    auto first = offset(0);
    check(first > 0 && first % width == 0 && first < bytes.size());
    std::vector<Bytes> parts;
    for (usize i = 0; i < first; i += width) {
        auto start = offset(i);
        auto end = i + width < first ? offset(i + width) : bytes.size();
        check(start < end && end <= bytes.size());
        parts.push_back(bytes.subspan(start, end - start));
    }
    return parts;
}

// Token layout and ring bounds for both validation and expansion.
template <class Literal, class Copy> void scan_lzss(Bytes body, u64 count, Literal literal, Copy copy) {
    check(read32(body, 0) == count);
    usize at = 4;
    u64 written = 0;
    u32 flags = 0;
    while (written < count) {
        if (flags <= 1) flags = kLzssFlagSentinel | octet(body, at++);
        if (flags & 1) {
            check(at < body.size());
            literal(std::to_integer<u8>(body[at++]), written);
            ++written;
        } else {
            auto ref = read16(body, at);
            at += 2;
            const u32 start = (ref & 255) | ((ref >> 4) & kLzssOffsetHiBit);
            const u32 length = 3 + ((ref >> 8) & 15);
            // A wrapped ring index only lowers the position, so the first copied byte bounds every byte of the run.
            check(start < 494 + written && length <= count - written);
            copy(start, length, written);
            written += length;
        }
        flags >>= 1;
    }
}

void check_lzss(Bytes body, u64 count) {
    scan_lzss(body, count, [](u8, u64) {}, [](u32, u32, u64) {});
}

std::vector<u8> lzss_pixels(Bytes body, u64 count) {
    // Each compressed byte after the header yields at most nine output bytes.
    check(body.size() >= 4 + (count + 8) / 9 && read32(body, 0) == count);
    std::vector<u8> pixels(static_cast<usize>(count));
    std::array<u8, 512> window{};
    scan_lzss(
        body, count,
        [&](u8 value, u64 at) {
            window[(494 + at) & 511u] = value;
            pixels[static_cast<usize>(at)] = value;
        },
        [&](u32 start, u32 length, u64 at) {
            for (u32 i = 0; i < length; ++i) {
                const u8 value = window[(start + i) & 511u];
                window[(494 + at + i) & 511u] = value;
                pixels[static_cast<usize>(at + i)] = value;
            }
        });
    return pixels;
}

SpriteSheet sheet(Bytes bytes) {
    auto w = read16(bytes, 0);
    auto h = read16(bytes, 2);
    auto type = read32(bytes, 4);
    auto body = bytes.subspan(8);
    auto count = u64{w} * h * 2;
    check(count != 0);
    if (type == 2)
        check_lzss(body, count);
    else
        check(body.size() >= (type == 1 ? (count + 5) / 6 * 4 : count));
    return {w, h, type, {body.begin(), body.end()}};
}

void read_animations(Bytes bytes, SpriteSection& result) {
    auto first = read16(bytes, 0);
    check(first > 0 && first % 2 == 0 && first < bytes.size());
    std::vector<usize> starts;
    for (u32 i = 0; i < first; i += 2) {
        auto start = read16(bytes, i);
        check(start >= first && start < bytes.size());
        starts.push_back(start);
    }
    std::ranges::sort(starts);
    starts.erase(std::ranges::unique(starts).begin(), starts.end());
    for (u32 i = 0; i < first; i += 2) {
        auto slot = std::ranges::lower_bound(starts, read16(bytes, i)) - starts.begin();
        result.animation_slots.push_back(static_cast<u16>(slot));
    }
    starts.push_back(bytes.size());
    for (usize i = 1; i < starts.size(); ++i)
        result.animations.push_back(parse_animation(bytes.subspan(starts[i - 1], starts[i] - starts[i - 1])).clip);
}

SpriteSection section(Bytes bytes) {
    check(read32(bytes, 0) == 16);
    auto parts = split(bytes, 4);
    SpriteSection result;
    for (auto image : split(parts[0], 4)) result.sheets.push_back(sheet(image));
    for (auto colors : split(parts[1], 4)) {
        check(colors.size() == 64);
        auto& palette = result.palettes.emplace_back();
        for (u32 i = 0; i < palette.size(); ++i) palette[i] = read16(colors, 2 * i);
    }
    read_animations(parts[2], result);

    auto records = parts[3];
    auto used = records.size();
    while (used && records[used - 1] == std::byte{}) --used;
    usize pos = 0;
    for (; pos < used && records.size() - pos >= 3; pos += 3) {
        auto image = octet(records, pos);
        auto clip = octet(records, pos + 1);
        auto mirror = octet(records, pos + 2);
        if (image >= result.sheets.size() || clip >= result.animation_slots.size() || mirror > 1) break;
        result.records.push_back({image, clip, mirror});
    }
    result.tail.assign(records.begin() + pos, records.end());
    return result;
}

template <class Parts, class Write> void table(Buffer& out, const Parts& parts, u32 width, Write write) {
    auto start = out.size();
    out.resize(start + parts.size() * width);
    auto cursor = start;
    for (const auto& part : parts) {
        auto offset = out.size() - start;
        for (u32 i = 0; i < width; ++i) out[cursor++] = static_cast<std::byte>(offset >> (8 * i));
        write(out, part);
    }
}

void write_section(Buffer& out, const SpriteSection& section) {
    std::array<Buffer, 4> parts;
    table(parts[0], section.sheets, 4, [](Buffer& bytes, const SpriteSheet& image) {
        put16(bytes, image.width_words);
        put16(bytes, image.height);
        put32(bytes, image.storage);
        append(bytes, image.body);
    });
    table(parts[1], section.palettes, 4, [](Buffer& bytes, const auto& colors) {
        for (auto word : colors) put16(bytes, word);
    });
    Buffer clips;
    std::vector<u16> offsets;
    for (const auto& clip : section.animations) {
        offsets.push_back(static_cast<u16>(section.animation_slots.size() * 2 + clips.size()));
        append(clips, encode_animation({clip}));
    }
    for (auto slot : section.animation_slots) put16(parts[2], offsets[slot]);
    append(parts[2], clips);
    for (auto r : section.records)
        parts[3].insert(parts[3].end(), {std::byte{r.sheet}, std::byte{r.animation}, std::byte{r.mirror}});
    append(parts[3], section.tail);
    table(out, parts, 4, [](Buffer& bytes, const Buffer& part) { append(bytes, part); });
}

} // namespace

std::vector<u8> decode_sprite_sheet(const SpriteSheet& sheet) {
    const u64 total = u64{sheet.width_words} * 2 * sheet.height;
    check(total != 0 && total <= std::numeric_limits<usize>::max());
    const auto count = static_cast<usize>(total);
    if (sheet.storage == 1) {
        check(sheet.body.size() >= (total + 5) / 6 * 4);
        std::vector<u8> pixels(count);
        for (usize i = 0, at = 0; i < count; i += 3, at += 2) {
            const u16 word = std::to_integer<u16>(sheet.body[at]) | (u16{std::to_integer<u8>(sheet.body[at + 1])} << 8);
            pixels[i] = static_cast<u8>(word & 31u);
            if (i + 1 < count) pixels[i + 1] = static_cast<u8>((word >> 5) & 31u);
            if (i + 2 < count) pixels[i + 2] = static_cast<u8>((word >> 10) & 31u);
        }
        return pixels;
    }
    check(sheet.storage == 2);
    return lzss_pixels(sheet.body, total);
}

SpriteData parse_sprite(wire::Bytes payload) {
    SpriteData data;
    if (wire::read32(payload, 0) == 12) {
        for (auto bytes : split(payload, 4)) data.sections_.push_back(section(bytes));
    } else {
        data.sections_.push_back(section(payload));
    }
    return data;
}

wire::Buffer encode_sprite(const SpriteData& sprite) {
    wire::Buffer out;
    if (sprite.sections().size() == 1)
        write_section(out, sprite.sections().front());
    else
        table(out, sprite.sections(), 4, write_section);
    return out;
}

} // namespace content::retail
