#pragma once

// [bof3:story.characters] Field party preset catalog (PLCHAR).

#include <bof3/assets/schema/types.hpp>
#include <bof3/story/registry.hpp>
#include <bof3/systems/party/personal_actions.hpp>

#include <array>
#include <vector>

namespace bof3::story {

using ::core::Opt;
using ::core::StrView;
using ::core::u32;
using ::core::usize;

inline constexpr usize kPartyGroupSlots = 3u;
inline constexpr usize kFieldPartyPresetCount = 19u;

struct FieldPartyPreset {
    u32 id = 0u;
    Str name{};
    std::vector<CharacterForm> members = std::vector<CharacterForm>(kPartyGroupSlots, CharacterForm::None);

    [[nodiscard]] FieldTurnProfile RouteProfileForSlot(usize slot) const noexcept {
        if (slot >= members.size()) {
            return {};
        }
        return PersonalActionRules::RouteProfile(members[slot]);
    }

    [[nodiscard]] PersonalActionProfile ActionProfileForSlot(usize slot) const noexcept {
        if (slot >= members.size()) {
            return {};
        }
        return PersonalActionRules::ActionProfile(members[slot]);
    }

    [[nodiscard]] constexpr usize ActiveMemberCount() const noexcept {
        usize count = 0u;
        for (const auto form : members) {
            if (form != CharacterForm::None) {
                ++count;
            }
        }
        return count;
    }
};

void RegisterFieldPartyPresets(ProgramRegistry<FieldPartyPreset>& registry);
[[nodiscard]] Opt<u32> FindFieldPartyPresetId(const ProgramRegistry<FieldPartyPreset>& registry,
                                              ::core::Span<const CharacterForm> members) noexcept;

} // namespace bof3::story
