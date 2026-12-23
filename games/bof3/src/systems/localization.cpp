#include <bof3/systems/localization.hpp>

#include <algorithm>
#include <array>
#include <utility>
#include <vector>

#define TOML_EXCEPTIONS 0
#include <toml++/toml.hpp>

namespace bof3::systems {
namespace {

constexpr u64 kFnvOffsetBasis = 14695981039346656037ULL;
constexpr u64 kFnvPrime = 1099511628211ULL;
constexpr u32 kU64ByteCount = 8u;
constexpr u32 kBitsPerByte = 8u;
constexpr u64 kByteMask = 0xFFu;
constexpr u32 kUnicodeMaxScalar = 0x10FFFFu;
constexpr u32 kSurrogateStart = 0xD800u;
constexpr u32 kSurrogateEnd = 0xDFFFu;
constexpr u32 kControlMinPrintable = 0x20u;
constexpr u32 kControlDelete = 0x7Fu;
constexpr u32 kControlC1End = 0x9Fu;
constexpr u8 kUtf8AsciiMask = 0x80u;
constexpr u8 kUtf8ContMask = 0xC0u;
constexpr u8 kUtf8ContVal = 0x80u;
constexpr u8 kUtf8Lead2Mask = 0xE0u;
constexpr u8 kUtf8Lead2Val = 0xC0u;
constexpr u8 kUtf8Lead2Payload = 0x1Fu;
constexpr u8 kUtf8Lead3Mask = 0xF0u;
constexpr u8 kUtf8Lead3Val = 0xE0u;
constexpr u8 kUtf8Lead3Payload = 0x0Fu;
constexpr u8 kUtf8Lead4Mask = 0xF8u;
constexpr u8 kUtf8Lead4Val = 0xF0u;
constexpr u8 kUtf8Lead4Payload = 0x07u;
constexpr u8 kUtf8ContPayload = 0x3Fu;
constexpr u32 kUtf8Shift1 = 6u;
constexpr u32 kUtf8Shift2 = 12u;
constexpr u32 kUtf8Shift3 = 18u;
constexpr u32 kUtf8Min2Byte = 0x80u;
constexpr u32 kUtf8Min3Byte = 0x800u;
constexpr u32 kUtf8Min4Byte = 0x10000u;
constexpr usize kUtf8Len2 = 2u;
constexpr usize kUtf8Len3 = 3u;
constexpr usize kUtf8Len4 = 4u;

void HashBytes(u64& hash, std::string_view bytes) noexcept {
    for (const char ch : bytes) {
        hash ^= static_cast<u64>(static_cast<u8>(ch));
        hash *= kFnvPrime;
    }
}

void HashU64(u64& hash, u64 value) noexcept {
    for (u32 i = 0u; i < kU64ByteCount; ++i) {
        hash ^= (value >> (i * kBitsPerByte)) & kByteMask;
        hash *= kFnvPrime;
    }
}

[[nodiscard]] std::string JoinVfsPath(std::string_view prefix, std::string_view leaf) {
    if (prefix.empty()) return std::string{leaf};
    std::string out{prefix};
    if (out.back() != '/') out.push_back('/');
    out.append(leaf);
    return out;
}

void HashVfsFile(u64& hash, const io::Vfs& vfs, std::string_view path) {
    HashBytes(hash, path);
    const auto st = vfs.Stat(path);
    if (!st || st->directory) {
        HashU64(hash, 0u);
        return;
    }
    HashU64(hash, 1u);
    HashU64(hash, st->size);
    if (const auto bytes = io::ReadText(vfs, path, kMaxLocalizationCatalogBytes)) {
        HashBytes(hash, *bytes);
    }
}

[[nodiscard]] std::vector<std::string> SortedVfsTomlFiles(const io::Vfs& vfs, std::string_view dir) {
    std::vector<std::string> out;
    const auto entries = vfs.List(dir);
    if (!entries) return out;
    for (const io::DirEntry& entry : *entries) {
        if (entry.directory || !entry.name.ends_with(".toml")) continue;
        if (out.size() >= kMaxLocalizationTables) {
            out.clear();
            return out;
        }
        out.push_back(JoinVfsPath(dir, entry.name));
    }
    std::ranges::sort(out);
    return out;
}

[[nodiscard]] OutlineFontEntry ProbeVfsOutlineFont(const io::Vfs& vfs, std::string_view fonts_dir,
                                                   std::string_view ttf_name, std::string_view otf_name) {
    const auto check = [&](std::string_view leaf, OutlineFontFormat fmt) -> OutlineFontEntry {
        const std::string path = JoinVfsPath(fonts_dir, leaf);
        const auto st = vfs.Stat(path);
        if (!st || st->directory || st->size == 0u || st->size > kMaxLocalizationOutlineFontBytes) return {};
        return OutlineFontEntry{path, fmt, st->size, true};
    };
    if (OutlineFontEntry ttf = check(ttf_name, OutlineFontFormat::Ttf); ttf.present) return ttf;
    return check(otf_name, OutlineFontFormat::Otf);
}

[[nodiscard]] OutlineFontFallbackMeta LoadVfsOutlineMeta(const io::Vfs& vfs, std::string_view prefix) {
    const std::string fonts_dir = JoinVfsPath(prefix, "localization/fonts");
    return OutlineFontFallbackMeta{
        .regular = ProbeVfsOutlineFont(vfs, fonts_dir, "ui.ttf", "ui.otf"),
        .bold = ProbeVfsOutlineFont(vfs, fonts_dir, "ui_bold.ttf", "ui_bold.otf"),
        .fallback_family = "Inter",
    };
}

[[nodiscard]] constexpr bool IsUnicodeScalar(u32 cp) noexcept {
    return cp <= kUnicodeMaxScalar && (cp < kSurrogateStart || cp > kSurrogateEnd);
}

[[nodiscard]] bool HasContBytes(std::string_view text, usize start, usize len) noexcept {
    if (start + len > text.size()) return false;
    for (usize k = 1u; k < len; ++k) {
        if ((static_cast<u8>(text[start + k]) & kUtf8ContMask) != kUtf8ContVal) return false;
    }
    return true;
}

[[nodiscard]] bool DecodeUtf8Scalar(std::string_view text, usize& pos, u32& out_cp) noexcept {
    const u8 b0 = static_cast<u8>(text[pos]);
    if ((b0 & kUtf8AsciiMask) == 0u) {
        out_cp = b0;
        ++pos;
        return true;
    }
    if ((b0 & kUtf8Lead2Mask) == kUtf8Lead2Val && HasContBytes(text, pos, kUtf8Len2)) {
        out_cp = (static_cast<u32>(b0 & kUtf8Lead2Payload) << kUtf8Shift1) |
                 static_cast<u32>(static_cast<u8>(text[pos + 1u]) & kUtf8ContPayload);
        pos += kUtf8Len2;
        return out_cp >= kUtf8Min2Byte;
    }
    if ((b0 & kUtf8Lead3Mask) == kUtf8Lead3Val && HasContBytes(text, pos, kUtf8Len3)) {
        out_cp = (static_cast<u32>(b0 & kUtf8Lead3Payload) << kUtf8Shift2) |
                 (static_cast<u32>(static_cast<u8>(text[pos + 1u]) & kUtf8ContPayload) << kUtf8Shift1) |
                 static_cast<u32>(static_cast<u8>(text[pos + 2u]) & kUtf8ContPayload);
        pos += kUtf8Len3;
        return out_cp >= kUtf8Min3Byte && IsUnicodeScalar(out_cp);
    }
    if ((b0 & kUtf8Lead4Mask) == kUtf8Lead4Val && HasContBytes(text, pos, kUtf8Len4)) {
        out_cp = (static_cast<u32>(b0 & kUtf8Lead4Payload) << kUtf8Shift3) |
                 (static_cast<u32>(static_cast<u8>(text[pos + 1u]) & kUtf8ContPayload) << kUtf8Shift2) |
                 (static_cast<u32>(static_cast<u8>(text[pos + 2u]) & kUtf8ContPayload) << kUtf8Shift1) |
                 static_cast<u32>(static_cast<u8>(text[pos + kUtf8Len3]) & kUtf8ContPayload);
        pos += kUtf8Len4;
        return out_cp >= kUtf8Min4Byte && IsUnicodeScalar(out_cp);
    }
    return false;
}

[[nodiscard]] bool ValidateUtf8Text(std::string_view text) noexcept {
    usize i = 0u;
    while (i < text.size()) {
        u32 cp = 0u;
        if (!DecodeUtf8Scalar(text, i, cp)) return false;
        if (cp < kControlMinPrintable || (cp >= kControlDelete && cp <= kControlC1End)) return false;
    }
    return true;
}

[[nodiscard]] std::string JoinKey(std::string_view prefix, std::string_view key) {
    if (prefix.empty()) return std::string(key);
    std::string out;
    out.reserve(prefix.size() + 1u + key.size());
    out.append(prefix);
    out.push_back('.');
    out.append(key);
    return out;
}

[[nodiscard]] bool FlattenTomlTable(const toml::table& table, std::string_view prefix, usize depth,
                                    LocalizationCatalog::StringMap& out) {
    if (depth > kMaxLocalizationTableDepth) return false;
    for (const auto& [k, v] : table) {
        std::string full_key = JoinKey(prefix, k.str());
        if (const auto* nested = v.as_table()) {
            if (!FlattenTomlTable(*nested, full_key, depth + 1u, out)) return false;
            continue;
        }
        const auto* str = v.as_string();
        if (str == nullptr || !LocalizationCatalog::IsValidEntry(full_key, str->get())) return false;
        if (!out.try_emplace(std::move(full_key), str->get()).second) return false;
    }
    return true;
}

[[nodiscard]] bool HasSchemaVersion1(const toml::table& parsed) noexcept {
    return parsed["version"].value_exact<i64>() == kLocalizationSchemaVersion ||
           parsed["schema"].value_exact<i64>() == kLocalizationSchemaVersion ||
           parsed["schema_version"].value_exact<i64>() == kLocalizationSchemaVersion;
}

[[nodiscard]] bool ParseCatalogRoot(const toml::table& parsed, LocalizationCatalog::StringMap& out) {
    static constexpr auto kRoots = std::to_array<std::string_view>({"game", "master", "area"});
    bool found_any = false;
    if (const auto* strings = parsed["strings"].as_table()) {
        found_any = true;
        if (!FlattenTomlTable(*strings, {}, 0u, out)) return false;
    }
    for (const std::string_view root : kRoots) {
        const auto* node = parsed.get(root);
        if (node == nullptr) continue;
        const auto* sub = node->as_table();
        if (sub == nullptr || !FlattenTomlTable(*sub, root, 0u, out)) return false;
        found_any = true;
    }
    return found_any;
}

[[nodiscard]] std::string_view LookupLayer(const LocalizationCatalog::StringMap& map, std::string_view key) noexcept {
    const auto it = map.find(key);
    return it == map.end() ? std::string_view{} : std::string_view{it->second};
}

[[nodiscard]] bool NormalizeLanguageCode(std::string_view code, std::string& out) {
    if (code.empty() || code.size() > kMaxLanguageCodeBytes) return false;
    out.clear();
    out.reserve(code.size());
    for (const char raw : code) {
        char ch = raw;
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch + ('a' - 'A'));
        const bool valid = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_';
        if (!valid) return false;
        out.push_back(ch);
    }
    return true;
}

[[nodiscard]] bool MapHasPrefix(const LocalizationCatalog::StringMap& map, std::string_view prefix) noexcept {
    const auto it = map.lower_bound(prefix);
    return it != map.end() && it->first.starts_with(prefix);
}

} // namespace

bool LocalizationCatalog::IsValidKey(std::string_view key) noexcept {
    return !key.empty() && key.size() <= kMaxLocalizationKeyBytes && std::ranges::all_of(key, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
    });
}

bool LocalizationCatalog::IsValidValue(std::string_view value) noexcept {
    return !value.empty() && value.size() <= kMaxLocalizationValueBytes && ValidateUtf8Text(value);
}

bool LocalizationCatalog::IsValidEntry(std::string_view key, std::string_view value) noexcept {
    return IsValidKey(key) && IsValidValue(value);
}

u64 LocalizationCatalog::ComputeVfsFingerprint(const io::Vfs& vfs, std::string_view prefix) {
    u64 hash = kFnvOffsetBasis;
    HashVfsFile(hash, vfs, JoinVfsPath(prefix, "localization.toml"));
    HashVfsFile(hash, vfs, JoinVfsPath(prefix, "localization.hex"));
    HashVfsFile(hash, vfs, JoinVfsPath(prefix, "localization/fonts/ui.ttf"));
    HashVfsFile(hash, vfs, JoinVfsPath(prefix, "localization/fonts/ui.otf"));
    HashVfsFile(hash, vfs, JoinVfsPath(prefix, "localization/fonts/ui_bold.ttf"));
    HashVfsFile(hash, vfs, JoinVfsPath(prefix, "localization/fonts/ui_bold.otf"));
    const auto files = SortedVfsTomlFiles(vfs, JoinVfsPath(prefix, "localization"));
    HashU64(hash, static_cast<u64>(files.size()));
    for (const auto& f : files) HashVfsFile(hash, vfs, f);
    return hash;
}

bool LocalizationCatalog::LoadToml(std::string_view toml_data) {
    if (toml_data.size() > kMaxLocalizationCatalogBytes) return false;
    const auto parsed = toml::parse(toml_data);
    if (!parsed || !HasSchemaVersion1(parsed)) return false;
    StringMap next;
    if (!ParseCatalogRoot(parsed, next)) return false;
    m_local_strings = std::move(next);
    ++m_revision;
    return true;
}

bool LocalizationCatalog::MergeToml(std::string_view toml_data, bool allow_override) {
    if (toml_data.size() > kMaxLocalizationCatalogBytes) return false;
    const auto parsed = toml::parse(toml_data);
    if (!parsed || !HasSchemaVersion1(parsed)) return false;
    StringMap delta;
    if (!ParseCatalogRoot(parsed, delta)) return false;
    StringMap merged = m_local_strings;
    for (auto& [k, v] : delta) {
        auto [it, inserted] = merged.try_emplace(k, std::move(v));
        if (!inserted) {
            if (!allow_override) return false;
            it->second = std::move(v);
        }
    }
    m_local_strings = std::move(merged);
    ++m_revision;
    return true;
}

bool LocalizationCatalog::LoadFromVfs(const io::Vfs& vfs, std::string_view prefix) {
    m_watch_prefix = std::string{prefix};
    m_vfs_fingerprint = ComputeVfsFingerprint(vfs, prefix);
    LocalizationCatalog candidate;
    bool loaded_any = false;
    if (const auto base = io::ReadText(vfs, JoinVfsPath(prefix, "localization.toml"), kMaxLocalizationCatalogBytes)) {
        if (!candidate.LoadToml(*base)) return false;
        loaded_any = true;
    }
    usize remaining = kMaxLocalizationTotalBytes;
    for (const auto& file : SortedVfsTomlFiles(vfs, JoinVfsPath(prefix, "localization"))) {
        const auto chunk = io::ReadText(vfs, file, std::min(remaining, kMaxLocalizationCatalogBytes));
        if (!chunk || !candidate.MergeToml(*chunk, true)) return false;
        remaining -= chunk->size();
        loaded_any = true;
    }
    if (const auto hex = io::ReadText(vfs, JoinVfsPath(prefix, "localization.hex"), kMaxLocalizationFontBytes)) {
        if (!candidate.m_bitmap_font.LoadHex(*hex)) return false;
        loaded_any = true;
    }
    candidate.m_outline_meta = LoadVfsOutlineMeta(vfs, prefix);
    if (candidate.m_outline_meta.HasCustomRegular() || candidate.m_outline_meta.HasCustomBold()) loaded_any = true;
    m_local_strings = std::move(candidate.m_local_strings);
    m_bitmap_font = std::move(candidate.m_bitmap_font);
    m_outline_meta = std::move(candidate.m_outline_meta);
    ++m_revision;
    return loaded_any;
}

bool LocalizationCatalog::LoadLanguagePackFromVfs(const io::Vfs& vfs, std::string_view code) {
    std::string norm;
    if (!NormalizeLanguageCode(code, norm)) return false;
    const std::string base_dir = JoinVfsPath("assets/localizations", norm);
    const std::string root_toml = base_dir + ".toml";
    const std::string hex_path = base_dir + ".hex";

    LocalizationCatalog candidate;
    bool loaded_any = false;
    bool loaded_hex = false;
    if (const auto base = io::ReadText(vfs, root_toml, kMaxLocalizationCatalogBytes)) {
        if (!candidate.LoadToml(*base)) return false;
        loaded_any = true;
    }
    usize remaining = kMaxLocalizationTotalBytes;
    for (const auto& file : SortedVfsTomlFiles(vfs, base_dir)) {
        const auto chunk = io::ReadText(vfs, file, std::min(remaining, kMaxLocalizationCatalogBytes));
        if (!chunk || !candidate.MergeToml(*chunk, true)) return false;
        remaining -= chunk->size();
        loaded_any = true;
    }
    if (const auto hex = io::ReadText(vfs, hex_path, kMaxLocalizationFontBytes)) {
        if (!candidate.m_bitmap_font.LoadHex(*hex)) return false;
        loaded_any = true;
        loaded_hex = true;
    }
    if (!loaded_any) return false;
    m_language_strings = std::move(candidate.m_local_strings);
    if (loaded_hex) m_bitmap_font = std::move(candidate.m_bitmap_font);
    ++m_revision;
    return true;
}

bool LocalizationCatalog::PollVfsReload(const io::Vfs& vfs) {
    const u64 next_fp = ComputeVfsFingerprint(vfs, m_watch_prefix);
    if (next_fp == m_vfs_fingerprint) return false;
    const auto prev_strings = m_local_strings;
    const auto prev_font = m_bitmap_font;
    const auto prev_meta = m_outline_meta;
    if (!LoadFromVfs(vfs, m_watch_prefix)) {
        m_vfs_fingerprint = next_fp;
        m_local_strings = prev_strings;
        m_bitmap_font = prev_font;
        m_outline_meta = prev_meta;
        return false;
    }
    return true;
}

void LocalizationCatalog::SetScriptLayer(StringMap entries) {
    m_script_strings = std::move(entries);
    ++m_revision;
}

void LocalizationCatalog::SetModLayer(StringMap entries) {
    m_mod_strings = std::move(entries);
    ++m_revision;
}

void LocalizationCatalog::SetLanguageLayer(StringMap entries) {
    m_language_strings = std::move(entries);
    ++m_revision;
}

void LocalizationCatalog::ClearLayers() noexcept {
    m_script_strings.clear();
    m_mod_strings.clear();
    m_language_strings.clear();
    ++m_revision;
}

std::string_view LocalizationCatalog::Resolve(std::string_view key, std::string_view fallback) const noexcept {
    if (const auto s = LookupLayer(m_script_strings, key); !s.empty()) return s;
    if (const auto s = LookupLayer(m_mod_strings, key); !s.empty()) return s;
    if (const auto s = LookupLayer(m_local_strings, key); !s.empty()) return s;
    if (const auto s = LookupLayer(m_language_strings, key); !s.empty()) return s;
    return fallback;
}

std::string_view LocalizationCatalog::ResolveSemantic(std::string_view domain, std::string_view id,
                                                      std::string_view fallback) const noexcept {
    return Resolve(JoinKey(domain, id), fallback);
}

bool LocalizationCatalog::ContainsPrefix(std::string_view prefix) const noexcept {
    return MapHasPrefix(m_script_strings, prefix) || MapHasPrefix(m_mod_strings, prefix) ||
           MapHasPrefix(m_local_strings, prefix) || MapHasPrefix(m_language_strings, prefix);
}

bool LocalizationCatalog::HasTranslations() const noexcept {
    return !m_script_strings.empty() || !m_mod_strings.empty() || !m_local_strings.empty() ||
           !m_language_strings.empty();
}

} // namespace bof3::systems
