#include <engine/client/ui/menu_registry.hpp>

#include <algorithm>
#include <tuple>
#include <utility>

namespace client::ui {

namespace {

[[nodiscard]] core::Str LocalizeText(const MenuContext& context, core::StrView key, core::StrView fallback) {
    return (context.localize && !key.empty()) ? context.localize(key, fallback) : core::Str(fallback);
}

[[nodiscard]] bool TabVisible(const TabSpec& tab, const MenuContext& context) {
    return !tab.visible || tab.visible(context);
}

[[nodiscard]] bool ContainsView(const std::vector<core::StrView>& list, core::StrView target) noexcept {
    return std::ranges::find(list, target) != list.end();
}

template <class T> void UpsertById(std::vector<T>& items, T spec) {
    if (!spec.id.empty()) {
        if (const auto it = std::ranges::find(items, spec.id, &T::id); it != items.end()) {
            *it = std::move(spec);
            return;
        }
    }
    items.push_back(std::move(spec));
}

template <class T> [[nodiscard]] const T* FindById(const std::vector<T>& items, core::StrView id) noexcept {
    const auto it = std::ranges::find(items, id, &T::id);
    return it == items.end() ? nullptr : &*it;
}

} // namespace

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
    UpsertById(m_tabs, std::move(spec));
}

void PageRegistry::AddPage(PageSpec spec) {
    InvalidateSearchCache();
    UpsertById(m_pages, std::move(spec));
}

void PageRegistry::Contribute(MenuContribution contribution) {
    InvalidateSearchCache();
    contribution.sequence = m_next_sequence++;
    UpsertById(m_contributions, std::move(contribution));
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
    if (!std::ranges::any_of(m_tabs, matches) && !std::ranges::any_of(m_pages, matches) &&
        !std::ranges::any_of(m_contributions, matches)) {
        return 0u;
    }
    InvalidateSearchCache();
    return std::erase_if(m_contributions, matches) + std::erase_if(m_pages, matches) + std::erase_if(m_tabs, matches);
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
    return FindById(m_tabs, id);
}

const PageSpec* PageRegistry::FindPage(core::StrView id) const noexcept {
    return FindById(m_pages, id);
}

const MenuContribution* PageRegistry::FindContribution(core::StrView id) const noexcept {
    return FindById(m_contributions, id);
}

bool PageRegistry::AncestorsVisible(core::StrView parent_id, const MenuContext& context) const {
    if (parent_id.empty()) return true;
    std::vector<core::StrView> seen;
    const PageSpec* cursor = FindPage(parent_id);
    while (cursor != nullptr) {
        if (ContainsView(seen, cursor->id) || (cursor->visible && !cursor->visible(context))) return false;
        seen.emplace_back(cursor->id);
        if (cursor->parent_id.empty()) return true;
        cursor = FindPage(cursor->parent_id);
    }
    return false;
}

bool PageRegistry::IsPageVisible(const PageSpec& page, const MenuContext& context) const {
    if (page.visible && !page.visible(context)) return false;
    if (!page.tab_id.empty()) {
        const TabSpec* tab = FindTab(page.tab_id);
        if (tab == nullptr || !TabVisible(*tab, context)) return false;
    }
    return AncestorsVisible(page.parent_id, context);
}

std::vector<const TabSpec*> PageRegistry::Tabs(const MenuContext& context) const {
    std::vector<const TabSpec*> out;
    for (const TabSpec& tab : m_tabs) {
        if (TabVisible(tab, context)) out.push_back(&tab);
    }
    std::ranges::sort(
        out, [](const TabSpec* a, const TabSpec* b) { return std::tie(a->order, a->id) < std::tie(b->order, b->id); });
    return out;
}

std::vector<const PageSpec*> PageRegistry::Pages(const MenuContext& context) const {
    const std::vector<const TabSpec*> tabs = Tabs(context);
    std::vector<const PageSpec*> out;
    for (const PageSpec& page : m_pages) {
        if (IsPageVisible(page, context)) out.push_back(&page);
    }
    const auto tab_index = [&tabs](core::StrView id) -> core::usize {
        for (core::usize i = 0u; i < tabs.size(); ++i) {
            if (tabs[i]->id == id) return i;
        }
        return tabs.size();
    };
    std::ranges::sort(out, [&tab_index](const PageSpec* a, const PageSpec* b) {
        const core::usize ta = tab_index(a->tab_id);
        const core::usize tb = tab_index(b->tab_id);
        return std::tie(ta, a->order, a->id) < std::tie(tb, b->order, b->id);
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
        return std::tie(a->order, a->section_id, a->id, a->sequence) <
               std::tie(b->order, b->section_id, b->id, b->sequence);
    });
    return out;
}

std::vector<core::Str> PageRegistry::ParentChain(core::StrView page_id) const {
    std::vector<core::Str> chain;
    std::vector<core::StrView> seen;
    const PageSpec* spec = FindPage(page_id);
    while (spec != nullptr) {
        if (ContainsView(seen, spec->id)) break;
        seen.emplace_back(spec->id);
        chain.push_back(spec->id);
        if (spec->parent_id.empty()) break;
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
    if (spec == nullptr) return {};
    core::Str out;
    if (const TabSpec* tab = FindTab(spec->tab_id); tab != nullptr) out = LocalizedTabTitle(*tab, context);
    const std::vector<core::Str> chain = ParentChain(page_id);
    for (core::usize i = 1u; i < chain.size(); ++i) {
        if (i + 1u == chain.size() && !include_self) continue;
        const PageSpec* entry = FindPage(chain[i]);
        if (entry == nullptr) continue;
        if (!out.empty()) out += " > ";
        out += LocalizedTitle(*entry, context);
    }
    return out;
}

BuiltPage PageRegistry::BuildPage(core::StrView page_id, MenuContext& context) const {
    BuiltPage built;
    const PageSpec* spec = FindPage(page_id);
    if (spec == nullptr) return built;
    built.spec = spec;
    context.page_id = core::Str(page_id);
    PageBuilder builder(context, spec->layout, spec->advanced_disclosure, this);
    if (spec->build) spec->build(builder, context);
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

} // namespace client::ui
