#include <engine/client/ui/menu_registry.hpp>

#include <utility>

namespace client::ui {

namespace {

[[nodiscard]] MenuRow MakeRow(MenuRowKind kind, core::Str id, core::Str label, core::Str help = {},
                              core::Str badge = {}) {
    MenuRow row{};
    row.kind = kind;
    row.id = std::move(id);
    row.label = std::move(label);
    row.help = std::move(help);
    if (!badge.empty()) row.badges.push_back(std::move(badge));
    return row;
}

} // namespace

PageBuilder::PageBuilder(MenuContext& context, PageLayoutKind layout, bool collapse_advanced,
                         const PageRegistry* registry)
    : m_context(context), m_layout(layout), m_collapse_advanced(collapse_advanced), m_registry(registry) {}

void PageBuilder::FlushGroup() {
    if (m_pending_group_title.empty()) return;
    core::Str id = m_pending_group_id.empty() ? ("group:" + m_pending_group_title) : std::move(m_pending_group_id);
    m_rows.push_back(MakeRow(MenuRowKind::Header, std::move(id), std::move(m_pending_group_title)));
    m_pending_group_title.clear();
    m_pending_group_id.clear();
}

void PageBuilder::Add(MenuRow row) {
    if (!row.visible) return;
    FlushGroup();
    m_rows.push_back(std::move(row));
}

void PageBuilder::Header(core::Str label, core::Str id) {
    EndGroup();
    core::Str row_id = id.empty() ? ("header:" + label) : std::move(id);
    m_rows.push_back(MakeRow(MenuRowKind::Header, std::move(row_id), std::move(label)));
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
    if (!m_context.build_setting_row) return false;
    core::Opt<MenuRow> maybe_row = m_context.build_setting_row(setting_id, m_context.modified_only);
    if (!maybe_row.has_value() || !maybe_row->visible) return false;
    MenuRow row = std::move(*maybe_row);
    if (row.setting_id.empty()) row.setting_id = core::Str(setting_id);
    if (row.id.empty()) row.id = core::Str(setting_id);
    if (m_collapse_advanced && row.advanced) {
        m_advanced_rows.push_back(std::move(row));
        return true;
    }
    Add(std::move(row));
    return true;
}

void PageBuilder::Settings(std::initializer_list<core::StrView> ids) {
    for (const core::StrView id : ids) (void)Setting(id);
}

void PageBuilder::Link(core::Str label, core::Str page_id, std::function<core::Str()> detail, core::Str help,
                       core::Str badge) {
    MenuRow row = MakeRow(MenuRowKind::Link, "link:" + page_id, std::move(label), std::move(help), std::move(badge));
    row.detail = std::move(detail);
    row.link_page = std::move(page_id);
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
            if (title.empty()) title = PageRegistry::LocalizedTitle(*spec, m_context);
            help = PageRegistry::LocalizedHelp(*spec, m_context);
        }
    }
    if (title.empty()) title = core::Str(page_id);
    Link(std::move(title), core::Str(page_id), std::move(detail), std::move(help), std::move(badge));
}

void PageBuilder::Action(core::Str label, std::function<void()> run, std::function<core::Str()> detail,
                         core::Str confirm, core::Str help, core::Str badge) {
    MenuRow row = MakeRow(MenuRowKind::Action, {}, std::move(label), std::move(help), std::move(badge));
    row.confirm = std::move(confirm);
    row.detail = std::move(detail);
    row.run = std::move(run);
    Add(std::move(row));
}

void PageBuilder::Expander(core::Str label, core::Str key, bool default_open, core::Str help,
                           std::function<core::Str()> detail) {
    const auto open = m_context.expander_open;
    const auto toggle = m_context.expander_toggle;
    MenuRow row = MakeRow(MenuRowKind::Expander, "expander:" + key, std::move(label), std::move(help));
    row.expanded = open ? open(key, default_open) : m_context.advanced_open;
    row.detail = std::move(detail);
    row.run = [toggle, key = std::move(key), default_open]() {
        if (toggle) toggle(key, default_open);
    };
    Add(std::move(row));
}

void PageBuilder::Empty(core::Str title, core::Str help) {
    EndGroup();
    Str id = "empty:" + title;
    m_rows.push_back(MakeRow(MenuRowKind::Header, std::move(id), std::move(title), std::move(help)));
}

void PageBuilder::Filter(core::Str id, core::Str label, core::Span<const core::StrView> options,
                         std::function<core::i32()> get, std::function<void(core::i32)> set, core::Str help) {
    if (options.empty()) return;
    MenuRow row = MakeRow(MenuRowKind::Value, std::move(id), std::move(label), std::move(help));
    row.min_value = 0;
    row.max_value = static_cast<core::i32>(options.size()) - 1;
    row.step = 1;
    row.options.reserve(options.size());
    for (const core::StrView option : options) row.options.emplace_back(option);
    row.get = std::move(get);
    const core::i32 max_index = row.max_value;
    row.set = [setter = std::move(set), max_index](core::i32 next) {
        if (!setter) return;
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
    MenuRow filter = MakeRow(MenuRowKind::Value, "ui.modified_only", "Modified Only",
                             "Show only settings changed from their defaults.");
    filter.toggle = true;
    filter.min_value = 0;
    filter.max_value = 1;
    filter.options = {"Off", "On"};
    filter.get = [current]() -> core::i32 { return current ? 1 : 0; };
    filter.set = [setter](core::i32 value) {
        if (setter) setter(value != 0);
    };
    Add(std::move(filter));
}

void PageBuilder::FlushAdvanced() {
    EndGroup();
    if (m_advanced_rows.empty()) return;
    MenuRow expander = MakeRow(MenuRowKind::Expander, "ui.advanced", "Advanced", "Show advanced settings.");
    expander.expanded = m_context.advanced_open;
    const core::usize count = m_advanced_rows.size();
    core::Str count_label = std::to_string(count) + (count == 1u ? " setting" : " settings");
    expander.detail = [label = std::move(count_label)]() { return label; };
    const auto toggle = m_context.toggle_advanced;
    expander.run = [toggle]() {
        if (toggle) toggle();
    };
    m_rows.push_back(std::move(expander));
    if (m_context.advanced_open) {
        for (MenuRow& row : m_advanced_rows) m_rows.push_back(std::move(row));
    }
    m_advanced_rows.clear();
}

} // namespace client::ui
