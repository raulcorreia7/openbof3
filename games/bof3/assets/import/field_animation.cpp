#include "field_animation.hpp"

#include <bof3/assets/formats/script.hpp>

#include <algorithm>
#include <exception>

namespace bof3::assets::import {
namespace {

using bof3::assets::formats::ScriptSection;
using bof3::assets::formats::SpriteAnimation;

constexpr u16 kMaxStepDelay = 128u;
constexpr usize kMaxAnimationBytes = 65536u;

bool ValidClip(const SpriteAnimation& before, const SpriteAnimation& after) noexcept {
    if (before.frames != after.frames || before.padding != after.padding || before.steps.size() != after.steps.size())
        return false;
    for (usize i = 0; i < before.steps.size(); ++i) {
        const auto a = before.steps[i];
        const auto b = after.steps[i];
        if (a.delay == b.delay && a.target == b.target) continue;
        // A zero delay holds for 256 ticks. Jumps and one-past frame references must stay intact.
        if (a.delay >= kMaxStepDelay || b.delay >= kMaxStepDelay || a.target >= before.frames.size() ||
            b.target >= before.frames.size())
            return false;
    }
    return true;
}

bool ValidSection(const ScriptSection& before, const ScriptSection& after) noexcept {
    if (before.slots != after.slots || before.records.size() != after.records.size()) return false;
    for (usize i = 0; i < before.records.size(); ++i) {
        const auto& a = before.records[i];
        const auto& b = after.records[i];
        if (a.has_value() != b.has_value() || (a && !ValidClip(*a, *b))) return false;
    }
    return true;
}

} // namespace

bool ValidFieldAnimation(std::span<const byte> original, std::span<const byte> candidate) noexcept {
    if (original.size() != candidate.size() || original.empty() || original.size() > kMaxAnimationBytes) return false;
    try {
        // The decoder enforces canonical offsets. Preserving aliases and every record size fixes the directories.
        const auto before = bof3::assets::formats::ParseScript(original);
        const auto after = bof3::assets::formats::ParseScript(candidate);
        return std::ranges::equal(before.Sections(), after.Sections(), ValidSection);
    } catch (const std::exception&) {
        return false;
    }
}

} // namespace bof3::assets::import
