#pragma once

#include <bof3/combat_bindings.hpp>
#include <bof3/field_bindings.hpp>
#include <bof3/menu_bindings.hpp>
#include <bof3/repeat_binding.hpp>
#include <bof3/story_bindings.hpp>

#include <tuple>
#include <type_traits>

namespace bof3 {

// Borrow only the domains a handler needs. Keep input polling and the actor
// component store separate from the per-world resources.
struct SessionControls {
    RepeatBinding input;
    MenuBindings menu;
    FieldBindings field;
    StoryBindings story;
    CombatBindings combat;

    [[nodiscard]] bool Valid() const noexcept {
        return input.Valid() && menu.Valid() && field.Valid() && story.Valid() && combat.Valid();
    }

    // One inventory composed from each domain for registry setup, tick binding, shutdown and disc fixtures.
    [[nodiscard]] auto Resources(this auto& self) noexcept {
        return std::tuple_cat(self.menu.Resources(), self.field.Resources(), self.story.Resources(),
                              self.combat.Resources());
    }

    void Visit(this auto& self, auto&& use) {
        std::apply([&](auto&... members) { (use(members), ...); }, self.Resources());
    }

    static void ForEachResource(auto&& use) {
        SessionControls bindings{};
        bindings.Visit([&]<typename T>(T*) { use.template operator()<std::remove_const_t<T>>(); });
    }
};

} // namespace bof3
