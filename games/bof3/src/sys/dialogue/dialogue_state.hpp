#pragma once

#include <bof3/dialogue.hpp>
#include <bof3/scenario_state.hpp>
#include <bof3/types.hpp>

#include "../flags.hpp"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace bof3 {

// Per-world binding from typed dialogue keys to authoritative scenario state.
// Numeric keys address stock FlagStore bits and ScenarioState variable slots;
// named keys are distinct sorting bool/i64 values that never collide with numeric addresses.
class DialogueState {
public:
    // Named entries in sorted key order; portable snapshot/enumeration view.
    struct NamedFlag {
        std::string key{};
        bool value{};
        [[nodiscard]] bool operator==(const NamedFlag&) const = default;
    };

    struct NamedVariable {
        std::string key{};
        i64 value{};
        [[nodiscard]] bool operator==(const NamedVariable&) const = default;
    };

    DialogueState(ScenarioState& scenario, FlagStore& flags, u32 stock_flags) noexcept;
    DialogueState(const DialogueState&) = delete;
    DialogueState& operator=(const DialogueState&) = delete;
    DialogueState(DialogueState&&) = delete;
    DialogueState& operator=(DialogueState&&) = delete;

    // Scheduled registration. Numeric addresses are rejected here; existing
    // named values keep their state.
    bool register_flag(std::string_view key);
    bool register_variable(std::string_view key);
    void register_story(const DialogueStory& story);

    // Text resolution is borrowed for context() calls; user must outlive the runner.
    void set_text_resolver(DialogueContext::ResolveText resolver, void* user = nullptr) noexcept;
    // The returned callbacks borrow this per-world object; it must outlive the
    // runner that receives the context.
    [[nodiscard]] DialogueContext context(std::string_view locale = {}) noexcept;

    [[nodiscard]] bool read_flag(std::string_view key, bool& out) const noexcept;
    [[nodiscard]] bool read_variable(std::string_view key, i64& out) const noexcept;
    [[nodiscard]] bool read_chapter(i64& out) const noexcept;

    // Applies every write or none across stock flags, stock variables, chapter
    // and named values. Named keys must already be registered.
    bool commit(std::span<const DialogueWrite> writes) noexcept;

    [[nodiscard]] std::span<const NamedFlag> named_flags() const noexcept { return named_flags_; }
    [[nodiscard]] std::span<const NamedVariable> named_variables() const noexcept { return named_variables_; }

private:
    enum class KeyKind : u8 { Invalid, Stock, Named };

    [[nodiscard]] static KeyKind classify_key(std::string_view key, u64& index) noexcept;
    [[nodiscard]] NamedFlag* find_named_flag(std::string_view key) noexcept;
    [[nodiscard]] const NamedFlag* find_named_flag(std::string_view key) const noexcept;
    [[nodiscard]] NamedVariable* find_named_variable(std::string_view key) noexcept;
    [[nodiscard]] const NamedVariable* find_named_variable(std::string_view key) const noexcept;
    [[nodiscard]] bool valid_stock_flag(u64 index) const noexcept;
    [[nodiscard]] bool plan_commit(std::span<const DialogueWrite> writes, usize& flag_words) const noexcept;
    void apply_commit(std::span<const DialogueWrite> writes) noexcept;

    ScenarioState* scenario_;
    FlagStore* flags_;
    u32 stock_flags_;
    DialogueContext::ResolveText text_resolver_{};
    void* text_resolver_user_{};
    std::vector<NamedFlag> named_flags_;
    std::vector<NamedVariable> named_variables_;
};

} // namespace bof3
