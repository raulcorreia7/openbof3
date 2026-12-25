#pragma once

// Per-world Luau mod option state: validated snapshots of mod-declared UI controls,
// current values, dependency visibility, and edits routed through the borrowed host.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/mod_data.hpp>
#include <engine/sim/mod_profile.hpp>

#include <vector>

namespace sim {

using core::Expected;
using core::i32;
using core::Span;
using core::Str;
using core::StrView;
using core::u64;
using core::u8;
using core::usize;

class LuauHost;

struct ModOptionRow {
    Str mod_id;
    LuauOption option;
    i32 value = 0;
};

// Owns option snapshots so menus stay independent of Luau script reloads. The host is
// borrowed and must outlive the active resource; callbacks stay inside LuauHost.
class ModOptions {
public:
    // Snapshots every pack's options, validates ids, hierarchy and value schemas, then
    // activates each editable option with restored or initial values. Restored values no
    // longer valid for a row fall back to that row's validated initial. Actions are not fired.
    [[nodiscard]] static Expected<ModOptions, LuauError> Build(LuauHost& host, Span<const Str> pack_ids,
                                                               Span<const ModSetting> restored = {});

    ModOptions(ModOptions&& other) noexcept;
    ModOptions& operator=(ModOptions&& other) noexcept;
    ModOptions(const ModOptions&) = delete;
    ModOptions& operator=(const ModOptions&) = delete;

    [[nodiscard]] Span<const ModOptionRow> Rows() const noexcept { return m_rows; }
    // Monotonic count of applied editable value changes.
    [[nodiscard]] u64 Revision() const noexcept { return m_revision; }

    // Visibility follows each row's parent page chain and visible_when source value.
    [[nodiscard]] bool Visible(usize index) const noexcept;

    // Validates and applies an edit through LuauHost::activate_option. Updates the
    // stored value only after the host accepts the edit and any callback succeeds.
    // Actions invoke on_press and return its result without storing a value.
    [[nodiscard]] Expected<Str, LuauError> Change(usize index, i32 value);

    // Merges editable row values into settings keyed by (mod_id, id) in expected O(n),
    // preserving unrelated entries in order and never leaving duplicate keys.
    void MergeSettings(std::vector<ModSetting>& settings) const;

private:
    static constexpr usize kNone = ~usize{0};

    struct Link {
        usize parent = kNone;
        usize visible_source = kNone;
    };

    ModOptions() = default;
    Expected<void, LuauError> AppendPack(LuauHost& host, StrView pack_id);
    Expected<void, LuauError> SortOrder();
    void RecomputeVisibility() noexcept;

    LuauHost* m_host = nullptr;
    u64 m_revision = 0;
    std::vector<ModOptionRow> m_rows;
    std::vector<Link> m_links;
    std::vector<u8> m_visible;
    std::vector<usize> m_order;
};

} // namespace sim
