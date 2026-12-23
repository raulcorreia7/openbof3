#pragma once

#include <bof3/dialogue.hpp>
#include <bof3/scenario_state.hpp>
#include <bof3/types.hpp>

#include "../story/flags.hpp"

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
    bool RegisterFlag(std::string_view key);
    bool RegisterVariable(std::string_view key);
    void RegisterStory(const DialogueStory& story);

    // Text resolution is borrowed for context() calls; user must outlive the runner.
    void SetTextResolver(DialogueContext::ResolveText resolver, void* user = nullptr) noexcept;
    // The returned callbacks borrow this per-world object; it must outlive the
    // runner that receives the context.
    [[nodiscard]] DialogueContext Context(std::string_view locale = {}) noexcept;

    [[nodiscard]] bool ReadFlag(std::string_view key, bool& out) const noexcept;
    [[nodiscard]] bool ReadVariable(std::string_view key, i64& out) const noexcept;
    [[nodiscard]] bool ReadChapter(i64& out) const noexcept;

    // Applies every write or none across stock flags, stock variables, chapter
    // and named values. Named keys must already be registered.
    bool Commit(std::span<const DialogueWrite> writes) noexcept;

    [[nodiscard]] std::span<const NamedFlag> NamedFlags() const noexcept { return m_named_flags; }
    [[nodiscard]] std::span<const NamedVariable> NamedVariables() const noexcept { return m_named_variables; }

private:
    enum class KeyKind : u8 { Invalid, Stock, Named };

    [[nodiscard]] static KeyKind ClassifyKey(std::string_view key, u64& index) noexcept;
    [[nodiscard]] NamedFlag* FindNamedFlag(std::string_view key) noexcept;
    [[nodiscard]] const NamedFlag* FindNamedFlag(std::string_view key) const noexcept;
    [[nodiscard]] NamedVariable* FindNamedVariable(std::string_view key) noexcept;
    [[nodiscard]] const NamedVariable* FindNamedVariable(std::string_view key) const noexcept;
    [[nodiscard]] bool ValidStockFlag(u64 index) const noexcept;
    [[nodiscard]] bool PlanWrite(const DialogueWrite& write, usize& flag_words) const noexcept;
    [[nodiscard]] bool PlanCommit(std::span<const DialogueWrite> writes, usize& flag_words) const noexcept;
    void ApplyCommit(std::span<const DialogueWrite> writes) noexcept;

    ScenarioState* m_scenario;
    FlagStore* m_flags;
    u32 m_stock_flags;
    DialogueContext::ResolveText m_text_resolver{};
    void* m_text_resolver_user{};
    std::vector<NamedFlag> m_named_flags;
    std::vector<NamedVariable> m_named_variables;
};

} // namespace bof3
