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

    [[nodiscard]] bool valid() const noexcept {
        return input.valid() && menu.valid() && field.valid() && story.valid() && combat.valid();
    }

    // One inventory composed from each domain for registry setup, tick binding, shutdown and disc fixtures.
    [[nodiscard]] auto resources(this auto& self) noexcept {
        return std::tuple_cat(self.menu.resources(), self.field.resources(), self.story.resources(),
                              self.combat.resources());
    }

    void visit(this auto& self, auto&& use) {
        std::apply([&](auto&... members) { (use(members), ...); }, self.resources());
    }

    static void for_each_resource(auto&& use) {
        SessionControls bindings{};
        bindings.visit([&]<typename T>(T*) { use.template operator()<std::remove_const_t<T>>(); });
    }
};

} // namespace bof3
