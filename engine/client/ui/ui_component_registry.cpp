#include <engine/client/ui/ui_component_registry.hpp>

#include <algorithm>
#include <cctype>
#include <utility>
#include <vector>

namespace client::ui {
namespace {

using AttrList = std::vector<std::pair<core::Str, core::Str>>;

[[nodiscard]] bool IsSpace(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

[[nodiscard]] bool IsIdentChar(char c) noexcept {
    const auto u = static_cast<unsigned char>(c);
    return std::isalnum(u) != 0 || c == '-' || c == '_';
}

[[nodiscard]] core::Str EscapeXmlAttr(core::StrView raw) {
    core::Str out;
    out.reserve(raw.size());
    for (const char c : raw) {
        switch (c) {
        case '&':
            out.append("&amp;");
            break;
        case '"':
            out.append("&quot;");
            break;
        case '<':
            out.append("&lt;");
            break;
        case '>':
            out.append("&gt;");
            break;
        default:
            out.push_back(c);
            break;
        }
    }
    return out;
}

[[nodiscard]] AttrList ParseAttributes(core::StrView attr_text) {
    AttrList attrs;
    core::usize i = 0u;
    const core::usize n = attr_text.size();
    while (i < n) {
        while (i < n && IsSpace(attr_text[i])) ++i;
        const core::usize name_start = i;
        while (i < n && IsIdentChar(attr_text[i])) ++i;
        if (i == name_start) {
            ++i;
            continue;
        }
        core::Str name{attr_text.substr(name_start, i - name_start)};
        while (i < n && IsSpace(attr_text[i])) ++i;
        core::Str val{};
        if (i < n && attr_text[i] == '=') {
            ++i;
            while (i < n && IsSpace(attr_text[i])) ++i;
            if (i < n && (attr_text[i] == '"' || attr_text[i] == '\'')) {
                const char quote = attr_text[i++];
                const core::usize val_start = i;
                while (i < n && attr_text[i] != quote) ++i;
                val.assign(attr_text.substr(val_start, i - val_start));
                if (i < n) ++i;
            } else {
                const core::usize val_start = i;
                while (i < n && !IsSpace(attr_text[i])) ++i;
                val.assign(attr_text.substr(val_start, i - val_start));
            }
        }
        attrs.emplace_back(std::move(name), std::move(val));
    }
    return attrs;
}

[[nodiscard]] core::Opt<core::StrView> FindAttr(const AttrList& attrs, core::StrView key) noexcept {
    for (const auto& [k, v] : attrs) {
        if (k == key) return v;
    }
    return std::nullopt;
}

[[nodiscard]] core::Opt<core::usize> FindTagEnd(core::StrView text, core::usize start) noexcept {
    char quote = '\0';
    for (core::usize i = start; i < text.size(); ++i) {
        const char c = text[i];
        if (quote != '\0') {
            if (c == quote) quote = '\0';
            continue;
        }
        if (c == '"' || c == '\'') {
            quote = c;
        } else if (c == '>') {
            return i;
        }
    }
    return std::nullopt;
}

[[nodiscard]] core::Opt<core::usize> FindMatchingCloseTag(core::StrView text, core::StrView tag,
                                                          core::usize after_open) noexcept {
    core::u32 nesting = 1u;
    core::usize pos = after_open;
    while (pos < text.size()) {
        const core::usize lt = text.find('<', pos);
        if (lt == core::StrView::npos) return std::nullopt;
        const core::Opt<core::usize> gt = FindTagEnd(text, lt + 1u);
        if (!gt.has_value()) return std::nullopt;
        if (lt + 1u < *gt && text[lt + 1u] == '/') {
            const core::usize close_start = lt + 2u;
            core::usize close_end = close_start;
            while (close_end < *gt && IsIdentChar(text[close_end])) ++close_end;
            if (text.substr(close_start, close_end - close_start) == tag) {
                --nesting;
                if (nesting == 0u) return lt;
            }
        } else if (lt + 1u < *gt && IsIdentChar(text[lt + 1u])) {
            const core::usize name_start = lt + 1u;
            core::usize name_end = name_start;
            while (name_end < *gt && IsIdentChar(text[name_end])) ++name_end;
            const bool self_closing = (*gt > lt + 1u && text[*gt - 1u] == '/');
            if (!self_closing && text.substr(name_start, name_end - name_start) == tag) {
                ++nesting;
            }
        }
        pos = *gt + 1u;
    }
    return std::nullopt;
}

[[nodiscard]] core::Str ExtractInnerTagBody(core::StrView raw, core::StrView tag) {
    const core::Str open_prefix = "<" + core::Str{tag};
    const core::usize open_pos = raw.find(open_prefix);
    if (open_pos == core::StrView::npos) return {};
    const core::Opt<core::usize> open_gt = FindTagEnd(raw, open_pos + open_prefix.size());
    if (!open_gt.has_value()) return {};
    const core::Opt<core::usize> close_lt = FindMatchingCloseTag(raw, tag, *open_gt + 1u);
    if (!close_lt.has_value() || *close_lt < *open_gt + 1u) return {};
    return core::Str{raw.substr(*open_gt + 1u, *close_lt - (*open_gt + 1u))};
}

[[nodiscard]] core::Str SubstitutePropsAndSlot(core::StrView tmpl, const AttrList& attrs, core::StrView slot_content) {
    core::Str out;
    out.reserve(tmpl.size() + slot_content.size());
    core::usize i = 0u;
    const core::usize n = tmpl.size();
    while (i < n) {
        // Substitute {{prop.key}} or {{prop.key|default}} without touching Rml data bindings {{model.x}}.
        if (i + 7u < n && tmpl.substr(i, 7u) == "{{prop.") {
            const core::usize close = tmpl.find("}}", i + 7u);
            if (close != core::StrView::npos) {
                const core::StrView expr = tmpl.substr(i + 7u, close - (i + 7u));
                const core::usize pipe = expr.find('|');
                const core::StrView key = pipe == core::StrView::npos ? expr : expr.substr(0u, pipe);
                const core::StrView fallback = pipe == core::StrView::npos ? core::StrView{} : expr.substr(pipe + 1u);
                if (const auto hit = FindAttr(attrs, key); hit.has_value()) {
                    out.append(EscapeXmlAttr(*hit));
                } else {
                    out.append(fallback);
                }
                i = close + 2u;
                continue;
            }
        }
        // Substitute <slot /> or <slot></slot>.
        if (tmpl[i] == '<' && i + 5u < n && tmpl.substr(i, 5u) == "<slot") {
            const char next = tmpl[i + 5u];
            if (IsSpace(next) || next == '/' || next == '>') {
                if (const core::Opt<core::usize> gt = FindTagEnd(tmpl, i + 5u); gt.has_value()) {
                    if (tmpl[*gt - 1u] == '/') {
                        out.append(slot_content);
                        i = *gt + 1u;
                        continue;
                    }
                    if (const core::Opt<core::usize> close_lt = FindMatchingCloseTag(tmpl, "slot", *gt + 1u);
                        close_lt.has_value()) {
                        if (const core::Opt<core::usize> close_gt = FindTagEnd(tmpl, *close_lt + 1u);
                            close_gt.has_value()) {
                            out.append(slot_content);
                            i = *close_gt + 1u;
                            continue;
                        }
                    }
                }
            }
        }
        out.push_back(tmpl[i++]);
    }
    return out;
}

} // namespace

core::Str ComponentRegistry::NormalizeTagName(core::StrView raw_name) {
    core::Str clean;
    clean.reserve(raw_name.size() + 3u);
    for (const char c : raw_name) {
        if (c == '_') {
            clean.push_back('-');
        } else if (IsIdentChar(c)) {
            clean.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    if (clean.empty()) return {};
    if (!clean.starts_with("ui-")) clean.insert(0u, "ui-");
    return clean;
}

bool ComponentRegistry::RegisterFromMarkup(core::StrView fallback_name, core::StrView raw_markup,
                                           core::u32 owner_pack_id, core::u64 generation) {
    if (raw_markup.empty()) return false;

    core::Str declared_name{fallback_name};
    core::Str body{};

    if (const core::usize comp_pos = raw_markup.find("<component"); comp_pos != core::StrView::npos) {
        if (const core::Opt<core::usize> gt = FindTagEnd(raw_markup, comp_pos + 10u); gt.has_value()) {
            const AttrList attrs = ParseAttributes(raw_markup.substr(comp_pos + 10u, *gt - (comp_pos + 10u)));
            if (const auto name = FindAttr(attrs, "name"); name.has_value() && !name->empty()) {
                declared_name.assign(*name);
            }
            body = ExtractInnerTagBody(raw_markup, "component");
        }
    } else if (const core::usize tmpl_pos = raw_markup.find("<template"); tmpl_pos != core::StrView::npos) {
        if (const core::Opt<core::usize> gt = FindTagEnd(raw_markup, tmpl_pos + 9u); gt.has_value()) {
            const AttrList attrs = ParseAttributes(raw_markup.substr(tmpl_pos + 9u, *gt - (tmpl_pos + 9u)));
            if (const auto name = FindAttr(attrs, "name"); name.has_value() && !name->empty()) {
                declared_name.assign(*name);
            }
            body = ExtractInnerTagBody(raw_markup, "body");
            if (body.empty()) body = ExtractInnerTagBody(raw_markup, "template");
        }
    } else {
        body.assign(raw_markup);
    }

    const core::Str tag = NormalizeTagName(declared_name);
    if (tag.empty() || body.empty()) return false;
    m_components.insert_or_assign(tag, ComponentDef{
                                           .tag_name = tag,
                                           .body_markup = std::move(body),
                                           .owner_pack_id = owner_pack_id,
                                           .generation = generation,
                                       });
    return true;
}

core::usize ComponentRegistry::RemoveByOwner(core::u32 owner_pack_id, core::u64 generation) {
    core::usize removed = 0u;
    for (auto it = m_components.begin(); it != m_components.end();) {
        if (it->second.owner_pack_id == owner_pack_id && it->second.generation == generation) {
            it = m_components.erase(it);
            ++removed;
        } else {
            ++it;
        }
    }
    return removed;
}

void ComponentRegistry::Clear() noexcept {
    m_components.clear();
}

bool ComponentRegistry::HasComponent(core::StrView tag_name) const noexcept {
    return Find(tag_name) != nullptr;
}

const ComponentDef* ComponentRegistry::Find(core::StrView tag_name) const noexcept {
    const auto direct = m_components.find(tag_name);
    if (direct != m_components.end()) return &direct->second;
    const core::Str norm = NormalizeTagName(tag_name);
    const auto it = m_components.find(norm);
    return it != m_components.end() ? &it->second : nullptr;
}

core::Str ComponentRegistry::ExpandPass(core::StrView source, core::u32 depth, core::u32 max_depth) const {
    if (m_components.empty() || depth >= max_depth || source.find("<ui-") == core::StrView::npos) {
        return core::Str{source};
    }

    core::Str out;
    out.reserve(source.size());
    core::usize pos = 0u;
    const core::usize n = source.size();
    while (pos < n) {
        const core::usize lt = source.find("<ui-", pos);
        if (lt == core::StrView::npos) {
            out.append(source.substr(pos));
            break;
        }
        out.append(source.substr(pos, lt - pos));
        core::usize name_end = lt + 1u;
        while (name_end < n && IsIdentChar(source[name_end])) ++name_end;
        const core::StrView tag = source.substr(lt + 1u, name_end - (lt + 1u));
        const ComponentDef* def = Find(tag);
        const core::Opt<core::usize> gt = FindTagEnd(source, name_end);
        if (def == nullptr || !gt.has_value()) {
            out.push_back('<');
            pos = lt + 1u;
            continue;
        }
        const bool self_closing = (*gt > name_end && source[*gt - 1u] == '/');
        const core::usize attr_end = self_closing ? (*gt - 1u) : *gt;
        const AttrList attrs = ParseAttributes(source.substr(name_end, attr_end - name_end));

        core::StrView slot_content{};
        core::usize next_pos = *gt + 1u;
        if (!self_closing) {
            const core::Opt<core::usize> close_lt = FindMatchingCloseTag(source, tag, *gt + 1u);
            if (!close_lt.has_value()) {
                out.append(source.substr(lt, *gt - lt + 1u));
                pos = *gt + 1u;
                continue;
            }
            const core::Opt<core::usize> close_gt = FindTagEnd(source, *close_lt + 1u);
            if (!close_gt.has_value()) {
                out.append(source.substr(lt));
                break;
            }
            slot_content = source.substr(*gt + 1u, *close_lt - (*gt + 1u));
            next_pos = *close_gt + 1u;
        }

        const core::Str expanded_slot = ExpandPass(slot_content, depth + 1u, max_depth);
        const core::Str instantiated = SubstitutePropsAndSlot(def->body_markup, attrs, expanded_slot);
        out.append(ExpandPass(instantiated, depth + 1u, max_depth));
        pos = next_pos;
    }
    return out;
}

core::Str ComponentRegistry::ExpandMarkup(core::StrView source_markup, core::u32 max_depth) const {
    return ExpandPass(source_markup, 0u, max_depth);
}

} // namespace client::ui
