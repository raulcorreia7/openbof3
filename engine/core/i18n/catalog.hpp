#pragma once

// Engine-generic UTF-8 TOML localization catalog with layered precedence, additive manifest
// provenance metadata, strict UTF-8/control validation, and independent atomic content/font revisions.

#include <engine/core/i18n/format.hpp>
#include <engine/core/i18n/locale_id.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <atomic>
#include <memory>
#include <shared_mutex>
#include <utility>
#include <vector>

namespace core::i18n {

inline constexpr i64 kCatalogSchemaVersion = 1;
inline constexpr usize kMaxCatalogBytes = usize{16u} * 1024u * 1024u;
inline constexpr usize kMaxTotalTableBytes = usize{64u} * 1024u * 1024u;
inline constexpr usize kMaxIdentifierBytes = 256u;
inline constexpr usize kMaxTranslationBytes = 8192u;
inline constexpr usize kMaxTableDepth = 8u;

using CatalogEntry = std::pair<Str, Str>;

enum class CatalogSourceKind : u8 {
    Original = 0,
    UserOwned = 1,
};

[[nodiscard]] StrView SourceKindName(CatalogSourceKind kind) noexcept;
[[nodiscard]] Opt<CatalogSourceKind> ParseSourceKind(StrView text) noexcept;

struct CatalogManifestMeta {
    LocaleId language{};
    std::vector<LocaleId> fallback{};
    CatalogSourceKind source_kind = CatalogSourceKind::Original;

    [[nodiscard]] bool operator==(const CatalogManifestMeta& other) const noexcept = default;
};

[[nodiscard]] bool IsUnicodeScalar(u32 cp) noexcept;
[[nodiscard]] bool ValidKey(StrView id) noexcept;
[[nodiscard]] bool ValidValue(StrView text) noexcept;
[[nodiscard]] bool ValidEntry(StrView id, StrView value) noexcept;

class StringTable {
public:
    [[nodiscard]] Expected<void, Str> ParseToml(StrView data, CatalogManifestMeta* out_meta = nullptr);
    [[nodiscard]] Expected<void, Str> MergeToml(StrView data, usize& remaining_bytes, bool allow_override = false,
                                                CatalogManifestMeta* out_meta = nullptr);

    void AssignEntries(Span<const CatalogEntry> entries);
    void InsertOrAssign(Str key, Str value);
    void Clear() noexcept { m_entries.clear(); }

    [[nodiscard]] Opt<StrView> TryFind(StrView id) const noexcept;
    [[nodiscard]] bool ContainsPrefix(StrView prefix) const noexcept;
    [[nodiscard]] bool Empty() const noexcept { return m_entries.empty(); }
    [[nodiscard]] usize Size() const noexcept { return m_entries.size(); }
    [[nodiscard]] const core::StringMap<Str>& Entries() const noexcept { return m_entries; }

    [[nodiscard]] bool operator==(const StringTable& other) const noexcept;

private:
    core::StringMap<Str> m_entries{};
};

struct LocaleCatalogLayer {
    LocaleId locale{};
    CatalogManifestMeta meta{};
    StringTable strings{};
};

struct CatalogSnapshot {
    StringTable script_strings{};
    StringTable mod_strings{};
    StringTable local_strings{};
    std::vector<LocaleCatalogLayer> locale_chain{};
    StringTable fallback_strings{};

    LocaleId active_locale{};
    Str active_locale_tag{};
    CatalogManifestMeta active_meta{};
    u64 content_revision = 0u;
    u64 font_revision = 0u;

    // Resolves keys in precedence order:
    // script -> mod -> local -> active language chain -> fallback -> call-site fallback.
    [[nodiscard]] StrView Text(StrView id, StrView fallback = {}) const noexcept;
    [[nodiscard]] bool ContainsPrefix(StrView prefix) const noexcept;
    [[nodiscard]] bool HasTranslations() const noexcept;
};

class LocalizationCatalog {
public:
    LocalizationCatalog();

    [[nodiscard]] std::shared_ptr<const CatalogSnapshot> Snapshot() const;

    void SetScriptEntries(Span<const CatalogEntry> entries);
    [[nodiscard]] Expected<void, Str> ApplyModToml(StrView data);
    void SetModStrings(StringTable strings);
    [[nodiscard]] Expected<void, Str> ApplyLocalToml(StrView data);
    [[nodiscard]] Expected<void, Str> RegisterLocaleToml(const LocaleId& locale, StrView data);
    [[nodiscard]] Expected<void, Str> SetFallbackToml(StrView data);

    [[nodiscard]] bool SetActiveLocale(const LocaleId& locale);
    [[nodiscard]] bool SetActiveLocaleTag(StrView tag);

    u64 BumpFontRevision();

    [[nodiscard]] u64 ContentRevision() const noexcept { return m_content_revision.load(std::memory_order_acquire); }
    [[nodiscard]] u64 FontRevision() const noexcept { return m_font_revision.load(std::memory_order_acquire); }

    [[nodiscard]] Str Resolve(StrView id, StrView fallback = {}) const;
    [[nodiscard]] FormatResult Format(StrView id, Span<const FormatArg> args, StrView fallback = {}) const;
    [[nodiscard]] bool ContainsPrefix(StrView prefix) const;
    [[nodiscard]] Str ActiveLocaleTag() const;

private:
    struct RegisteredLocale {
        LocaleId locale{};
        CatalogManifestMeta meta{};
        StringTable strings{};
    };

    using Layer = StringTable CatalogSnapshot::*;
    void PublishContentLocked(std::shared_ptr<CatalogSnapshot> next);
    void ReplaceLayer(Layer layer, StringTable strings);
    [[nodiscard]] Expected<void, Str> ApplyLayerToml(Layer layer, StrView data);
    void RebuildLocaleChainLocked(CatalogSnapshot& next) const;

    mutable std::shared_mutex m_mutex{};
    std::shared_ptr<const CatalogSnapshot> m_snapshot{};
    core::StringMap<RegisteredLocale> m_locale_registry{};
    std::atomic<u64> m_content_revision{0u};
    std::atomic<u64> m_font_revision{0u};
};

} // namespace core::i18n
