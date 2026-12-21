#include <content/retail/sprite.hpp>

#include "wire/wire.hpp"

#include <algorithm>
#include <utility>

namespace content::retail {
namespace {

using namespace wire;

void check(bool valid) {
    if (!valid) throw std::runtime_error("invalid sprite table or record");
}

// Section and sheet tables use relative offsets in strictly increasing order.
std::vector<Bytes> split(Bytes bytes, unsigned width) {
    auto offset = [&](std::size_t pos) { return width == 2 ? u16(bytes, pos) : u32(bytes, pos); };
    auto first = offset(0);
    check(first > 0 && first % width == 0 && first < bytes.size());
    std::vector<Bytes> parts;
    for (std::size_t i = 0; i < first; i += width) {
        auto start = offset(i);
        auto end = i + width < first ? offset(i + width) : bytes.size();
        check(start < end && end <= bytes.size());
        parts.push_back(bytes.subspan(start, end - start));
    }
    return parts;
}

// Check token bounds and defined ring positions without expanding the packed sheet.
void check_lzss(Bytes body, std::uint64_t count) {
    check(u32(body, 0) == count);
    std::size_t at = 4;
    std::uint64_t written = 0;
    unsigned flags = 0;
    while (written < count) {
        if (flags <= 1) flags = 0x100 | octet(body, at++);
        if (flags & 1) {
            check(at++ < body.size());
            ++written;
        } else {
            auto ref = u16(body, at);
            at += 2;
            unsigned start = (ref & 255) | ((ref >> 4) & 0x100);
            unsigned length = 3 + ((ref >> 8) & 15);
            for (unsigned j = 0; j < length; ++j) check((start + j) % 512 < 494 + written + j);
            written += length;
        }
        flags >>= 1;
    }
}

SpriteSheet sheet(Bytes bytes) {
    auto w = u16(bytes, 0);
    auto h = u16(bytes, 2);
    auto type = u32(bytes, 4);
    auto body = bytes.subspan(8);
    auto count = std::uint64_t{w} * h * 2;
    check(count != 0);
    if (type == 2)
        check_lzss(body, count);
    else
        check(body.size() >= (type == 1 ? (count + 5) / 6 * 4 : count));
    return {w, h, type, {body.begin(), body.end()}};
}

void read_animations(Bytes bytes, SpriteSection& result) {
    auto first = u16(bytes, 0);
    check(first > 0 && first % 2 == 0 && first < bytes.size());
    std::vector<std::size_t> starts;
    for (unsigned i = 0; i < first; i += 2) {
        auto start = u16(bytes, i);
        check(start >= first && start < bytes.size());
        starts.push_back(start);
    }
    std::ranges::sort(starts);
    starts.erase(std::ranges::unique(starts).begin(), starts.end());
    for (unsigned i = 0; i < first; i += 2) {
        auto slot = std::ranges::lower_bound(starts, u16(bytes, i)) - starts.begin();
        result.animation_slots.push_back(static_cast<std::uint16_t>(slot));
    }
    starts.push_back(bytes.size());
    for (std::size_t i = 1; i < starts.size(); ++i)
        result.animations.push_back(parse_animation(bytes.subspan(starts[i - 1], starts[i] - starts[i - 1])).clip);
}

SpriteSection section(Bytes bytes) {
    check(u32(bytes, 0) == 16);
    auto parts = split(bytes, 4);
    SpriteSection result;
    for (auto image : split(parts[0], 4)) result.sheets.push_back(sheet(image));
    for (auto colors : split(parts[1], 4)) {
        check(colors.size() == 64);
        auto& palette = result.palettes.emplace_back();
        for (unsigned i = 0; i < palette.size(); ++i) palette[i] = u16(colors, 2 * i);
    }
    read_animations(parts[2], result);

    auto records = parts[3];
    auto used = records.size();
    while (used && records[used - 1] == std::byte{}) --used;
    std::size_t pos = 0;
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

template <class Parts, class Write> void table(Buffer& out, const Parts& parts, unsigned width, Write write) {
    auto start = out.size();
    out.resize(start + parts.size() * width);
    auto cursor = start;
    for (const auto& part : parts) {
        auto offset = out.size() - start;
        for (unsigned i = 0; i < width; ++i) out[cursor++] = static_cast<std::byte>(offset >> (8 * i));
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
    std::vector<std::uint16_t> offsets;
    for (const auto& clip : section.animations) {
        offsets.push_back(static_cast<std::uint16_t>(section.animation_slots.size() * 2 + clips.size()));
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

SpriteData parse_sprite(wire::Bytes payload) {
    SpriteData data;
    if (wire::u32(payload, 0) == 12) {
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
