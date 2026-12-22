#include <content/retail/packed_sprite.hpp>
#include <foundation/base/scalars.hpp>

#include "../wire/wire.hpp"

#include <utility>

namespace content::retail {
namespace {

using namespace wire;

constexpr u16 kSpriteHeaderMarker = 0xFFFFu;
constexpr u32 kMaxSpriteRamBytes = 0x200000u;
constexpr u8 kSpriteEndMarker = 0xFFu;
constexpr u8 kBackrefDistanceHiMask = 0xE0u;

u8 take(Bytes& input) {
    if (input.empty()) throw std::runtime_error("truncated sprite stream");
    auto value = std::to_integer<u8>(input.front());
    input = input.subspan(1);
    return value;
}

SpriteRun read_run(Bytes& input) {
    SpriteRun run{take(input), 0, 0};
    if (run.control & 16) {
        run.size = 32 - (run.control & 31);
        if (run.size == 16) run.size += take(input);
    } else {
        run.distance = 2048 - (((run.control & kBackrefDistanceHiMask) << 3) | take(input));
        run.size = 3 + (run.control & 15);
        if (run.size == 18) run.size += take(input);
    }
    return run;
}

} // namespace

PackedSprite::PackedSprite(SpriteData sprite) : sprite_(std::move(sprite)) {}

PackedSprite parse_packed_sprite(wire::Bytes input) {
    auto size = wire::read32(input, 0);
    if (wire::read16(input, 4) != kSpriteHeaderMarker || !size || size > kMaxSpriteRamBytes)
        throw std::runtime_error("invalid sprite stream marker or RAM size");
    input = input.subspan(6);
    wire::Buffer raw;
    raw.reserve(size);
    std::vector<SpriteRun> runs;
    while (!input.empty() && input.front() != std::byte{kSpriteEndMarker}) {
        auto run = read_run(input);
        if (run.size > size - raw.size() || run.distance > raw.size())
            throw std::runtime_error("invalid sprite run length or distance");
        if (run.distance == 0) {
            if (run.size > input.size()) throw std::runtime_error("short sprite literal");
            wire::append(raw, input.first(run.size));
            input = input.subspan(run.size);
        } else {
            for (u32 i = 0; i < run.size; ++i) raw.push_back(raw[raw.size() - run.distance]);
        }
        runs.push_back(run);
    }
    if (raw.size() != size || take(input) != kSpriteEndMarker) throw std::runtime_error("invalid sprite stream end");
    PackedSprite packed(parse_sprite(raw));
    packed.runs_ = std::move(runs);
    packed.tail_.assign(input.begin(), input.end());
    return packed;
}

wire::Buffer encode_packed_sprite(const PackedSprite& sprite) {
    auto raw = encode_sprite(sprite.sprite_);
    wire::Buffer out;
    wire::put32(out, static_cast<u32>(raw.size()));
    wire::put16(out, kSpriteHeaderMarker);
    usize pos = 0;
    for (auto run : sprite.runs_) {
        out.push_back(std::byte{run.control});
        if (run.distance == 0) {
            if (run.size >= 16) out.push_back(static_cast<std::byte>(run.size - 16));
            wire::append(out, wire::Bytes(raw).subspan(pos, run.size));
        } else {
            out.push_back(static_cast<std::byte>(2048 - run.distance));
            if (run.size >= 18) out.push_back(static_cast<std::byte>(run.size - 18));
        }
        pos += run.size;
    }
    out.push_back(std::byte{kSpriteEndMarker});
    wire::append(out, sprite.tail_);
    return out;
}

} // namespace content::retail
