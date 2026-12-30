#include <engine/core/i18n/catalog.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/utf8.hpp>

#include <algorithm>
#include <mutex>
#include <utility>

namespace core::i18n {

namespace {

[[nodiscard]] Str JoinTableKey(StrView prefix, StrView key) {
    if (prefix.empty()) return Str{key};
    Str full;
    full.reserve(prefix.size() + 1u + key.size());
    full.append(prefix);
    full.push_back('.');
    full.append(key);
    return full;
}

[[nodiscard]] bool IsMetadataKey(StrView key) noexcept {
    return key == "version" || key == "schema" || key == "schema_version" || key == "language" || key == "locale" ||
           key == "fallback" || key == "source_kind";
}

[[nodiscard]] bool HasValidSchemaVersion(const core::toml::Table& parsed) noexcept {
    return parsed.GetI64("version") == Opt<i64>{kCatalogSchemaVersion} ||
           parsed.GetI64("schema") == Opt<i64>{kCatalogSchemaVersion} ||
           parsed.GetI64("schema_version") == Opt<i64>{kCatalogSchemaVersion};
}

[[nodiscard]] Expected<void, Str> ParseManifestMeta(const core::toml::Table& parsed, CatalogManifestMeta& out) {
    out = {};
    for (const StrView key : {StrView{"language"}, StrView{"locale"}}) {
        if (const auto* node = parsed.find(key)) {
            const auto tag = node->AsString();
            if (!tag.has_value()) return std::unexpected(Str{"manifest "} + Str{key} + " must be a string");
            const auto parsed_loc = LocaleId::Parse(*tag);
            if (!parsed_loc.has_value()) {
                return std::unexpected(Str{"invalid manifest locale tag: "} + Str{*tag});
            }
            out.language = *parsed_loc;
        }
    }

    if (const auto* fb_node = parsed.find("fallback")) {
        if (const auto single = fb_node->AsString(); single.has_value()) {
            const auto loc = LocaleId::Parse(*single);
            if (!loc.has_value()) return std::unexpected(Str{"invalid fallback locale tag: "} + Str{*single});
            out.fallback.push_back(*loc);
        } else if (const auto* arr = fb_node->AsArray()) {
            for (const auto& elem : *arr) {
                const auto tag = elem.AsString();
                if (!tag.has_value()) return std::unexpected(Str{"fallback array entries must be strings"});
                const auto loc = LocaleId::Parse(*tag);
                if (!loc.has_value()) return std::unexpected(Str{"invalid fallback locale tag: "} + Str{*tag});
                out.fallback.push_back(*loc);
            }
        } else {
            return std::unexpected(Str{"manifest fallback must be a locale string or array of locale strings"});
        }
    }

    if (const auto* sk_node = parsed.find("source_kind")) {
        const auto kind_str = sk_node->AsString();
        if (!kind_str.has_value()) return std::unexpected(Str{"manifest source_kind must be a string"});
        const auto parsed_kind = ParseSourceKind(*kind_str);
        if (!parsed_kind.has_value()) {
            return std::unexpected(Str{"invalid source_kind (expected original or user-owned): "} + Str{*kind_str});
        }
        out.source_kind = *parsed_kind;
    }

    return {};
}

[[nodiscard]] Expected<void, Str> FlattenTable(const core::toml::Table& table, StrView prefix, usize depth,
                                               core::StringMap<Str>& out) {
    if (depth > kMaxTableDepth) {
        return std::unexpected(Str{"catalog nesting depth exceeds limit"});
    }
    for (const auto& [key, value] : table.entries) {
        Str full_key = JoinTableKey(prefix, key);
        if (const auto* nested = value.AsTable()) {
            if (auto ok = FlattenTable(*nested, full_key, depth + 1u, out); !ok) return ok;
            continue;
        }
        const auto translated = value.AsString();
        if (!translated.has_value()) {
            return std::unexpected(Str{"catalog entry must be a string: "} + full_key);
        }
        if (!ValidKey(full_key)) {
            return std::unexpected(Str{"invalid catalog key: "} + full_key);
        }
        if (!ValidValue(*translated)) {
            return std::unexpected(Str{"invalid UTF-8 or forbidden control code in value for key: "} + full_key);
        }
        if (!out.try_emplace(std::move(full_key), Str{*translated}).second) {
            return std::unexpected(Str{"duplicate catalog key: "} + key);
        }
    }
    return {};
}

[[nodiscard]] Expected<void, Str> ParseCatalogRoot(const core::toml::Table& parsed, core::StringMap<Str>& out) {
    bool found_any_table = false;
    if (const auto* strings_node = parsed.find("strings")) {
        const auto* strings_tbl = strings_node->AsTable();
        if (strings_tbl == nullptr) return std::unexpected(Str{"[strings] must be a TOML table"});
        found_any_table = true;
        if (auto ok = FlattenTable(*strings_tbl, {}, 0u, out); !ok) return ok;
    }

    for (const auto& [key, node] : parsed.entries) {
        if (key == "strings" || IsMetadataKey(key)) continue;
        const auto* subtable = node.AsTable();
        if (subtable == nullptr) {
            return std::unexpected(Str{"unexpected top-level non-table key: "} + key);
        }
        if (!ValidKey(key)) {
            return std::unexpected(Str{"invalid domain table key: "} + key);
        }
        if (auto ok = FlattenTable(*subtable, key, 0u, out); !ok) return ok;
        found_any_table = true;
    }

    if (!found_any_table) {
        return std::unexpected(Str{"catalog contains no [strings] or domain tables"});
    }
    return {};
}

} // namespace

StrView SourceKindName(CatalogSourceKind kind) noexcept {
    switch (kind) {
    case CatalogSourceKind::Original:
        return "original";
    case CatalogSourceKind::UserOwned:
        return "user-owned";
    }
    return "original";
}

Opt<CatalogSourceKind> ParseSourceKind(StrView text) noexcept {
    if (text == "original") return CatalogSourceKind::Original;
    if (text == "user-owned") return CatalogSourceKind::UserOwned;
    return std::nullopt;
}

bool IsUnicodeScalar(u32 cp) noexcept {
    constexpr u32 kLastScalar = 0x10FFFFu;
    constexpr u32 kFirstSurrogate = 0xD800u;
    constexpr u32 kLastSurrogate = 0xDFFFu;
    return cp <= kLastScalar && (cp < kFirstSurrogate || cp > kLastSurrogate);
}

bool ValidKey(StrView id) noexcept {
    if (id.empty() || id.size() > kMaxIdentifierBytes) return false;
    return std::ranges::all_of(id, [](c8 ch) noexcept {
        return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-';
    });
}

bool ValidValue(StrView text) noexcept {
    if (text.empty() || text.size() > kMaxTranslationBytes) return false;
    constexpr u32 kSpace = 0x20u;
    constexpr u32 kDelete = 0x7Fu;
    constexpr u32 kLastC1Control = 0x9Fu;
    constexpr u32 kReplacementChar = 0xFFFDu;

    usize pos = 0u;
    while (pos < text.size()) {
        const u32 cp = core::DecodeUtf8Next(text, pos);
        if (!IsUnicodeScalar(cp) || cp < kSpace || (cp >= kDelete && cp <= kLastC1Control) || cp == kReplacementChar) {
            return false;
        }
    }
    return true;
}

bool ValidEntry(StrView id, StrView value) noexcept {
    return ValidKey(id) && ValidValue(value);
}

Expected<void, Str> StringTable::ParseToml(StrView data, CatalogManifestMeta* out_meta) {
    if (data.size() > kMaxCatalogBytes) {
        return std::unexpected(Str{"catalog exceeds 16 MiB size limit"});
    }
    auto parsed = core::toml::ParseText(data);
    if (!parsed) return std::unexpected(Str{"invalid TOML catalog: "} + parsed.error());
    if (!HasValidSchemaVersion(*parsed)) {
        return std::unexpected(Str{"catalog requires version = 1 (or schema = 1 / schema_version = 1)"});
    }

    CatalogManifestMeta meta{};
    if (auto meta_ok = ParseManifestMeta(*parsed, meta); !meta_ok) return meta_ok;

    core::StringMap<Str> entries{};
    if (auto root_ok = ParseCatalogRoot(*parsed, entries); !root_ok) return root_ok;

    m_entries = std::move(entries);
    if (out_meta != nullptr) *out_meta = std::move(meta);
    return {};
}

Expected<void, Str> StringTable::MergeToml(StrView data, usize& remaining_bytes, bool allow_override,
                                           CatalogManifestMeta* out_meta) {
    if (data.size() > remaining_bytes || data.size() > kMaxCatalogBytes) {
        return std::unexpected(Str{"catalog merge exceeds aggregate size limit"});
    }
    StringTable parsed{};
    CatalogManifestMeta meta{};
    if (auto ok = parsed.ParseToml(data, &meta); !ok) return ok;

    if (!allow_override) {
        for (const auto& [key, _] : parsed.m_entries) {
            if (m_entries.contains(key)) {
                return std::unexpected(Str{"duplicate key during merge: "} + key);
            }
        }
    }

    remaining_bytes -= data.size();
    for (auto& [key, value] : parsed.m_entries) {
        m_entries.insert_or_assign(key, std::move(value));
    }
    if (out_meta != nullptr) *out_meta = std::move(meta);
    return {};
}

void StringTable::AssignEntries(Span<const CatalogEntry> entries) {
    m_entries.clear();
    m_entries.reserve(entries.size());
    for (const auto& [key, value] : entries) {
        if (ValidEntry(key, value)) {
            m_entries.insert_or_assign(key, value);
        }
    }
}

void StringTable::InsertOrAssign(Str key, Str value) {
    m_entries.insert_or_assign(std::move(key), std::move(value));
}

Opt<StrView> StringTable::TryFind(StrView id) const noexcept {
    const auto it = m_entries.find(id);
    if (it == m_entries.end()) return std::nullopt;
    return StrView{it->second};
}

bool StringTable::ContainsPrefix(StrView prefix) const noexcept {
    for (const auto& [key, _] : m_entries) {
        if (key.starts_with(prefix)) return true;
    }
    return false;
}

bool StringTable::operator==(const StringTable& other) const noexcept {
    if (m_entries.size() != other.m_entries.size()) return false;
    for (const auto& [key, value] : m_entries) {
        const auto it = other.m_entries.find(key);
        if (it == other.m_entries.end() || it->second != value) return false;
    }
    return true;
}

StrView CatalogSnapshot::Text(StrView id, StrView fallback) const noexcept {
    if (const auto hit = script_strings.TryFind(id); hit.has_value()) return *hit;
    if (const auto hit = mod_strings.TryFind(id); hit.has_value()) return *hit;
    if (const auto hit = local_strings.TryFind(id); hit.has_value()) return *hit;
    for (const LocaleCatalogLayer& layer : locale_chain) {
        if (const auto hit = layer.strings.TryFind(id); hit.has_value()) return *hit;
    }
    if (const auto hit = fallback_strings.TryFind(id); hit.has_value()) return *hit;
    return fallback;
}

bool CatalogSnapshot::ContainsPrefix(StrView prefix) const noexcept {
    if (script_strings.ContainsPrefix(prefix) || mod_strings.ContainsPrefix(prefix) ||
        local_strings.ContainsPrefix(prefix) || fallback_strings.ContainsPrefix(prefix)) {
        return true;
    }
    return std::ranges::any_of(locale_chain, [prefix](const LocaleCatalogLayer& layer) noexcept {
        return layer.strings.ContainsPrefix(prefix);
    });
}

bool CatalogSnapshot::HasTranslations() const noexcept {
    if (!script_strings.Empty() || !mod_strings.Empty() || !local_strings.Empty() || !fallback_strings.Empty()) {
        return true;
    }
    return std::ranges::any_of(locale_chain,
                               [](const LocaleCatalogLayer& layer) noexcept { return !layer.strings.Empty(); });
}

LocalizationCatalog::LocalizationCatalog() : m_snapshot(std::make_shared<CatalogSnapshot>()) {}

std::shared_ptr<const CatalogSnapshot> LocalizationCatalog::Snapshot() const {
    std::shared_lock lock{m_mutex};
    return m_snapshot;
}

void LocalizationCatalog::RebuildLocaleChainLocked(CatalogSnapshot& next) const {
    next.locale_chain.clear();
    next.active_meta = {};
    if (next.active_locale.Empty()) return;

    std::vector<LocaleId> order = next.active_locale.ParentChain();
    const auto active_it = m_locale_registry.find(next.active_locale.Canonical());
    if (active_it != m_locale_registry.end()) {
        next.active_meta = active_it->second.meta;
        for (const LocaleId& declared_fb : active_it->second.meta.fallback) {
            for (const LocaleId& parent : declared_fb.ParentChain()) {
                if (std::ranges::find(order, parent) == order.end()) {
                    order.push_back(parent);
                }
            }
        }
    }

    for (const LocaleId& target : order) {
        const auto found = m_locale_registry.find(target.Canonical());
        if (found == m_locale_registry.end()) continue;
        next.locale_chain.push_back(LocaleCatalogLayer{
            .locale = found->second.locale,
            .meta = found->second.meta,
            .strings = found->second.strings,
        });
    }
}

void LocalizationCatalog::SetScriptEntries(Span<const CatalogEntry> entries) {
    std::unique_lock lock{m_mutex};
    auto next = std::make_shared<CatalogSnapshot>(*m_snapshot);
    next->script_strings.AssignEntries(entries);
    const u64 rev = m_content_revision.fetch_add(1u, std::memory_order_acq_rel) + 1u;
    next->content_revision = rev;
    m_snapshot = std::move(next);
}

Expected<void, Str> LocalizationCatalog::ApplyModToml(StrView data) {
    StringTable parsed{};
    if (!data.empty()) {
        if (auto ok = parsed.ParseToml(data); !ok) return ok;
    }
    std::unique_lock lock{m_mutex};
    auto next = std::make_shared<CatalogSnapshot>(*m_snapshot);
    next->mod_strings = std::move(parsed);
    const u64 rev = m_content_revision.fetch_add(1u, std::memory_order_acq_rel) + 1u;
    next->content_revision = rev;
    m_snapshot = std::move(next);
    return {};
}

Expected<void, Str> LocalizationCatalog::ApplyLocalToml(StrView data) {
    StringTable parsed{};
    if (!data.empty()) {
        if (auto ok = parsed.ParseToml(data); !ok) return ok;
    }
    std::unique_lock lock{m_mutex};
    auto next = std::make_shared<CatalogSnapshot>(*m_snapshot);
    next->local_strings = std::move(parsed);
    const u64 rev = m_content_revision.fetch_add(1u, std::memory_order_acq_rel) + 1u;
    next->content_revision = rev;
    m_snapshot = std::move(next);
    return {};
}

Expected<void, Str> LocalizationCatalog::RegisterLocaleToml(const LocaleId& locale, StrView data) {
    if (locale.Empty()) return std::unexpected(Str{"cannot register empty locale"});
    StringTable parsed{};
    CatalogManifestMeta meta{};
    if (auto ok = parsed.ParseToml(data, &meta); !ok) return ok;
    if (meta.language.Empty()) meta.language = locale;

    std::unique_lock lock{m_mutex};
    m_locale_registry.insert_or_assign(locale.Canonical(), RegisteredLocale{
                                                               .locale = locale,
                                                               .meta = std::move(meta),
                                                               .strings = std::move(parsed),
                                                           });
    if (!m_snapshot->active_locale.Empty()) {
        auto next = std::make_shared<CatalogSnapshot>(*m_snapshot);
        RebuildLocaleChainLocked(*next);
        const u64 rev = m_content_revision.fetch_add(1u, std::memory_order_acq_rel) + 1u;
        next->content_revision = rev;
        m_snapshot = std::move(next);
    }
    return {};
}

Expected<void, Str> LocalizationCatalog::SetFallbackToml(StrView data) {
    StringTable parsed{};
    if (!data.empty()) {
        if (auto ok = parsed.ParseToml(data); !ok) return ok;
    }
    std::unique_lock lock{m_mutex};
    auto next = std::make_shared<CatalogSnapshot>(*m_snapshot);
    next->fallback_strings = std::move(parsed);
    const u64 rev = m_content_revision.fetch_add(1u, std::memory_order_acq_rel) + 1u;
    next->content_revision = rev;
    m_snapshot = std::move(next);
    return {};
}

bool LocalizationCatalog::SetActiveLocale(const LocaleId& locale) {
    if (locale.Empty()) return false;
    std::unique_lock lock{m_mutex};
    auto next = std::make_shared<CatalogSnapshot>(*m_snapshot);
    next->active_locale = locale;
    next->active_locale_tag = locale.Canonical();
    RebuildLocaleChainLocked(*next);
    const u64 rev = m_content_revision.fetch_add(1u, std::memory_order_acq_rel) + 1u;
    next->content_revision = rev;
    m_snapshot = std::move(next);
    return true;
}

bool LocalizationCatalog::SetActiveLocaleTag(StrView tag) {
    const auto parsed = LocaleId::Parse(tag);
    if (!parsed.has_value()) return false;
    return SetActiveLocale(*parsed);
}

u64 LocalizationCatalog::BumpFontRevision() {
    std::unique_lock lock{m_mutex};
    auto next = std::make_shared<CatalogSnapshot>(*m_snapshot);
    const u64 rev = m_font_revision.fetch_add(1u, std::memory_order_acq_rel) + 1u;
    next->font_revision = rev;
    m_snapshot = std::move(next);
    return rev;
}

Str LocalizationCatalog::Resolve(StrView id, StrView fallback) const {
    const auto snap = Snapshot();
    return Str{snap->Text(id, fallback)};
}

FormatResult LocalizationCatalog::Format(StrView id, Span<const FormatArg> args, StrView fallback) const {
    const auto snap = Snapshot();
    const StrView pattern = snap->Text(id, fallback);
    return FormatMessage(pattern, snap->active_locale, args);
}

bool LocalizationCatalog::ContainsPrefix(StrView prefix) const {
    const auto snap = Snapshot();
    return snap->ContainsPrefix(prefix);
}

Str LocalizationCatalog::ActiveLocaleTag() const {
    const auto snap = Snapshot();
    return snap->active_locale_tag;
}

} // namespace core::i18n
