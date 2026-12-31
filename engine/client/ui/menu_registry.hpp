#pragma once

// Declarative menu registry, contributor contracts, deferred-group page builder,
// and version-cached search index.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <functional>
#include <initializer_list>
#include <vector>

namespace client::updater {
class ModStoreService;
} // namespace client::updater

namespace client::ui {

class PageBuilder;
class PageRegistry;
struct MenuContext;

inline constexpr core::i32 kScorePageBase = 5;
inline constexpr core::i32 kScoreSettingBase = 10;
inline constexpr core::i32 kScoreContributionBase = 15;
inline constexpr core::i32 kScoreTitleToken = 120;
inline constexpr core::i32 kScoreSynonymToken = 70;
inline constexpr core::i32 kScoreIdToken = 50;
inline constexpr core::i32 kScoreHelpToken = 25;
inline constexpr core::i32 kScorePathToken = 15;
inline constexpr core::i32 kScoreExactTitle = 1000;
inline constexpr core::i32 kScoreTitlePrefix = 300;

enum class PageLayoutKind : core::u8 {
    List = 0,
    Grid,
    Search,
    Reader,
    Setup,
    Custom,
};

enum class MenuRowKind : core::u8 {
    Value = 0,
    Action,
    Expander,
    Link,
    Header,
};

struct MenuRow {
    MenuRowKind kind = MenuRowKind::Action;
    core::Str id{};
    core::Str label{};
    core::Str help{};
    std::vector<core::Str> badges{};
    core::i32 min_value = 0;
    core::i32 max_value = 1;
    core::i32 step = 1;
    bool has_hard_bounds = false;
    core::i32 hard_min = 0;
    core::i32 hard_max = 1;
    bool slider = false;
    bool toggle = false;
    bool expanded = false;
    bool visible = true;
    bool enabled = true;
    bool advanced = false;
    std::function<core::i32()> get{};
    std::function<void(core::i32)> set{};
    std::vector<core::Str> options{};
    std::function<core::Str(core::i32)> format_value{};
    std::function<core::Str()> detail{};
    std::function<void()> run{};
    std::function<void()> secondary_run{};
    core::Str secondary_label{};
    core::Str confirm{};
    core::Str setting_id{};
    core::Str link_page{};

    [[nodiscard]] bool Focusable() const noexcept { return visible && kind != MenuRowKind::Header; }

    [[nodiscard]] bool IsToggle() const noexcept { return kind == MenuRowKind::Value && toggle; }

    [[nodiscard]] bool IsEditableValue() const noexcept {
        return kind == MenuRowKind::Value && !toggle && static_cast<bool>(get) && static_cast<bool>(set);
    }

    [[nodiscard]] bool IsLink() const noexcept { return kind == MenuRowKind::Link || !link_page.empty(); }

    [[nodiscard]] constexpr core::i32 HardMin() const noexcept { return has_hard_bounds ? hard_min : min_value; }

    [[nodiscard]] constexpr core::i32 HardMax() const noexcept { return has_hard_bounds ? hard_max : max_value; }

    [[nodiscard]] core::StrView StableId() const noexcept {
        if (!id.empty()) return id;
        if (!setting_id.empty()) return setting_id;
        return label;
    }
};

// Narrow host callbacks used by menu pages and contributors without exposing internal UI state.
class IMenuHost {
public:
    virtual ~IMenuHost() = default;

    virtual void Navigate(core::StrView page_id, core::StrView focus_row = {}) = 0;
    virtual void Back() = 0;
    virtual void Close() = 0;
    virtual void Toast(core::StrView message, bool error = false) = 0;
    virtual void Confirm(core::StrView text, std::function<void()> on_confirm) = 0;
    virtual void ApplySetting(core::StrView setting_id) = 0;
    virtual void MarkModified(core::StrView setting_id, bool modified) = 0;
    virtual void ShowRestartNotice(core::StrView setting_id) = 0;
    virtual void Search(core::StrView query) = 0;
};

// Pure extension contract for features and screens that contribute tabs, pages, or rows.
class IMenuContributor {
public:
    virtual ~IMenuContributor() = default;

    [[nodiscard]] virtual core::StrView Id() const noexcept = 0;
    virtual void Contribute(MenuContext& context, PageRegistry& registry) = 0;
};

// Optional searchable item emitted by a decoupled setting/item source for a page.
struct SearchableItem {
    core::Str id{};
    core::Str row_id{};
    core::Str title{};
    core::Str help{};
    core::Str synonyms{};
    core::Str terms{};
    core::i32 base_score = kScoreSettingBase;
};

struct MenuContext {
    IMenuHost* host = nullptr;
    client::updater::ModStoreService* mod_store = nullptr;
    core::Str page_id{};
    core::Str search_query{};
    core::Str mod_store_category{};
    core::Str mod_store_search{};
    core::u64 state_revision = 0u;
    core::u64 locale_revision = 0u;
    bool modified_only = false;
    bool collapse_advanced = true;
    bool advanced_open = false;

    std::function<core::Str(core::StrView key, core::StrView fallback)> localize{};
    std::function<core::Opt<MenuRow>(core::StrView setting_id, bool modified_only)> build_setting_row{};
    std::function<void(core::StrView page_id, std::vector<SearchableItem>& out)> collect_search_items{};
    std::function<void(bool)> set_modified_only{};
    std::function<void()> toggle_advanced{};
    std::function<bool(core::StrView, bool)> expander_open{};
    std::function<void(core::StrView, bool)> expander_toggle{};
    std::function<void(core::StrView, core::StrView)> navigate_page{};
};

struct TabSpec {
    core::Str id{};
    core::Str label_key{};
    core::Str title{};
    core::Str help_key{};
    core::Str help{};
    core::Str root_page{};
    core::usize icon_id = 0u;
    core::i32 order = 0;
    core::u32 owner_pack_id = 0u;
    core::u64 generation = 0u;
    std::function<bool(const MenuContext&)> visible{};
};

struct PageSpec {
    core::Str id{};
    core::Str tab_id{};
    core::Str parent_id{};
    core::Str label_key{};
    core::Str title{};
    core::Str help_key{};
    core::Str help{};
    core::Str synonyms{};
    core::Str keywords{};
    PageLayoutKind layout = PageLayoutKind::List;
    core::i32 order = 0;
    core::u32 owner_pack_id = 0u;
    core::u64 generation = 0u;
    bool apply_changes_on_action = true;
    bool advanced_disclosure = false;
    std::function<bool(const MenuContext&)> visible{};
    std::function<void(PageBuilder&, MenuContext&)> build{};
};

struct MenuContribution {
    core::Str id{};
    core::Str page_id{};
    core::Str section_id{};
    core::Str title{};
    core::Str title_key{};
    core::Str help{};
    core::Str help_key{};
    core::Str synonyms{};
    core::Str terms{};
    core::Str owner{};
    core::u32 owner_pack_id = 0u;
    core::u64 generation = 0u;
    core::i32 order = 0;
    core::u64 sequence = 0u;
    std::function<bool(const MenuContext&)> visible{};
    std::function<void(PageBuilder&, MenuContext&)> build{};
};

struct BuiltPage {
    const PageSpec* spec = nullptr;
    std::vector<MenuRow> rows{};
    PageLayoutKind layout = PageLayoutKind::List;
    bool apply_changes_on_action = true;
};

struct SearchHit {
    core::Str page_id{};
    core::Str tab_id{};
    core::Str row_id{};
    core::Str title{};
    core::Str path{};
    core::Str help{};
    core::i32 score = 0;
};

class PageBuilder {
public:
    explicit PageBuilder(MenuContext& context, PageLayoutKind layout = PageLayoutKind::List,
                         bool collapse_advanced = false, const PageRegistry* registry = nullptr);

    [[nodiscard]] std::vector<MenuRow>& Rows() noexcept { return m_rows; }

    [[nodiscard]] const std::vector<MenuRow>& Rows() const noexcept { return m_rows; }

    [[nodiscard]] PageLayoutKind Layout() const noexcept { return m_layout; }

    void SetLayout(PageLayoutKind layout) noexcept { m_layout = layout; }

    void Add(MenuRow row);
    void Header(core::Str label, core::Str id = {});
    void BeginGroup(core::Str title, core::Str id = {});
    void EndGroup();
    bool Setting(core::StrView setting_id);
    void Settings(std::initializer_list<core::StrView> ids);
    void Link(core::Str label, core::Str page_id, std::function<core::Str()> detail = {}, core::Str help = {},
              core::Str badge = {});
    void LinkPage(core::StrView page_id, core::Str label = {}, std::function<core::Str()> detail = {},
                  core::Str badge = {});
    void Action(core::Str label, std::function<void()> run, std::function<core::Str()> detail = {},
                core::Str confirm = {}, core::Str help = {}, core::Str badge = {});
    void Expander(core::Str label, core::Str key, bool default_open, core::Str help = {},
                  std::function<core::Str()> detail = {});
    void Empty(core::Str title, core::Str help = {});
    void Filter(core::Str id, core::Str label, core::Span<const core::StrView> options, std::function<core::i32()> get,
                std::function<void(core::i32)> set, core::Str help = {});
    void ModifiedFilter();
    void FlushAdvanced();

    [[nodiscard]] MenuContext& Context() noexcept { return m_context; }

    [[nodiscard]] const PageRegistry* Registry() const noexcept { return m_registry; }

private:
    void FlushGroup();

    MenuContext& m_context;
    PageLayoutKind m_layout = PageLayoutKind::List;
    bool m_collapse_advanced = false;
    const PageRegistry* m_registry = nullptr;
    std::vector<MenuRow> m_rows{};
    std::vector<MenuRow> m_advanced_rows{};
    core::Str m_pending_group_title{};
    core::Str m_pending_group_id{};
};

class PageRegistry {
public:
    void AddTab(TabSpec spec);
    void AddPage(PageSpec spec);
    void Contribute(MenuContribution contribution);
    void Contribute(MenuContribution contribution, core::u32 owner_pack_id, core::u64 generation);
    core::usize RemoveByOwner(core::u32 owner_pack_id, core::u64 generation);
    void ApplyContributor(IMenuContributor& contributor, MenuContext& context);
    void Clear();

    [[nodiscard]] const TabSpec* FindTab(core::StrView id) const noexcept;
    [[nodiscard]] const PageSpec* FindPage(core::StrView id) const noexcept;
    [[nodiscard]] const MenuContribution* FindContribution(core::StrView id) const noexcept;

    [[nodiscard]] std::vector<const TabSpec*> Tabs(const MenuContext& context) const;
    [[nodiscard]] std::vector<const PageSpec*> Pages(const MenuContext& context) const;
    [[nodiscard]] std::vector<const MenuContribution*> ContributionsFor(core::StrView page_id,
                                                                        const MenuContext& context) const;

    [[nodiscard]] bool AncestorsVisible(core::StrView parent_id, const MenuContext& context) const;
    [[nodiscard]] bool IsPageVisible(const PageSpec& page, const MenuContext& context) const;
    [[nodiscard]] std::vector<core::Str> ParentChain(core::StrView page_id) const;

    [[nodiscard]] static core::Str LocalizedTitle(const PageSpec& page, const MenuContext& context);
    [[nodiscard]] static core::Str LocalizedHelp(const PageSpec& page, const MenuContext& context);
    [[nodiscard]] static core::Str LocalizedTabTitle(const TabSpec& tab, const MenuContext& context);
    [[nodiscard]] static core::Str LocalizedTabHelp(const TabSpec& tab, const MenuContext& context);

    [[nodiscard]] core::Str Breadcrumb(core::StrView page_id, const MenuContext& context, bool include_self) const;
    [[nodiscard]] BuiltPage BuildPage(core::StrView page_id, MenuContext& context) const;
    [[nodiscard]] std::vector<SearchHit> Search(core::StrView query, const MenuContext& context) const;

    [[nodiscard]] core::usize TabCount() const noexcept { return m_tabs.size(); }

    [[nodiscard]] core::usize PageCount() const noexcept { return m_pages.size(); }

    [[nodiscard]] core::usize ContributionCount() const noexcept { return m_contributions.size(); }

    [[nodiscard]] core::u64 Version() const noexcept { return m_version; }

    [[nodiscard]] core::u64 SearchCacheRebuilds() const noexcept { return m_search_cache.rebuilds; }

private:
    struct SearchCacheKey {
        core::u64 registry_version = 0u;
        core::u64 state_revision = 0u;
        core::u64 locale_revision = 0u;
        bool modified_only = false;

        constexpr bool operator==(const SearchCacheKey&) const noexcept = default;
    };

    struct CachedSearchEntry {
        SearchHit hit{};
        core::Str lower_buf{};
        core::u32 title_len = 0u;
        core::u32 help_off = 0u;
        core::u32 help_len = 0u;
        core::u32 id_off = 0u;
        core::u32 id_len = 0u;
        core::u32 path_off = 0u;
        core::u32 path_len = 0u;
        core::u32 synonyms_off = 0u;
        core::u32 synonyms_len = 0u;
        core::u32 terms_off = 0u;
        core::u32 terms_len = 0u;
        core::i32 base_score = 0;
    };

    struct SearchCache {
        SearchCacheKey key{};
        std::vector<CachedSearchEntry> entries{};
        core::Str last_query{};
        std::vector<SearchHit> last_hits{};
        core::u64 rebuilds = 0u;
        bool valid = false;
        bool has_last_query = false;
    };

    void InvalidateSearchCache() noexcept;
    void RebuildSearchCache(const MenuContext& context, const SearchCacheKey& key) const;

    std::vector<TabSpec> m_tabs{};
    std::vector<PageSpec> m_pages{};
    std::vector<MenuContribution> m_contributions{};
    core::u64 m_next_sequence = 0u;
    core::u64 m_version = 0u;
    mutable SearchCache m_search_cache{};
};

struct TabNavEntry {
    core::Str page_id{};
    core::Str focused_row_id{};
    core::f32 scroll_y = 0.0f;
};

class TabNavStack {
public:
    void Push(core::Str page_id, core::Str focused_row_id = {}, core::f32 scroll_y = 0.0f);
    // Pops the top entry when depth > 1, preserving the root page. Returns true if popped.
    bool Back() noexcept;
    void SaveFocus(core::StrView focused_row_id, core::f32 scroll_y);
    [[nodiscard]] const TabNavEntry* Current() const noexcept;
    [[nodiscard]] TabNavEntry* Current() noexcept;
    [[nodiscard]] core::usize Depth() const noexcept { return m_entries.size(); }
    [[nodiscard]] bool Empty() const noexcept { return m_entries.empty(); }
    void Clear() noexcept { m_entries.clear(); }

    // Safely removes any stack entries for `page_id`, popping to the nearest surviving ancestor
    // or falling back to `fallback_page_id` / registry root when the active page is unregistered.
    bool OnPageUnregistered(core::StrView page_id, const PageRegistry* registry = nullptr,
                            core::StrView fallback_page_id = {});

private:
    std::vector<TabNavEntry> m_entries{};
};

// Registers the 6 canonical Enhanced root tabs (`play`, `gameplay`, `display`, `audio`, `controls`,
// `system`), their root pages, and the `system.mods` / `system.mod_store` child routes.
void RegisterEnhancedRootTabs(PageRegistry& registry);

} // namespace client::ui
