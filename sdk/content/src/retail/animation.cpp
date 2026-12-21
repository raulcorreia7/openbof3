#include "wire/animation.hpp"

#include <content/retail/animation.hpp>

#include <utility>

namespace content::retail {
namespace {

using namespace wire;

void check(bool valid) {
    if (!valid) throw std::runtime_error("invalid animation stream");
}

void check_step(SpriteStep step, std::size_t steps, std::size_t frames, ClipSource source) {
    if (step.delay >= 128) {
        check(step.target < steps);
        return;
    }
    // Some US scripts select the word immediately after the frame directory.
    check(step.target < frames || (source == ClipSource::script && step.target == frames));
}

} // namespace

SpriteAnimation wire::read_clip(Bytes bytes, ClipSource source) {
    SpriteAnimation result;
    auto frames = octet(bytes, 0);
    auto steps = octet(bytes, 1);
    std::size_t pos = 2;
    for (unsigned i = 0; i < steps; ++i) {
        auto delay = octet(bytes, pos++);
        auto target = octet(bytes, pos++);
        check_step({delay, target}, steps, frames, source);
        result.steps.push_back({delay, target});
    }
    auto table = pos;
    pos += frames * 2;
    for (unsigned i = 0; i < frames; ++i) {
        check(table + u16(bytes, table + i * 2) == pos);
        auto count = octet(bytes, pos++);
        auto& frame = result.frames.emplace_back();
        for (unsigned j = 0; j < count; ++j, pos += 5) {
            check(bytes.size() - pos >= 5);
            frame.push_back({octet(bytes, pos), static_cast<std::int8_t>(bytes[pos + 1]),
                             static_cast<std::int8_t>(bytes[pos + 2]), octet(bytes, pos + 3), octet(bytes, pos + 4)});
        }
    }
    result.padding.assign(bytes.begin() + pos, bytes.end());
    return result;
}

wire::Buffer wire::write_clip(const SpriteAnimation& clip, ClipSource source) {
    check(clip.frames.size() <= 255 && clip.steps.size() <= 255);
    wire::Buffer out;
    out.push_back(static_cast<std::byte>(clip.frames.size()));
    out.push_back(static_cast<std::byte>(clip.steps.size()));
    for (auto step : clip.steps) {
        check_step(step, clip.steps.size(), clip.frames.size(), source);
        out.insert(out.end(), {std::byte{step.delay}, std::byte{step.target}});
    }
    auto offset = clip.frames.size() * 2;
    for (const auto& frame : clip.frames) {
        check(frame.size() <= 255 && std::in_range<std::uint16_t>(offset));
        wire::put16(out, static_cast<std::uint16_t>(offset));
        offset += 1 + frame.size() * 5;
    }
    for (const auto& frame : clip.frames) {
        out.push_back(static_cast<std::byte>(frame.size()));
        for (auto cell : frame)
            out.insert(out.end(), {std::byte{cell.size_flags}, static_cast<std::byte>(cell.x),
                                   static_cast<std::byte>(cell.y), std::byte{cell.u}, std::byte{cell.v}});
    }
    wire::append(out, clip.padding);
    return out;
}

AnimationStream parse_animation(wire::Bytes bytes) {
    return {wire::read_clip(bytes, wire::ClipSource::sprite)};
}

wire::Buffer encode_animation(const AnimationStream& stream) {
    return wire::write_clip(stream.clip, wire::ClipSource::sprite);
}

} // namespace content::retail
