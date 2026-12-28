#include <engine/client/ui/menu_registry.hpp>
#include <engine/core/strings.hpp>

#include <algorithm>
#include <utility>

namespace client::ui {

namespace {

inline constexpr core::usize kHaystackSeparators = 5u;

[[nodiscard]] core::Str LocalizeText(const MenuContext& context, core::StrView key, core::StrView fallback) {
    if (context.localize && !key.empty()) {
        return context.localize(key, fallback);
    }
    return core::Str(fallback);
}

[[nodiscard]] bool TabVisible(const TabSpec& tab, const MenuContext& context) {
    return !tab.visible || tab.visible(context);
}

[[nodiscard]] bool ContainsToken(const core::Str& haystack, core::StrView token) noexcept {
    return !token.empty() && haystack.find(token) != core::Str::npos;
}

[[nodiscard]] bool ContainsView(const std::vector<core::StrView>& list, core::StrView target) noexcept {
    return std::ranges::find(list, target) != list.end();
}

struct SearchEntry {
    core::Str page_id{};
    core::Str tab_id{};
    core::Str row_id{};
    core::Str title{};
    core::Str help{};
    core::Str id{};
    core::Str path{};
    core::Str synonyms{};
    core::Str terms{};
    core::i32 base_score = 0;
};

[[nodiscard]] core::StrView SliceField(const core::Str& buf, core::u32 off, core::u32 len) noexcept {
    return core::StrView(buf).substr(off, len);
}

void AppendLowerField(core::Str& dst, core::StrView src, core::u32& off, core::u32& len, bool leading_space) {
    if (leading_space) {
        dst.push_back(' ');
    }
    off = static_cast<core::u32>(dst.size());
    for (const core::c8 ch : src) {
        dst.push_back(core::ToLowerAscii(ch));
    }
    len = static_cast<core::u32>(dst.size()) - off;
}

template <typename CachedEntry> [[nodiscard]] CachedEntry MakeCachedSearchEntry(SearchEntry&& entry) {
    CachedEntry out{};
    out.lower_buf.reserve(entry.title.size() + entry.help.size() + entry.id.size() + entry.path.size() +
                          entry.synonyms.size() + entry.terms.size() + kHaystackSeparators);
    core::u32 title_off = 0u;
    AppendLowerField(out.lower_buf, entry.title, title_off, out.title_len, false);
    AppendLowerField(out.lower_buf, entry.help, out.help_off, out.help_len, true);
    AppendLowerField(out.lower_buf, entry.id, out.id_off, out.id_len, true);
    AppendLowerField(out.lower_buf, entry.path, out.path_off, out.path_len, true);
    AppendLowerField(out.lower_buf, entry.synonyms, out.synonyms_off, out.synonyms_len, true);
    AppendLowerField(out.lower_buf, entry.terms, out.terms_off, out.terms_len, true);
    out.hit = SearchHit{
        .page_id = std::move(entry.page_id),
        .tab_id = std::move(entry.tab_id),
        .row_id = std::move(entry.row_id),
        .title = std::move(entry.title),
        .path = std::move(entry.path),
        .help = std::move(entry.help),
        .score = entry.base_score,
    };
    out.base_score = entry.base_score;
    return out;
}

[[nodiscard]] std::vector<core::StrView> QueryTokenViews(core::StrView query_lower) {
    std::vector<core::StrView> tokens;
    core::usize pos = 0u;
    while (pos < query_lower.size()) {
        while (pos < query_lower.size() && core::IsAsciiSpace(query_lower[pos])) {
            ++pos;
        }
        const core::usize start = pos;
        while (pos < query_lower.size() && !core::IsAsciiSpace(query_lower[pos])) {
            ++pos;
        }
        if (pos > start) {
            tokens.push_back(query_lower.substr(start, pos - start));
        }
    }
    return tokens;
}

template <typename CachedEntry>
[[nodiscard]] core::i32 TokenScore(const CachedEntry& entry, core::StrView token) noexcept {
    if (SliceField(entry.lower_buf, 0u, entry.title_len).find(token) != core::StrView::npos) {
        return kScoreTitleToken;
    }
    if (SliceField(entry.lower_buf, entry.synonyms_off, entry.synonyms_len).find(token) != core::StrView::npos) {
        return kScoreSynonymToken;
    }
    if (SliceField(entry.lower_buf, entry.id_off, entry.id_len).find(token) != core::StrView::npos) {
        return kScoreIdToken;
    }
    if (SliceField(entry.lower_buf, entry.help_off, entry.help_len).find(token) != core::StrView::npos ||
        SliceField(entry.lower_buf, entry.terms_off, entry.terms_len).find(token) != core::StrView::npos) {
        return kScoreHelpToken;
    }
    return SliceField(entry.lower_buf, entry.path_off, entry.path_len).find(token) != core::StrView::npos
               ? kScorePathToken
               : 0;
}

template <typename CachedEntry>
[[nodiscard]] core::Opt<core::i32> ScoreCachedEntry(const CachedEntry& entry, core::StrView query_lower,
                                                    const std::vector<core::StrView>& tokens) noexcept {
    core::i32 score = entry.base_score;
    for (const core::StrView token : tokens) {
        if (!ContainsToken(entry.lower_buf, token)) {
            return std::nullopt;
        }
        score += TokenScore(entry, token);
    }
    if (!query_lower.empty()) {
        const core::StrView title = SliceField(entry.lower_buf, 0u, entry.title_len);
        if (title == query_lower) {
            score += kScoreExactTitle;
        } else if (title.starts_with(query_lower)) {
            score += kScoreTitlePrefix;
        }
    }
    return score;
}

void AppendPageSearchEntry(const PageSpec& page, const MenuContext& context, const core::Str& path,
                           std::vector<SearchEntry>& entries) {
    entries.push_back(SearchEntry{
        .page_id = page.id,
        .tab_id = page.tab_id,
        .row_id = {},
        .title = PageRegistry::LocalizedTitle(page, context),
        .help = PageRegistry::LocalizedHelp(page, context),
        .id = page.id,
        .path = path,
        .synonyms = page.synonyms,
        .terms = page.keywords,
        .base_score = kScorePageBase,
    });
}

void AppendItemSearchEntries(const PageSpec& page, const MenuContext& context, const core::Str& path,
                             std::vector<SearchEntry>& entries) {
    if (!context.collect_search_items) {
        return;
    }
    std::vector<SearchableItem> items;
    context.collect_search_items(page.id, items);
    for (SearchableItem& item : items) {
        if (item.title.empty() && item.help.empty() && item.synonyms.empty() && item.terms.empty()) {
            continue;
        }
        core::Str row_id = item.row_id.empty() ? item.id : std::move(item.row_id);
        entries.push_back(SearchEntry{
            .page_id = page.id,
            .tab_id = page.tab_id,
            .row_id = std::move(row_id),
            .title = std::move(item.title),
            .help = std::move(item.help),
            .id = std::move(item.id),
            .path = path,
            .synonyms = std::move(item.synonyms),
            .terms = std::move(item.terms),
            .base_score = item.base_score,
        });
    }
}

void AppendContributionSearchEntries(const PageRegistry& registry, const PageSpec& page, const MenuContext& context,
                                     const core::Str& path, std::vector<SearchEntry>& entries) {
    for (const MenuContribution* contribution : registry.ContributionsFor(page.id, context)) {
        core::Str title = LocalizeText(context, contribution->title_key, contribution->title);
        core::Str help = LocalizeText(context, contribution->help_key, contribution->help);
        if (title.empty() && help.empty() && contribution->synonyms.empty() && contribution->terms.empty()) {
            continue;
        }
        entries.push_back(SearchEntry{
            .page_id = page.id,
            .tab_id = page.tab_id,
            .row_id = contribution->id,
            .title = std::move(title),
            .help = std::move(help),
            .id = contribution->id,
            .path = path,
            .synonyms = contribution->synonyms,
            .terms = contribution->terms,
            .base_score = kScoreContributionBase,
        });
    }
}

[[nodiscard]] std::vector<SearchEntry> BuildSearchEntries(const PageRegistry& registry, const MenuContext& context) {
    std::vector<SearchEntry> entries;
    for (const PageSpec* page : registry.Pages(context)) {
        if (page->layout == PageLayoutKind::Search) {
            continue;
        }
        const core::Str path = registry.Breadcrumb(page->id, context, true);
        AppendPageSearchEntry(*page, context, path, entries);
        AppendItemSearchEntries(*page, context, path, entries);
        AppendContributionSearchEntries(registry, *page, context, path, entries);
    }
    return entries;
}

} // namespace

PageBuilder::PageBuilder(MenuContext& context, PageLayoutKind layout, bool collapse_advanced,
                         const PageRegistry* registry)
    : m_context(context), m_layout(layout), m_collapse_advanced(collapse_advanced), m_registry(registry) {}

void PageBuilder::FlushGroup() {
    if (m_pending_group_title.empty()) {
        return;
    }
    MenuRow header;
    header.kind = MenuRowKind::Header;
    header.id = m_pending_group_id.empty() ? ("group:" + m_pending_group_title) : std::move(m_pending_group_id);
    header.label = std::move(m_pending_group_title);
    m_pending_group_title.clear();
    m_pending_group_id.clear();
    m_rows.push_back(std::move(header));
}

void PageBuilder::Add(MenuRow row) {
    if (!row.visible) {
        return;
    }
    FlushGroup();
    m_rows.push_back(std::move(row));
}

void PageBuilder::Header(core::Str label, core::Str id) {
    EndGroup();
    MenuRow row;
    row.kind = MenuRowKind::Header;
    row.id = id.empty() ? ("header:" + label) : std::move(id);
    row.label = std::move(label);
    m_rows.push_back(std::move(row));
}

void PageBuilder::BeginGroup(core::Str title, core::Str id) {
    m_pending_group_title = std::move(title);
    m_pending_group_id = std::move(id);
}

void PageBuilder::EndGroup() {
    m_pending_group_title.clear();
    m_pending_group_id.clear();
}

bool PageBuilder::Setting(core::StrView setting_id) {
    if (!m_context.build_setting_row) {
        return false;
    }
    core::Opt<MenuRow> maybe_row = m_context.build_setting_row(setting_id, m_context.modified_only);
    if (!maybe_row.has_value() || !maybe_row->visible) {
        return false;
    }
    MenuRow row = std::move(*maybe_row);
    if (row.setting_id.empty()) {
        row.setting_id = core::Str(setting_id);
    }
    if (row.id.empty()) {
        row.id = core::Str(setting_id);
    }
    if (m_collapse_advanced && row.advanced) {
        m_advanced_rows.push_back(std::move(row));
        return true;
    }
    Add(std::move(row));
    return true;
}

void PageBuilder::Settings(std::initializer_list<core::StrView> ids) {
    for (const core::StrView id : ids) {
        (void)Setting(id);
    }
}

void PageBuilder::Link(core::Str label, core::Str page_id, std::function<core::Str()> detail, core::Str help,
                       core::Str badge) {
    MenuRow row;
    row.kind = MenuRowKind::Link;
    row.id = "link:" + page_id;
    row.label = std::move(label);
    row.help = std::move(help);
    row.detail = std::move(detail);
    row.link_page = std::move(page_id);
    if (!badge.empty()) {
        row.badges.push_back(std::move(badge));
    }
    IMenuHost* host = m_context.host;
    const auto navigate = m_context.navigate_page;
    const core::Str target = row.link_page;
    row.run = [host, navigate, target]() {
        if (navigate) {
            navigate(target, {});
        } else if (host != nullptr) {
            host->Navigate(target);
        }
    };
    Add(std::move(row));
}

void PageBuilder::LinkPage(core::StrView page_id, core::Str label, std::function<core::Str()> detail, core::Str badge) {
    core::Str title = std::move(label);
    core::Str help;
    if (m_registry != nullptr) {
        if (const PageSpec* spec = m_registry->FindPage(page_id); spec != nullptr) {
            if (title.empty()) {
                title = PageRegistry::LocalizedTitle(*spec, m_context);
            }
            help = PageRegistry::LocalizedHelp(*spec, m_context);
        }
    }
    if (title.empty()) {
        title = core::Str(page_id);
    }
    Link(std::move(title), core::Str(page_id), std::move(detail), std::move(help), std::move(badge));
}

void PageBuilder::Action(core::Str label, std::function<void()> run, std::function<core::Str()> detail,
                         core::Str confirm, core::Str help, core::Str badge) {
    MenuRow row;
    row.kind = MenuRowKind::Action;
    row.label = std::move(label);
    row.help = std::move(help);
    row.confirm = std::move(confirm);
    row.detail = std::move(detail);
    row.run = std::move(run);
    if (!badge.empty()) {
        row.badges.push_back(std::move(badge));
    }
    Add(std::move(row));
}

void PageBuilder::Expander(core::Str label, core::Str key, bool default_open, core::Str help,
                           std::function<core::Str()> detail) {
    const auto open = m_context.expander_open;
    const auto toggle = m_context.expander_toggle;
    const bool expanded = open ? open(key, default_open) : m_context.advanced_open;
    MenuRow row;
    row.kind = MenuRowKind::Expander;
    row.id = "expander:" + key;
    row.label = std::move(label);
    row.help = std::move(help);
    row.expanded = expanded;
    row.advanced = false;
    row.detail = std::move(detail);
    row.run = [toggle, key = std::move(key), default_open]() {
        if (toggle) {
            toggle(key, default_open);
        }
    };
    Add(std::move(row));
}

void PageBuilder::Empty(core::Str title, core::Str help) {
    EndGroup();
    MenuRow row;
    row.kind = MenuRowKind::Header;
    row.id = "empty:" + title;
    row.label = std::move(title);
    row.help = std::move(help);
    m_rows.push_back(std::move(row));
}

void PageBuilder::Filter(core::Str id, core::Str label, core::Span<const core::StrView> options,
                         std::function<core::i32()> get, std::function<void(core::i32)> set, core::Str help) {
    if (options.empty()) {
        return;
    }
    MenuRow row;
    row.kind = MenuRowKind::Value;
    row.id = std::move(id);
    row.label = std::move(label);
    row.help = std::move(help);
    row.min_value = 0;
    row.max_value = static_cast<core::i32>(options.size()) - 1;
    row.step = 1;
    row.options.reserve(options.size());
    for (const core::StrView option : options) {
        row.options.emplace_back(option);
    }
    row.get = std::move(get);
    const core::i32 max_index = row.max_value;
    row.set = [setter = std::move(set), max_index](core::i32 next) {
        if (!setter) {
            return;
        }
        core::i32 wrapped = next;
        if (next < 0) {
            wrapped = max_index;
        } else if (next > max_index) {
            wrapped = 0;
        }
        setter(wrapped);
    };
    Add(std::move(row));
}

void PageBuilder::ModifiedFilter() {
    const bool current = m_context.modified_only;
    const auto setter = m_context.set_modified_only;
    MenuRow filter;
    filter.kind = MenuRowKind::Value;
    filter.id = "ui.modified_only";
    filter.label = "Modified Only";
    filter.help = "Show only settings changed from their defaults.";
    filter.toggle = true;
    filter.min_value = 0;
    filter.max_value = 1;
    filter.options = {"Off", "On"};
    filter.get = [current]() -> core::i32 { return current ? 1 : 0; };
    filter.set = [setter](core::i32 value) {
        if (setter) {
            setter(value != 0);
        }
    };
    Add(std::move(filter));
}

void PageBuilder::FlushAdvanced() {
    EndGroup();
    if (m_advanced_rows.empty()) {
        return;
    }
    MenuRow expander;
    expander.kind = MenuRowKind::Expander;
    expander.id = "ui.advanced";
    expander.label = "Advanced";
    expander.help = "Show advanced settings.";
    expander.expanded = m_context.advanced_open;
    const core::usize count = m_advanced_rows.size();
    core::Str count_label = std::to_string(count) + (count == 1u ? " setting" : " settings");
    expander.detail = [label = std::move(count_label)]() { return label; };
    const auto toggle = m_context.toggle_advanced;
    expander.run = [toggle]() {
        if (toggle) {
            toggle();
        }
    };
    m_rows.push_back(std::move(expander));
    if (m_context.advanced_open) {
        for (MenuRow& row : m_advanced_rows) {
            m_rows.push_back(std::move(row));
        }
    }
    m_advanced_rows.clear();
}

void PageRegistry::InvalidateSearchCache() noexcept {
    ++m_version;
    m_search_cache.valid = false;
    m_search_cache.has_last_query = false;
    m_search_cache.entries.clear();
    m_search_cache.last_query.clear();
    m_search_cache.last_hits.clear();
}

void PageRegistry::AddTab(TabSpec spec) {
    InvalidateSearchCache();
    const auto it = std::ranges::find(m_tabs, spec.id, &TabSpec::id);
    if (it != m_tabs.end()) {
        *it = std::move(spec);
        return;
    }
    m_tabs.push_back(std::move(spec));
}

void PageRegistry::AddPage(PageSpec spec) {
    InvalidateSearchCache();
    const auto it = std::ranges::find(m_pages, spec.id, &PageSpec::id);
    if (it != m_pages.end()) {
        *it = std::move(spec);
        return;
    }
    m_pages.push_back(std::move(spec));
}

void PageRegistry::Contribute(MenuContribution contribution) {
    InvalidateSearchCache();
    contribution.sequence = m_next_sequence++;
    if (!contribution.id.empty()) {
        const auto it = std::ranges::find(m_contributions, contribution.id, &MenuContribution::id);
        if (it != m_contributions.end()) {
            *it = std::move(contribution);
            return;
        }
    }
    m_contributions.push_back(std::move(contribution));
}

void PageRegistry::Contribute(MenuContribution contribution, core::u32 owner_pack_id, core::u64 generation) {
    contribution.owner_pack_id = owner_pack_id;
    contribution.generation = generation;
    Contribute(std::move(contribution));
}

core::usize PageRegistry::RemoveByOwner(core::u32 owner_pack_id, core::u64 generation) {
    const auto matches = [owner_pack_id, generation](const auto& item) noexcept {
        return item.owner_pack_id == owner_pack_id && item.generation == generation;
    };
    const bool any_match = std::ranges::any_of(m_tabs, matches) || std::ranges::any_of(m_pages, matches) ||
                           std::ranges::any_of(m_contributions, matches);
    if (!any_match) return 0u;

    InvalidateSearchCache();
    core::usize removed = 0u;
    removed += std::erase_if(m_contributions, matches);
    removed += std::erase_if(m_pages, matches);
    removed += std::erase_if(m_tabs, matches);
    return removed;
}

void PageRegistry::ApplyContributor(IMenuContributor& contributor, MenuContext& context) {
    contributor.Contribute(context, *this);
}

void PageRegistry::Clear() {
    InvalidateSearchCache();
    m_tabs.clear();
    m_pages.clear();
    m_contributions.clear();
    m_next_sequence = 0u;
}

const TabSpec* PageRegistry::FindTab(core::StrView id) const noexcept {
    const auto it = std::ranges::find(m_tabs, id, &TabSpec::id);
    return it == m_tabs.end() ? nullptr : &*it;
}

const PageSpec* PageRegistry::FindPage(core::StrView id) const noexcept {
    const auto it = std::ranges::find(m_pages, id, &PageSpec::id);
    return it == m_pages.end() ? nullptr : &*it;
}

const MenuContribution* PageRegistry::FindContribution(core::StrView id) const noexcept {
    const auto it = std::ranges::find(m_contributions, id, &MenuContribution::id);
    return it == m_contributions.end() ? nullptr : &*it;
}

bool PageRegistry::AncestorsVisible(core::StrView parent_id, const MenuContext& context) const {
    if (parent_id.empty()) {
        return true;
    }
    std::vector<core::StrView> seen;
    const PageSpec* cursor = FindPage(parent_id);
    while (cursor != nullptr) {
        if (ContainsView(seen, cursor->id) || (cursor->visible && !cursor->visible(context))) {
            return false;
        }
        seen.emplace_back(cursor->id);
        if (cursor->parent_id.empty()) {
            return true;
        }
        cursor = FindPage(cursor->parent_id);
    }
    return false;
}

bool PageRegistry::IsPageVisible(const PageSpec& page, const MenuContext& context) const {
    if (page.visible && !page.visible(context)) {
        return false;
    }
    if (page.tab_id.empty()) {
        return AncestorsVisible(page.parent_id, context);
    }
    const TabSpec* tab = FindTab(page.tab_id);
    if (tab == nullptr || !TabVisible(*tab, context)) {
        return false;
    }
    return AncestorsVisible(page.parent_id, context);
}

std::vector<const TabSpec*> PageRegistry::Tabs(const MenuContext& context) const {
    std::vector<const TabSpec*> out;
    for (const TabSpec& tab : m_tabs) {
        if (TabVisible(tab, context)) {
            out.push_back(&tab);
        }
    }
    std::ranges::sort(out, [](const TabSpec* a, const TabSpec* b) {
        if (a->order != b->order) {
            return a->order < b->order;
        }
        return a->id < b->id;
    });
    return out;
}

std::vector<const PageSpec*> PageRegistry::Pages(const MenuContext& context) const {
    const std::vector<const TabSpec*> tabs = Tabs(context);
    std::vector<const PageSpec*> out;
    for (const PageSpec& page : m_pages) {
        if (IsPageVisible(page, context)) {
            out.push_back(&page);
        }
    }
    const auto tab_index = [&tabs](core::StrView id) -> core::usize {
        for (core::usize i = 0u; i < tabs.size(); ++i) {
            if (tabs[i]->id == id) {
                return i;
            }
        }
        return tabs.size();
    };
    std::ranges::sort(out, [&tab_index](const PageSpec* a, const PageSpec* b) {
        const core::usize ta = tab_index(a->tab_id);
        const core::usize tb = tab_index(b->tab_id);
        if (ta != tb) {
            return ta < tb;
        }
        if (a->order != b->order) {
            return a->order < b->order;
        }
        return a->id < b->id;
    });
    return out;
}

std::vector<const MenuContribution*> PageRegistry::ContributionsFor(core::StrView page_id,
                                                                    const MenuContext& context) const {
    std::vector<const MenuContribution*> out;
    for (const MenuContribution& contribution : m_contributions) {
        if (contribution.page_id == page_id && (!contribution.visible || contribution.visible(context))) {
            out.push_back(&contribution);
        }
    }
    std::ranges::sort(out, [](const MenuContribution* a, const MenuContribution* b) {
        if (a->order != b->order) {
            return a->order < b->order;
        }
        if (a->section_id != b->section_id) {
            return a->section_id < b->section_id;
        }
        if (a->id != b->id) {
            return a->id < b->id;
        }
        return a->sequence < b->sequence;
    });
    return out;
}

std::vector<core::Str> PageRegistry::ParentChain(core::StrView page_id) const {
    std::vector<core::Str> chain;
    std::vector<core::StrView> seen;
    const PageSpec* spec = FindPage(page_id);
    while (spec != nullptr) {
        if (ContainsView(seen, spec->id)) {
            break;
        }
        seen.emplace_back(spec->id);
        chain.push_back(spec->id);
        if (spec->parent_id.empty()) {
            break;
        }
        spec = FindPage(spec->parent_id);
    }
    std::ranges::reverse(chain);
    return chain;
}

core::Str PageRegistry::LocalizedTitle(const PageSpec& page, const MenuContext& context) {
    return LocalizeText(context, page.label_key, page.title);
}

core::Str PageRegistry::LocalizedHelp(const PageSpec& page, const MenuContext& context) {
    return LocalizeText(context, page.help_key, page.help);
}

core::Str PageRegistry::LocalizedTabTitle(const TabSpec& tab, const MenuContext& context) {
    return LocalizeText(context, tab.label_key, tab.title);
}

core::Str PageRegistry::LocalizedTabHelp(const TabSpec& tab, const MenuContext& context) {
    return LocalizeText(context, tab.help_key, tab.help);
}

core::Str PageRegistry::Breadcrumb(core::StrView page_id, const MenuContext& context, bool include_self) const {
    const PageSpec* spec = FindPage(page_id);
    if (spec == nullptr) {
        return {};
    }
    core::Str out;
    if (const TabSpec* tab = FindTab(spec->tab_id); tab != nullptr) {
        out = LocalizedTabTitle(*tab, context);
    }
    const std::vector<core::Str> chain = ParentChain(page_id);
    for (core::usize i = 0u; i < chain.size(); ++i) {
        const bool is_root = i == 0u;
        const bool is_self = i + 1u == chain.size();
        if (is_root || (is_self && !include_self)) {
            continue;
        }
        const PageSpec* entry = FindPage(chain[i]);
        if (entry == nullptr) {
            continue;
        }
        if (!out.empty()) {
            out += " > ";
        }
        out += LocalizedTitle(*entry, context);
    }
    return out;
}

BuiltPage PageRegistry::BuildPage(core::StrView page_id, MenuContext& context) const {
    BuiltPage built;
    const PageSpec* spec = FindPage(page_id);
    if (spec == nullptr) {
        return built;
    }
    built.spec = spec;
    context.page_id = core::Str(page_id);
    PageBuilder builder(context, spec->layout, spec->advanced_disclosure, this);
    if (spec->build) {
        spec->build(builder, context);
    }
    builder.EndGroup();
    for (const MenuContribution* contribution : ContributionsFor(page_id, context)) {
        if (contribution->build) {
            contribution->build(builder, context);
            builder.EndGroup();
        }
    }
    builder.FlushAdvanced();
    built.rows = std::move(builder.Rows());
    built.layout = builder.Layout();
    built.apply_changes_on_action = spec->apply_changes_on_action;
    return built;
}

void PageRegistry::RebuildSearchCache(const MenuContext& context, const SearchCacheKey& key) const {
    std::vector<SearchEntry> raw = BuildSearchEntries(*this, context);
    m_search_cache.entries.clear();
    m_search_cache.entries.reserve(raw.size());
    for (SearchEntry& entry : raw) {
        m_search_cache.entries.push_back(MakeCachedSearchEntry<CachedSearchEntry>(std::move(entry)));
    }
    m_search_cache.key = key;
    m_search_cache.valid = true;
    m_search_cache.has_last_query = false;
    ++m_search_cache.rebuilds;
}

std::vector<SearchHit> PageRegistry::Search(core::StrView query, const MenuContext& context) const {
    const SearchCacheKey want{
        .registry_version = m_version,
        .state_revision = context.state_revision,
        .locale_revision = context.locale_revision,
        .modified_only = context.modified_only,
    };
    if (!m_search_cache.valid || m_search_cache.key != want) {
        RebuildSearchCache(context, want);
    }
    if (m_search_cache.has_last_query && m_search_cache.last_query == query) {
        return m_search_cache.last_hits;
    }
    const core::Str query_lower = core::ToLowerAscii(query);
    const core::StrView trimmed_query = core::TrimAscii(query_lower);
    const std::vector<core::StrView> tokens = QueryTokenViews(trimmed_query);
    std::vector<std::pair<core::usize, core::i32>> scored;
    scored.reserve(m_search_cache.entries.size());
    for (core::usize i = 0u; i < m_search_cache.entries.size(); ++i) {
        const core::Opt<core::i32> score = ScoreCachedEntry(m_search_cache.entries[i], trimmed_query, tokens);
        if (score.has_value()) {
            scored.emplace_back(i, *score);
        }
    }
    std::ranges::stable_sort(scored, [](const auto& a, const auto& b) { return a.second > b.second; });
    std::vector<SearchHit> hits;
    hits.reserve(scored.size());
    for (const auto& [idx, score] : scored) {
        SearchHit hit = m_search_cache.entries[idx].hit;
        hit.score = score;
        hits.push_back(std::move(hit));
    }
    m_search_cache.last_query.assign(query);
    m_search_cache.last_hits = hits;
    m_search_cache.has_last_query = true;
    return hits;
}

} // namespace client::ui
