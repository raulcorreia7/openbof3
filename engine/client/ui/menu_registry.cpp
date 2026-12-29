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

void TabNavStack::Push(core::Str page_id, core::Str focused_row_id, core::f32 scroll_y) {
    if (page_id.empty()) return;
    if (!m_entries.empty() && m_entries.back().page_id == page_id) {
        if (!focused_row_id.empty()) m_entries.back().focused_row_id = std::move(focused_row_id);
        m_entries.back().scroll_y = scroll_y;
        return;
    }
    m_entries.push_back(TabNavEntry{
        .page_id = std::move(page_id),
        .focused_row_id = std::move(focused_row_id),
        .scroll_y = scroll_y,
    });
}

bool TabNavStack::Back() noexcept {
    if (m_entries.size() <= 1u) return false;
    m_entries.pop_back();
    return true;
}

void TabNavStack::SaveFocus(core::StrView focused_row_id, core::f32 scroll_y) {
    if (m_entries.empty()) return;
    m_entries.back().focused_row_id = core::Str{focused_row_id};
    m_entries.back().scroll_y = scroll_y;
}

const TabNavEntry* TabNavStack::Current() const noexcept {
    return m_entries.empty() ? nullptr : &m_entries.back();
}

TabNavEntry* TabNavStack::Current() noexcept {
    return m_entries.empty() ? nullptr : &m_entries.back();
}

bool TabNavStack::OnPageUnregistered(core::StrView page_id, const PageRegistry* registry,
                                     core::StrView fallback_page_id) {
    if (page_id.empty() || m_entries.empty()) return false;
    const auto matches = [page_id](const TabNavEntry& entry) noexcept { return entry.page_id == page_id; };
    if (!std::ranges::any_of(m_entries, matches)) return false;

    core::Str resolved_parent{};
    if (registry != nullptr) {
        if (const PageSpec* spec = registry->FindPage(page_id); spec != nullptr) {
            if (!spec->parent_id.empty() && spec->parent_id != page_id &&
                registry->FindPage(spec->parent_id) != nullptr) {
                resolved_parent = spec->parent_id;
            } else if (!spec->tab_id.empty()) {
                if (const TabSpec* tab = registry->FindTab(spec->tab_id);
                    tab != nullptr && !tab->root_page.empty() && tab->root_page != page_id &&
                    registry->FindPage(tab->root_page) != nullptr) {
                    resolved_parent = tab->root_page;
                }
            }
        }
    }

    (void)std::erase_if(m_entries, matches);
    if (!m_entries.empty()) return true;

    if (!resolved_parent.empty()) {
        m_entries.push_back(TabNavEntry{.page_id = std::move(resolved_parent)});
        return true;
    }
    if (!fallback_page_id.empty() && fallback_page_id != page_id) {
        m_entries.push_back(TabNavEntry{.page_id = core::Str{fallback_page_id}});
        return true;
    }
    if (registry != nullptr) {
        MenuContext empty_ctx{};
        const std::vector<const TabSpec*> tabs = registry->Tabs(empty_ctx);
        for (const TabSpec* tab : tabs) {
            if (tab != nullptr && !tab->root_page.empty() && tab->root_page != page_id &&
                registry->FindPage(tab->root_page) != nullptr) {
                m_entries.push_back(TabNavEntry{.page_id = tab->root_page});
                return true;
            }
        }
    }
    return true;
}

void RegisterEnhancedRootTabs(PageRegistry& registry) {
    struct RootTabDef {
        core::StrView id;
        core::StrView label_key;
        core::StrView title;
        core::i32 order;
    };
    constexpr core::i32 kOrderPlay = 0;
    constexpr core::i32 kOrderGameplay = 1;
    constexpr core::i32 kOrderDisplay = 2;
    constexpr core::i32 kOrderAudio = 3;
    constexpr core::i32 kOrderControls = 4;
    constexpr core::i32 kOrderSystem = 5;
    constexpr core::i32 kOrderSystemMods = 0;
    constexpr core::i32 kOrderSystemModStore = 1;

    constexpr RootTabDef kRootTabs[] = {
        {"play", "ui.tab.play", "Play", kOrderPlay},
        {"gameplay", "ui.tab.gameplay", "Gameplay", kOrderGameplay},
        {"display", "ui.tab.display", "Display", kOrderDisplay},
        {"audio", "ui.tab.audio", "Audio", kOrderAudio},
        {"controls", "ui.tab.controls", "Controls", kOrderControls},
        {"system", "ui.tab.system", "System", kOrderSystem},
    };

    for (const RootTabDef& def : kRootTabs) {
        registry.AddTab(TabSpec{
            .id = core::Str{def.id},
            .label_key = core::Str{def.label_key},
            .title = core::Str{def.title},
            .root_page = core::Str{def.id},
            .order = def.order,
        });
        PageSpec page{
            .id = core::Str{def.id},
            .tab_id = core::Str{def.id},
            .label_key = core::Str{def.label_key},
            .title = core::Str{def.title},
            .order = def.order,
        };
        if (def.id == "system") {
            page.build = [](PageBuilder& builder, MenuContext&) {
                builder.LinkPage("system.mods");
                builder.LinkPage("system.mod_store");
            };
        }
        registry.AddPage(std::move(page));
    }

    registry.AddPage(PageSpec{
        .id = "system.mods",
        .tab_id = "system",
        .parent_id = "system",
        .label_key = "ui.page.system.mods",
        .title = "Mods",
        .order = kOrderSystemMods,
    });
    registry.AddPage(PageSpec{
        .id = "system.mod_store",
        .tab_id = "system",
        .parent_id = "system",
        .label_key = "ui.page.system.mod_store",
        .title = "Mod Store",
        .order = kOrderSystemModStore,
    });
}

} // namespace client::ui
