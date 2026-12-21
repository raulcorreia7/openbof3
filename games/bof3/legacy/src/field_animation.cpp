#include "field_animation.hpp"

#include <content/retail/script.hpp>

#include <algorithm>
#include <exception>

namespace bof3::legacy {
namespace {

using content::retail::ScriptSection;
using content::retail::SpriteAnimation;

bool valid_clip(const SpriteAnimation& before, const SpriteAnimation& after) noexcept {
    if (before.frames != after.frames || before.padding != after.padding || before.steps.size() != after.steps.size())
        return false;
    for (usize i = 0; i < before.steps.size(); ++i) {
        const auto a = before.steps[i];
        const auto b = after.steps[i];
        if (a.delay == b.delay && a.target == b.target) continue;
        // A zero delay holds for 256 ticks. Jumps and one-past frame references must stay intact.
        if (a.delay >= 128 || b.delay >= 128 || a.target >= before.frames.size() || b.target >= before.frames.size())
            return false;
    }
    return true;
}

bool valid_section(const ScriptSection& before, const ScriptSection& after) noexcept {
    if (before.slots != after.slots || before.records.size() != after.records.size()) return false;
    for (usize i = 0; i < before.records.size(); ++i) {
        const auto& a = before.records[i];
        const auto& b = after.records[i];
        if (a.has_value() != b.has_value() || (a && !valid_clip(*a, *b))) return false;
    }
    return true;
}

} // namespace

bool valid_field_animation(std::span<const byte> original, std::span<const byte> candidate) noexcept {
    if (original.size() != candidate.size() || original.empty() || original.size() > 65536) return false;
    try {
        // The decoder enforces canonical offsets. Preserving aliases and every record size fixes the directories.
        const auto before = content::retail::parse_script(original);
        const auto after = content::retail::parse_script(candidate);
        return std::ranges::equal(before.sections(), after.sections(), valid_section);
    } catch (const std::exception&) {
        return false;
    }
}

} // namespace bof3::legacy
