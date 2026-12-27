#pragma once

// [bof3:story.characters] Player character field-party program catalog (PLCHAR).

#include <bof3/assets/schema/types.hpp>
#include <bof3/story/story_registry.hpp>
#include <bof3/systems/party/personal_actions.hpp>

#include <array>

namespace bof3::story {

using ::core::Opt;
using ::core::StrView;
using ::core::u32;
using ::core::usize;

inline constexpr usize kPlCharMemberCount = 3u;
inline constexpr usize kPlCharProgramCount = 19u;

struct PlCharProgram {
    u32 id = 0u;
    StrView name{};
    std::array<CharacterForm, kPlCharMemberCount> members{};

    [[nodiscard]] FieldTurnProfile RouteProfileForSlot(usize slot) const noexcept {
        if (slot >= kPlCharMemberCount) {
            return {};
        }
        return PersonalActionRules::RouteProfile(members[slot]);
    }

    [[nodiscard]] PersonalActionProfile ActionProfileForSlot(usize slot) const noexcept {
        if (slot >= kPlCharMemberCount) {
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

void RegisterAllPlCharPrograms(ProgramRegistry<PlCharProgram>& registry);
[[nodiscard]] Opt<u32> FindPlCharProgramId(const ProgramRegistry<PlCharProgram>& registry,
                                           std::array<CharacterForm, kPlCharMemberCount> members) noexcept;

} // namespace bof3::story
