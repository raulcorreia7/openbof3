#include <bof3/content/retail/packed_sprite.hpp>
#include <engine/base/scalars.hpp>

#include "../wire/wire.hpp"

#include <utility>

namespace bof3::retail {
namespace {

using namespace wire;

constexpr u16 kSpriteHeaderMarker = 0xFFFFu;
constexpr u32 kMaxSpriteRamBytes = 0x200000u;
constexpr u8 kSpriteEndMarker = 0xFFu;
constexpr u8 kBackrefDistanceHiMask = 0xE0u;

u8 Take(Bytes& input) {
    if (input.empty()) throw std::runtime_error("truncated sprite stream");
    auto value = std::to_integer<u8>(input.front());
    input = input.subspan(1);
    return value;
}

SpriteRun ReadRun(Bytes& input) {
    SpriteRun run{Take(input), 0, 0};
    if (run.control & 16) {
        run.size = 32 - (run.control & 31);
        if (run.size == 16) run.size += Take(input);
    } else {
        run.distance = 2048 - (((run.control & kBackrefDistanceHiMask) << 3) | Take(input));
        run.size = 3 + (run.control & 15);
        if (run.size == 18) run.size += Take(input);
    }
    return run;
}

} // namespace

PackedSprite::PackedSprite(SpriteData sprite) : m_sprite(std::move(sprite)) {}

PackedSprite ParsePackedSprite(wire::Bytes input) {
    auto size = wire::Read32(input, 0);
    if (wire::Read16(input, 4) != kSpriteHeaderMarker || !size || size > kMaxSpriteRamBytes)
        throw std::runtime_error("invalid sprite stream marker or RAM size");
    input = input.subspan(6);
    wire::Buffer raw;
    raw.reserve(size);
    std::vector<SpriteRun> runs;
    while (!input.empty() && input.front() != std::byte{kSpriteEndMarker}) {
        auto run = ReadRun(input);
        if (run.size > size - raw.size() || run.distance > raw.size())
            throw std::runtime_error("invalid sprite run length or distance");
        if (run.distance == 0) {
            if (run.size > input.size()) throw std::runtime_error("short sprite literal");
            wire::Append(raw, input.first(run.size));
            input = input.subspan(run.size);
        } else {
            for (u32 i = 0; i < run.size; ++i) raw.push_back(raw[raw.size() - run.distance]);
        }
        runs.push_back(run);
    }
    if (raw.size() != size || Take(input) != kSpriteEndMarker) throw std::runtime_error("invalid sprite stream end");
    PackedSprite packed(ParseSprite(raw));
    packed.m_runs = std::move(runs);
    packed.m_tail.assign(input.begin(), input.end());
    return packed;
}

wire::Buffer EncodePackedSprite(const PackedSprite& sprite) {
    auto raw = EncodeSprite(sprite.m_sprite);
    wire::Buffer out;
    wire::Put32(out, static_cast<u32>(raw.size()));
    wire::Put16(out, kSpriteHeaderMarker);
    usize pos = 0;
    for (auto run : sprite.m_runs) {
        out.push_back(std::byte{run.control});
        if (run.distance == 0) {
            if (run.size >= 16) out.push_back(static_cast<std::byte>(run.size - 16));
            wire::Append(out, wire::Bytes(raw).subspan(pos, run.size));
        } else {
            out.push_back(static_cast<std::byte>(2048 - run.distance));
            if (run.size >= 18) out.push_back(static_cast<std::byte>(run.size - 18));
        }
        pos += run.size;
    }
    out.push_back(std::byte{kSpriteEndMarker});
    wire::Append(out, sprite.m_tail);
    return out;
}

} // namespace bof3::retail
