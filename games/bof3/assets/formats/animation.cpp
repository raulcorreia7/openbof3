#include <bof3/assets/formats/animation.hpp>
#include <engine/core/scalars.hpp>

#include "wire_animation.hpp"

#include <utility>

namespace bof3::assets::formats {
namespace {

using namespace wire;

constexpr u8 kStepJumpDelayFlag = 128;
constexpr usize kMaxByteCount = 255;
constexpr usize kFrameCellBytes = 5;
constexpr usize kCellYOffset = 2;
constexpr usize kCellUOffset = 3;
constexpr usize kCellVOffset = 4;

void Check(bool valid) {
    if (!valid) throw std::runtime_error("invalid animation stream");
}

void CheckStep(SpriteStep step, usize steps, usize frames, ClipSource source) {
    if (step.delay >= kStepJumpDelayFlag) {
        Check(step.target < steps);
        return;
    }
    // Some US scripts select the word immediately after the frame directory.
    Check(step.target < frames || (source == ClipSource::Script && step.target == frames));
}

} // namespace

SpriteAnimation wire::ReadClip(Bytes bytes, ClipSource source) {
    SpriteAnimation result;
    auto frames = Octet(bytes, 0);
    auto steps = Octet(bytes, 1);
    usize pos = 2;
    for (u32 i = 0; i < steps; ++i) {
        auto delay = Octet(bytes, pos++);
        auto target = Octet(bytes, pos++);
        CheckStep({delay, target}, steps, frames, source);
        result.steps.push_back({delay, target});
    }
    auto table = pos;
    pos += frames * 2;
    for (u32 i = 0; i < frames; ++i) {
        Check(table + Read16(bytes, table + i * 2) == pos);
        auto count = Octet(bytes, pos++);
        auto& frame = result.frames.emplace_back();
        for (u32 j = 0; j < count; ++j, pos += kFrameCellBytes) {
            Check(bytes.size() - pos >= kFrameCellBytes);
            frame.push_back({Octet(bytes, pos), static_cast<i8>(bytes[pos + 1]),
                             static_cast<i8>(bytes[pos + kCellYOffset]), Octet(bytes, pos + kCellUOffset),
                             Octet(bytes, pos + kCellVOffset)});
        }
    }
    result.padding.assign(bytes.begin() + pos, bytes.end());
    return result;
}

wire::Buffer wire::WriteClip(const SpriteAnimation& clip, ClipSource source) {
    Check(clip.frames.size() <= kMaxByteCount && clip.steps.size() <= kMaxByteCount);
    wire::Buffer out;
    out.push_back(static_cast<std::byte>(clip.frames.size()));
    out.push_back(static_cast<std::byte>(clip.steps.size()));
    for (auto step : clip.steps) {
        CheckStep(step, clip.steps.size(), clip.frames.size(), source);
        out.insert(out.end(), {std::byte{step.delay}, std::byte{step.target}});
    }
    auto offset = clip.frames.size() * 2;
    for (const auto& frame : clip.frames) {
        Check(frame.size() <= kMaxByteCount && std::in_range<u16>(offset));
        wire::Put16(out, static_cast<u16>(offset));
        offset += 1 + frame.size() * kFrameCellBytes;
    }
    for (const auto& frame : clip.frames) {
        out.push_back(static_cast<std::byte>(frame.size()));
        for (auto cell : frame)
            out.insert(out.end(), {std::byte{cell.size_flags}, static_cast<std::byte>(cell.x),
                                   static_cast<std::byte>(cell.y), std::byte{cell.u}, std::byte{cell.v}});
    }
    wire::Append(out, clip.padding);
    return out;
}

AnimationStream ParseAnimation(wire::Bytes bytes) {
    return {wire::ReadClip(bytes, wire::ClipSource::Sprite)};
}

wire::Buffer EncodeAnimation(const AnimationStream& stream) {
    return wire::WriteClip(stream.clip, wire::ClipSource::Sprite);
}

} // namespace bof3::assets::formats
