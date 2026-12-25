#pragma once

// UI-independent navigation controller for ModOptions rows: paged active pages,
// Select-to-Edit drafts, submenu pages, and stable selection across rebuilds.

#include <engine/core/math.hpp>
#include <engine/core/menu_edit.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/mod_options.hpp>

#include <vector>

namespace client {

using core::i32;
using core::Opt;
using core::Str;
using core::StrView;
using core::u64;
using core::usize;
using sim::LuauError;
using sim::LuauOptionKind;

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
    // Monotonic identity assigned by ModMenuSystem when the page is rebuilt.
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

inline constexpr usize kDefaultModMenuPageSize = 8u;

class ModMenuSystem {
public:
    explicit ModMenuSystem(usize page_size = kDefaultModMenuPageSize) noexcept;

    [[nodiscard]] usize PageSize() const noexcept { return m_page_size; }
    void SetPageSize(usize rows) noexcept;

    // Snapshot of the active page containing the current selection. No pointers into
    // ModOptions are retained; a missing selection key falls back to the first row.
    [[nodiscard]] ModMenuPage Page(const sim::ModOptions& options) const;
    // Prepared page retained while controller, option rows, and page size are unchanged.
    [[nodiscard]] const ModMenuPage& PageView(const sim::ModOptions& options) const;
    // Forces the next page_view() to rebuild (open/close/reload invalidation).
    void InvalidatePage() noexcept;
    [[nodiscard]] Opt<ModMenuRow> Selected(const sim::ModOptions& options) const;

    // Vertical arrows: select the next/previous visible row in the active page. Locked while editing.
    [[nodiscard]] ModMenuResult MoveVertical(const sim::ModOptions& options, i32 delta);

    // Horizontal arrows: adjust the active draft only while editing; Browse is a no-op.
    [[nodiscard]] ModMenuResult AdjustHorizontal(sim::ModOptions& options, i32 delta);

    // Confirm: enter edit, commit, run action, or open a mod/submenu page.
    [[nodiscard]] ModMenuResult Confirm(sim::ModOptions& options);

    // Back/Cancel: discard draft first, then pop page, then request close at root.
    [[nodiscard]] ModMenuResult back(const sim::ModOptions& options);

    [[nodiscard]] bool IsEditing() const noexcept { return m_edit.IsEditing(); }
    void Reset() noexcept;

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
        const sim::ModOptions* owner{};
        const sim::ModOptionRow* rows{};
        usize count{};
        u64 revision{};

        bool operator==(const OptionsWatch&) const noexcept = default;
    };

    [[nodiscard]] PageModel BuildModel(const sim::ModOptions& options) const;
    [[nodiscard]] PageLocation LocatePage(const sim::ModOptions& options, const std::vector<Str>& mods) const;
    void DescendFrames(const sim::ModOptions& options, PageLocation& location, usize start) const;
    void LocateMultiMod(const sim::ModOptions& options, const std::vector<Str>& mods, PageLocation& location) const;
    static void AppendRootRows(const std::vector<Str>& mods, PageModel& model);
    void AppendOptionRows(const sim::ModOptions& options, const PageLocation& location, PageModel& model) const;
    [[nodiscard]] bool EditingDraft(const sim::ModOptionRow& row, i32& draft) const;
    [[nodiscard]] usize ResolveCursor(const PageModel& model) const noexcept;
    [[nodiscard]] ModMenuPage BuildPage(const sim::ModOptions& options) const;
    [[nodiscard]] usize EditingIndex(const PageModel& model) const noexcept;
    void SyncEdit(const sim::ModOptions& options, const PageModel& model);
    [[nodiscard]] PageModel Prepare(const sim::ModOptions& options);
    [[nodiscard]] ModMenuResult CommitEdit(sim::ModOptions& options, const PageModel& model);
    [[nodiscard]] ModMenuResult ActivateRow(sim::ModOptions& options, const PageModel& model, const ModMenuRow& row);
    [[nodiscard]] static ModMenuResult InvokeAction(sim::ModOptions& options, usize option_index);
    void ClearEditState() noexcept;
    [[nodiscard]] static usize FindOptionIndex(const PageModel& model, StrView key) noexcept;
    const Str& SelectionForDepth(usize depth) const noexcept;
    void SetSelectionForDepth(usize depth, Str key);

    usize m_page_size = kDefaultModMenuPageSize;
    std::vector<PageFrame> m_frames;
    Str m_root_selection;
    core::MenuEditSystem m_edit;
    std::vector<Str> m_edit_keys;
    Str m_editing_key;
    mutable ModMenuPage m_page_cache;
    mutable OptionsWatch m_watch;
    mutable u64 m_page_revision = 0;
    mutable bool m_page_valid = false;
};

} // namespace client
