#pragma once

// Per-world Luau mod option state: validated snapshots of mod-declared UI controls,
// current values, dependency visibility, and edits routed through the borrowed host.

#include <engine/sim/mod_data.hpp>
#include <engine/sim/mod_profile.hpp>
#include <foundation/base/strings.hpp>
#include <foundation/base/types.hpp>

#include <vector>

namespace engine::sim {

using namespace foundation::types;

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
    [[nodiscard]] static Expected<ModOptions, LuauError> build(LuauHost& host, Span<const Str> pack_ids,
                                                               Span<const ModSetting> restored = {});

    ModOptions(ModOptions&& other) noexcept;
    ModOptions& operator=(ModOptions&& other) noexcept;
    ModOptions(const ModOptions&) = delete;
    ModOptions& operator=(const ModOptions&) = delete;

    [[nodiscard]] Span<const ModOptionRow> rows() const noexcept { return rows_; }
    // Monotonic count of applied editable value changes.
    [[nodiscard]] u64 revision() const noexcept { return revision_; }

    // Visibility follows each row's parent page chain and visible_when source value.
    [[nodiscard]] bool visible(usize index) const noexcept;

    // Validates and applies an edit through LuauHost::activate_option. Updates the
    // stored value only after the host accepts the edit and any callback succeeds.
    // Actions invoke on_press and return its result without storing a value.
    [[nodiscard]] Expected<Str, LuauError> change(usize index, i32 value);

    // Merges editable row values into settings keyed by (mod_id, id) in expected O(n),
    // preserving unrelated entries in order and never leaving duplicate keys.
    void merge_settings(std::vector<ModSetting>& settings) const;

private:
    static constexpr usize kNone = ~usize{0};

    struct Link {
        usize parent = kNone;
        usize visible_source = kNone;
    };

    ModOptions() = default;
    Expected<void, LuauError> append_pack(LuauHost& host, StrView pack_id);
    Expected<void, LuauError> sort_order();
    void recompute_visibility() noexcept;

    LuauHost* host_ = nullptr;
    u64 revision_ = 0;
    std::vector<ModOptionRow> rows_;
    std::vector<Link> links_;
    std::vector<u8> visible_;
    std::vector<usize> order_;
};

} // namespace engine::sim
