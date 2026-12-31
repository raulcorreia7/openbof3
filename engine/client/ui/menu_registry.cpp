#include <engine/client/ui/menu_registry.hpp>
#include <engine/client/updater/mod_store_service.hpp>

#include <algorithm>
#include <array>
#include <format>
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

[[nodiscard]] core::Str FormatModByteSize(core::u64 bytes) {
    constexpr core::u64 kKiB = core::kBytesPerKiB;
    constexpr core::u64 kMiB = core::kBytesPerMiB;
    constexpr core::u64 kGiB = core::kBytesPerGiB;
    if (bytes < kKiB) return std::format("{} B", bytes);
    if (bytes < kMiB) return std::format("{:.1f} KiB", static_cast<core::f64>(bytes) / static_cast<core::f64>(kKiB));
    if (bytes < kGiB) return std::format("{:.1f} MiB", static_cast<core::f64>(bytes) / static_cast<core::f64>(kMiB));
    return std::format("{:.2f} GiB", static_cast<core::f64>(bytes) / static_cast<core::f64>(kGiB));
}

[[nodiscard]] core::StrView StatusBadgeText(updater::ModStoreItemStatus status) noexcept {
    switch (status) {
    case updater::ModStoreItemStatus::Installed:
        return "[Installed]";
    case updater::ModStoreItemStatus::UpdateAvailable:
        return "[Update]";
    case updater::ModStoreItemStatus::Available:
        return "[Available]";
    case updater::ModStoreItemStatus::Incompatible:
        return "[Incompatible]";
    }
    return "[Available]";
}

[[nodiscard]] core::Str FormatModVersionDetail(core::StrView version, core::StrView update, core::u64 size_bytes) {
    const core::Str size = FormatModByteSize(size_bytes);
    if (version.empty()) return size;
    if (update.empty()) return std::format("v{} ({})", version, size);
    return std::format("v{} -> v{} ({})", version, update, size);
}

[[nodiscard]] core::Str FormatStoreItemDetail(const updater::ModStoreItem& item) {
    const auto& entry = item.entry;
    if (item.status == updater::ModStoreItemStatus::UpdateAvailable && !item.installed_version.empty() &&
        !entry.version.empty()) {
        return FormatModVersionDetail(item.installed_version, entry.version, entry.size_bytes);
    }
    return FormatModVersionDetail(entry.version, {}, entry.size_bytes);
}

void EmitToast(IMenuHost* host, core::StrView message, bool error = false) {
    if (host != nullptr) host->Toast(message, error);
}

void AddModManagementGroup(PageBuilder& builder, MenuContext& context, updater::ModStoreService* store,
                           const updater::ModStoreSummary& summary) {
    builder.BeginGroup("Mod Management", "mods.actions");
    const core::Str store_badge =
        summary.update_available_count > 0u ? std::format("{} Updates", summary.update_available_count) : core::Str{};
    builder.LinkPage(
        "system.mod_store", "Browse Mod Store",
        [count = store->CatalogEntries().size()]() { return std::format("{} available", count); }, store_badge);

    MenuRow update_row{};
    update_row.kind = MenuRowKind::Action;
    update_row.id = "mods.update_all";
    update_row.label = "Update All";
    update_row.help = "Download and install all available mod updates.";
    update_row.enabled = summary.update_available_count > 0u;
    update_row.detail = [n = summary.update_available_count]() {
        return n > 0u ? std::format("{} updates available", n) : core::Str{"Up to date"};
    };
    update_row.run = [store, ctx = &context]() {
        const auto res = store->UpdateAll();
        ++ctx->state_revision;
        if (res.ok) {
            EmitToast(ctx->host, std::format("Updated {} mod(s)", res.installed.size()));
        } else {
            EmitToast(ctx->host, res.error, true);
        }
    };
    builder.Add(std::move(update_row));

    MenuRow refresh_row{};
    refresh_row.kind = MenuRowKind::Action;
    refresh_row.id = "mods.refresh";
    refresh_row.label = "Refresh Installed";
    refresh_row.help = "Rescan the mods directory and sync mod_state.toml.";
    refresh_row.detail = [n = store->InstalledMods().size()]() { return std::format("{} installed", n); };
    refresh_row.run = [store, ctx = &context]() {
        const auto res = store->ScanInstalled();
        ++ctx->state_revision;
        if (res) {
            EmitToast(ctx->host, std::format("Found {} installed mod(s)", store->InstalledMods().size()));
        } else {
            EmitToast(ctx->host, res.error(), true);
        }
    };
    builder.Add(std::move(refresh_row));
    builder.EndGroup();
}

[[nodiscard]] core::Str FormatInstalledModDetail(const updater::InstalledModRecord& mod,
                                                 const updater::ModCatalogEntry* remote, bool has_update) {
    const core::StrView update = has_update && remote != nullptr ? core::StrView{remote->version} : core::StrView{};
    return FormatModVersionDetail(mod.version, update, mod.size_bytes);
}

[[nodiscard]] MenuRow BuildInstalledModRow(MenuContext& context, updater::ModStoreService* store,
                                           const updater::InstalledModRecord& mod,
                                           const updater::ModCatalogEntry* remote, bool has_update) {
    MenuRow row{};
    row.kind = MenuRowKind::Value;
    row.toggle = true;
    row.id = "mods.installed." + mod.id;
    row.label = mod.name.empty() ? mod.id : mod.name;
    row.help = mod.description;
    row.min_value = 0;
    row.max_value = 1;
    row.options = {"Disabled", "Enabled"};
    row.badges.emplace_back(mod.enabled ? "[Enabled]" : "[Disabled]");
    if (has_update) row.badges.emplace_back("[Update]");
    if (mod.is_legacy_pk4) row.badges.emplace_back("[PK4]");
    row.detail = [text = FormatInstalledModDetail(mod, remote, has_update)]() { return text; };

    const core::Str mod_id = mod.id;
    row.get = [store, mod_id]() -> core::i32 {
        const updater::InstalledModRecord* rec = store->FindInstalled(mod_id);
        return (rec != nullptr && rec->enabled) ? 1 : 0;
    };
    row.set = [store, ctx = &context, mod_id](core::i32 val) {
        const bool enable = val != 0;
        const auto res = store->SetEnabled(mod_id, enable);
        ++ctx->state_revision;
        if (res) {
            EmitToast(ctx->host, std::format("{} {}", enable ? "Enabled" : "Disabled", mod_id));
        } else {
            EmitToast(ctx->host, res.error(), true);
        }
    };
    row.secondary_label = "Uninstall";
    row.secondary_run = [store, ctx = &context, mod_id]() {
        const auto res = store->Uninstall(mod_id);
        ++ctx->state_revision;
        if (res) {
            EmitToast(ctx->host, std::format("Uninstalled {}", mod_id));
        } else {
            EmitToast(ctx->host, res.error(), true);
        }
    };
    return row;
}

void BuildSystemModsPage(PageBuilder& builder, MenuContext& context) {
    updater::ModStoreService* store = context.mod_store;
    if (store == nullptr) {
        builder.LinkPage("system.mod_store", "Browse Mod Store");
        builder.Empty("No Mods Installed", "Connect a mod store service to manage installed packs.");
        return;
    }

    const updater::ModStoreSummary summary = store->Summary();
    AddModManagementGroup(builder, context, store, summary);

    builder.BeginGroup("Installed Mods", "mods.installed");
    const auto& installed = store->InstalledMods();
    if (installed.empty()) {
        builder.Empty("No Mods Installed", "Browse the Mod Store to install verified packs.");
        builder.EndGroup();
        return;
    }

    for (const updater::InstalledModRecord& mod : installed) {
        const updater::ModCatalogEntry* remote = store->FindCatalogEntry(mod.id);
        const bool has_update =
            remote != nullptr && std::ranges::find(summary.updatable_ids, mod.id) != summary.updatable_ids.end();
        builder.Add(BuildInstalledModRow(context, store, mod, remote, has_update));
    }
    builder.EndGroup();
}

void AddModStoreToolbarRows(PageBuilder& builder, MenuContext& context, updater::ModStoreService* store) {
    const updater::ModStoreSummary summary = store->Summary();
    const std::vector<core::Str> categories = store->Categories();
    std::vector<core::Str> filter_options{};
    filter_options.reserve(categories.size() + 1u);
    filter_options.emplace_back("All");
    for (const core::Str& cat : categories) filter_options.push_back(cat);

    std::vector<core::StrView> option_views{};
    option_views.reserve(filter_options.size());
    for (const core::Str& opt : filter_options) option_views.emplace_back(opt);

    builder.BeginGroup("Store Actions", "mod_store.actions");
    builder.Filter(
        "mod_store.category", "Category", option_views,
        [ctx = &context, filter_options]() -> core::i32 {
            if (ctx->mod_store_category.empty()) return 0;
            for (core::usize i = 1u; i < filter_options.size(); ++i) {
                if (core::EqualsIgnoreCaseAscii(filter_options[i], ctx->mod_store_category)) {
                    return static_cast<core::i32>(i);
                }
            }
            return 0;
        },
        [ctx = &context, filter_options](core::i32 index) {
            if (index <= 0 || static_cast<core::usize>(index) >= filter_options.size()) {
                ctx->mod_store_category.clear();
            } else {
                ctx->mod_store_category = filter_options[static_cast<core::usize>(index)];
            }
            ++ctx->state_revision;
        },
        "Filter store packs by category.");

    MenuRow install_row{};
    install_row.kind = MenuRowKind::Action;
    install_row.id = "mod_store.install_selected";
    install_row.label = "Install Selected";
    install_row.help = "Install all picked packs and resolve their required dependencies.";
    install_row.enabled = !store->SelectedIds().empty();
    install_row.detail = [store]() {
        const core::usize n = store->SelectedIds().size();
        return n > 0u ? std::format("{} selected", n) : core::Str{"None selected"};
    };
    install_row.run = [store, ctx = &context]() {
        const auto res = store->InstallSelected();
        ++ctx->state_revision;
        EmitToast(ctx->host, res.ok ? std::format("Installed {} pack(s)", res.installed.size()) : res.error, !res.ok);
    };
    builder.Add(std::move(install_row));

    MenuRow update_row{};
    update_row.kind = MenuRowKind::Action;
    update_row.id = "mod_store.update_all";
    update_row.label = "Update All";
    update_row.help = "Update all installed packs that have newer store releases.";
    update_row.enabled = summary.update_available_count > 0u;
    update_row.detail = [n = summary.update_available_count]() {
        return n > 0u ? std::format("{} updates", n) : core::Str{"Up to date"};
    };
    update_row.run = [store, ctx = &context]() {
        const auto res = store->UpdateAll();
        ++ctx->state_revision;
        EmitToast(ctx->host, res.ok ? std::format("Updated {} pack(s)", res.installed.size()) : res.error, !res.ok);
    };
    builder.Add(std::move(update_row));

    MenuRow refresh_row{};
    refresh_row.kind = MenuRowKind::Action;
    refresh_row.id = "mod_store.refresh";
    refresh_row.label = "Refresh Store";
    refresh_row.help = "Fetch configured mod catalogs and rescan installed archives.";
    refresh_row.detail = [n = store->CatalogEntries().size()]() { return std::format("{} packs", n); };
    refresh_row.run = [store, ctx = &context]() {
        const auto res = store->RefreshCatalogs();
        (void)store->ScanInstalled();
        ++ctx->state_revision;
        const core::Str msg = res.ok ? std::format("Loaded {} pack(s)", res.entries_loaded)
                                     : (res.errors.empty() ? core::Str{"Refresh failed"} : res.errors.front());
        EmitToast(ctx->host, msg, !res.ok);
    };
    builder.Add(std::move(refresh_row));
    builder.EndGroup();
}

[[nodiscard]] MenuRow MakeModStorePackRow(const updater::ModStoreItem& item, MenuContext& context,
                                          updater::ModStoreService* store) {
    MenuRow row{};
    row.kind = MenuRowKind::Value;
    row.toggle = true;
    row.id = "mod_store.pack." + item.entry.id;
    row.label = item.entry.name.empty() ? item.entry.id : item.entry.name;
    row.help = item.entry.description;
    if (!item.status_reason.empty()) {
        if (!row.help.empty()) row.help += " ";
        row.help += "(" + item.status_reason + ")";
    }
    row.min_value = 0;
    row.max_value = 1;
    row.options = {"", "Selected"};
    row.enabled = (item.status != updater::ModStoreItemStatus::Incompatible);
    row.badges.emplace_back(StatusBadgeText(item.status));
    if (item.selected) row.badges.emplace_back("[Selected]");

    core::Str detail_text = FormatStoreItemDetail(item);
    row.detail = [text = std::move(detail_text)]() { return text; };

    const core::Str mod_id = item.entry.id;
    row.get = [store, mod_id]() -> core::i32 { return store->IsSelected(mod_id) ? 1 : 0; };
    row.set = [store, ctx = &context, mod_id](core::i32 val) {
        store->SetSelected(mod_id, val != 0);
        ++ctx->state_revision;
    };

    if (item.status == updater::ModStoreItemStatus::Installed) {
        row.secondary_label = "Uninstall";
        row.secondary_run = [store, ctx = &context, mod_id]() {
            const auto res = store->Uninstall(mod_id);
            ++ctx->state_revision;
            EmitToast(ctx->host, res ? std::format("Uninstalled {}", mod_id) : res.error(), !res);
        };
    } else if (item.status == updater::ModStoreItemStatus::UpdateAvailable) {
        row.secondary_label = "Update";
        row.secondary_run = [store, ctx = &context, mod_id]() {
            const std::array<core::Str, 1u> ids{mod_id};
            const auto res = store->UpdateMods(ids);
            ++ctx->state_revision;
            EmitToast(ctx->host, res.ok ? std::format("Updated {}", mod_id) : res.error, !res.ok);
        };
    } else if (item.status == updater::ModStoreItemStatus::Available) {
        row.secondary_label = "Install";
        row.secondary_run = [store, ctx = &context, mod_id]() {
            const std::array<core::Str, 1u> ids{mod_id};
            const auto res = store->InstallBatch(ids);
            ++ctx->state_revision;
            EmitToast(ctx->host, res.ok ? std::format("Installed {}", mod_id) : res.error, !res.ok);
        };
    }
    return row;
}

void BuildSystemModStorePage(PageBuilder& builder, MenuContext& context) {
    updater::ModStoreService* store = context.mod_store;
    if (store == nullptr) {
        builder.Empty("Mod Store Unavailable", "Connect a mod store service to browse and install packs.");
        return;
    }

    AddModStoreToolbarRows(builder, context, store);

    builder.BeginGroup("Catalog Packs", "mod_store.packs");
    const std::vector<updater::ModStoreItem> items = store->Query(updater::ModStoreQuery{
        .category = context.mod_store_category,
        .search_text = context.mod_store_search,
    });
    if (items.empty()) {
        builder.Empty("No Matching Packs", "Adjust the category filter or refresh the store.");
        builder.EndGroup();
        return;
    }
    for (const updater::ModStoreItem& item : items) {
        builder.Add(MakeModStorePackRow(item, context, store));
    }
    builder.EndGroup();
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
        .build = BuildSystemModsPage,
    });
    registry.AddPage(PageSpec{
        .id = "system.mod_store",
        .tab_id = "system",
        .parent_id = "system",
        .label_key = "ui.page.system.mod_store",
        .title = "Mod Store",
        .order = kOrderSystemModStore,
        .build = BuildSystemModStorePage,
    });
}

} // namespace client::ui
