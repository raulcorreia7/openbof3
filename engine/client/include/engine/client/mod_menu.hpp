#pragma once

// UI-independent navigation controller for ModOptions rows: paged active pages,
// Select-to-Edit drafts, submenu pages, and stable selection across rebuilds.

#include <engine/core/menu_edit.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/mod_options.hpp>

#include <vector>

namespace engine::client {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrView;
using engine::sim::LuauError;
using engine::sim::LuauOptionKind;

struct ModMenuRow {
    Str id; // Stable "mod_id.option_id" identity across rebuilds.
    Str mod_id;
    Str label;
    Str value_label; // Current choice/On-Off/number text, or "< draft >" while editing.
    i32 value = 0;
    i32 draft_value = 0;
    LuauOptionKind kind{};
    usize option_index = 0; // Index into ModOptions::rows() for this snapshot.
    bool selected = false;
    bool editable = false;
    bool page = false;
    bool editing = false;
};

struct ModMenuPage {
    Str title;
    usize page_index = 0;
    usize page_count = 0;
    usize total_rows = 0;
    usize cursor = 0; // Index into the active page's full visible-row list.
    bool editing = false;
    bool can_back = false;
    // Monotonic identity assigned by ModMenuController when the page is rebuilt.
    // Cached views compare this instead of rescanning row text every draw.
    u64 revision = 0;
    std::vector<ModMenuRow> rows;
};

struct ModMenuResult {
    Str message;
    Opt<LuauError> error;
    bool changed = false;
    bool editing = false;
    bool entered_edit = false;
    bool committed = false;
    bool invoked = false;
    bool page_changed = false;
    bool close_requested = false;
};

class ModMenuController {
public:
    explicit ModMenuController(usize page_size = 8) noexcept;

    [[nodiscard]] usize page_size() const noexcept { return page_size_; }
    void set_page_size(usize rows) noexcept;

    // Snapshot of the active page containing the current selection. No pointers into
    // ModOptions are retained; a missing selection key falls back to the first row.
    [[nodiscard]] ModMenuPage page(const engine::sim::ModOptions& options) const;
    // Prepared page retained while controller, option rows, and page size are unchanged.
    [[nodiscard]] const ModMenuPage& page_view(const engine::sim::ModOptions& options) const;
    // Forces the next page_view() to rebuild (open/close/reload invalidation).
    void invalidate_page() noexcept;
    [[nodiscard]] Opt<ModMenuRow> selected(const engine::sim::ModOptions& options) const;

    // Vertical arrows: select the next/previous visible row in the active page. Locked while editing.
    [[nodiscard]] ModMenuResult move_vertical(const engine::sim::ModOptions& options, i32 delta);

    // Horizontal arrows: adjust the active draft only while editing; Browse is a no-op.
    [[nodiscard]] ModMenuResult adjust_horizontal(engine::sim::ModOptions& options, i32 delta);

    // Confirm: enter edit, commit, run action, or open a mod/submenu page.
    [[nodiscard]] ModMenuResult confirm(engine::sim::ModOptions& options);

    // Back/Cancel: discard draft first, then pop page, then request close at root.
    [[nodiscard]] ModMenuResult back(const engine::sim::ModOptions& options);

    [[nodiscard]] bool is_editing() const noexcept { return edit_.is_editing(); }
    void reset() noexcept;

private:
    struct PageFrame {
        Str mod_id;
        Str page_id; // Empty for a mod root; option id for a submenu/section page.
        Str selected_row_id;
    };

    struct PageModel {
        Str title;
        std::vector<ModMenuRow> rows;
        usize depth = 0;
        usize cursor = 0;
    };

    struct PageLocation {
        Str title;
        Str mod_id;
        Str page_id;
        usize depth = 0;
        bool synthetic_mods = false;
    };

    struct OptionsWatch {
        const engine::sim::ModOptions* owner{};
        const engine::sim::ModOptionRow* rows{};
        usize count{};
        u64 revision{};

        bool operator==(const OptionsWatch&) const noexcept = default;
    };

    [[nodiscard]] PageModel build_model(const engine::sim::ModOptions& options) const;
    [[nodiscard]] PageLocation locate_page(const engine::sim::ModOptions& options, const std::vector<Str>& mods) const;
    void descend_frames(const engine::sim::ModOptions& options, PageLocation& location, usize start) const;
    void locate_multi_mod(const engine::sim::ModOptions& options, const std::vector<Str>& mods,
                          PageLocation& location) const;
    static void append_root_rows(const std::vector<Str>& mods, PageModel& model);
    void append_option_rows(const engine::sim::ModOptions& options, const PageLocation& location,
                            PageModel& model) const;
    [[nodiscard]] bool editing_draft(const engine::sim::ModOptionRow& row, i32& draft) const;
    [[nodiscard]] usize resolve_cursor(const PageModel& model) const noexcept;
    [[nodiscard]] ModMenuPage build_page(const engine::sim::ModOptions& options) const;
    [[nodiscard]] usize editing_index(const PageModel& model) const noexcept;
    void sync_edit(const engine::sim::ModOptions& options, const PageModel& model);
    [[nodiscard]] PageModel prepare(const engine::sim::ModOptions& options);
    [[nodiscard]] ModMenuResult commit_edit(engine::sim::ModOptions& options, const PageModel& model);
    [[nodiscard]] ModMenuResult activate_row(engine::sim::ModOptions& options, const PageModel& model,
                                             const ModMenuRow& row);
    [[nodiscard]] static ModMenuResult invoke_action(engine::sim::ModOptions& options, usize option_index);
    void clear_edit_state() noexcept;
    [[nodiscard]] static usize find_option_index(const PageModel& model, StrView key) noexcept;
    const Str& selection_for_depth(usize depth) const noexcept;
    void set_selection_for_depth(usize depth, Str key);

    usize page_size_ = 8;
    std::vector<PageFrame> frames_;
    Str root_selection_;
    engine::core::SelectToEditController edit_;
    std::vector<Str> edit_keys_;
    Str editing_key_;
    mutable ModMenuPage page_cache_;
    mutable OptionsWatch watch_;
    mutable u64 page_revision_ = 0;
    mutable bool page_valid_ = false;
};

} // namespace engine::client
