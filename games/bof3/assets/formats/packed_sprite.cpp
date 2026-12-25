#include <bof3/assets/formats/packed_sprite.hpp>
#include <engine/core/scalars.hpp>

#include "wire.hpp"

#include <utility>

namespace bof3::assets::formats {
namespace {

using namespace wire;

constexpr u16 kSpriteHeaderMarker = 0xFFFFu;
constexpr usize kSpriteHeaderMarkerOffset = 4u;
constexpr usize kSpriteHeaderBytes = 6u;
constexpr u32 kMaxSpriteRamBytes = 0x200000u;
constexpr u8 kSpriteEndMarker = 0xFFu;
constexpr u8 kLiteralControlFlag = 16u;
constexpr u8 kLiteralLengthMask = 31u;
constexpr u32 kLiteralBaseSize = 32u;
constexpr u32 kLiteralExtendedThreshold = 16u;
constexpr u8 kBackrefDistanceHiMask = 0xE0u;
constexpr u32 kBackrefDistanceHiShift = 3u;
constexpr u32 kBackrefDistanceBase = 2048u;
constexpr u8 kBackrefLengthMask = 15u;
constexpr u32 kBackrefMinSize = 3u;
constexpr u32 kBackrefExtendedThreshold = 18u;

u8 Take(Bytes& input) {
    if (input.empty()) throw std::runtime_error("truncated sprite stream");
    auto value = std::to_integer<u8>(input.front());
    input = input.subspan(1);
    return value;
}

SpriteRun ReadRun(Bytes& input) {
    SpriteRun run{Take(input), 0, 0};
    if (run.control & kLiteralControlFlag) {
        run.size = kLiteralBaseSize - (run.control & kLiteralLengthMask);
        if (run.size == kLiteralExtendedThreshold) run.size += Take(input);
    } else {
        run.distance =
            kBackrefDistanceBase - (((run.control & kBackrefDistanceHiMask) << kBackrefDistanceHiShift) | Take(input));
        run.size = kBackrefMinSize + (run.control & kBackrefLengthMask);
        if (run.size == kBackrefExtendedThreshold) run.size += Take(input);
    }
    return run;
}

} // namespace

PackedSprite::PackedSprite(SpriteData sprite) : m_sprite(std::move(sprite)) {}

PackedSprite ParsePackedSprite(wire::Bytes input) {
    auto size = wire::Read32(input, 0);
    if (wire::Read16(input, kSpriteHeaderMarkerOffset) != kSpriteHeaderMarker || !size || size > kMaxSpriteRamBytes)
        throw std::runtime_error("invalid sprite stream marker or RAM size");
    input = input.subspan(kSpriteHeaderBytes);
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
            if (run.size >= kLiteralExtendedThreshold)
                out.push_back(static_cast<std::byte>(run.size - kLiteralExtendedThreshold));
            wire::Append(out, wire::Bytes(raw).subspan(pos, run.size));
        } else {
            out.push_back(static_cast<std::byte>(kBackrefDistanceBase - run.distance));
            if (run.size >= kBackrefExtendedThreshold)
                out.push_back(static_cast<std::byte>(run.size - kBackrefExtendedThreshold));
        }
        pos += run.size;
    }
    out.push_back(std::byte{kSpriteEndMarker});
    wire::Append(out, sprite.m_tail);
    return out;
}

} // namespace bof3::assets::formats
