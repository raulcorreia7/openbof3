#pragma once

// Full-game TOML localization catalog loader (version = 1 schema),
// multi-layer precedence, Unifont .hex bitmap font loader, outline TTF/OTF
// fallback metadata, and atomic VFS hot-reload seam.

#include <engine/core/io/vfs.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <array>
#include <functional>
#include <map>
#include <string>
#include <string_view>

namespace bof3::systems {

using core::i32;
using core::u16;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

inline constexpr i32 kLocalizationSchemaVersion = 1;
inline constexpr usize kMaxLocalizationCatalogBytes = 16u * 1024u * 1024u;
inline constexpr usize kMaxLocalizationTotalBytes = 64u * 1024u * 1024u;
inline constexpr usize kMaxLocalizationFontBytes = 8u * 1024u * 1024u;
inline constexpr usize kMaxLocalizationOutlineFontBytes = 16u * 1024u * 1024u;
inline constexpr usize kMaxLocalizationKeyBytes = 256u;
inline constexpr usize kMaxLocalizationValueBytes = 8192u;
inline constexpr usize kMaxLocalizationTables = 8192u;
inline constexpr usize kMaxLocalizationTableDepth = 8u;
inline constexpr usize kMaxLocalizationGlyphs = 120000u;
inline constexpr usize kMaxLanguageCodeBytes = 32u;

struct BitmapGlyph {
    static constexpr usize kHeight = 16u;
    std::array<u16, kHeight> rows{};
    i32 width = 0;
};

class BitmapFontCatalog {
public:
    [[nodiscard]] bool LoadHex(std::string_view data);
    [[nodiscard]] const BitmapGlyph* Find(char32_t codepoint) const noexcept;
    [[nodiscard]] usize Size() const noexcept { return m_glyphs.size(); }
    [[nodiscard]] bool Empty() const noexcept { return m_glyphs.empty(); }
    void Clear() noexcept { m_glyphs.clear(); }

private:
    std::map<char32_t, BitmapGlyph> m_glyphs;
};

enum class OutlineFontFormat : u8 {
    None = 0,
    Ttf,
    Otf,
};

struct OutlineFontEntry {
    std::string logical_path;
    OutlineFontFormat format = OutlineFontFormat::None;
    u64 size_bytes = 0u;
    bool present = false;
};

struct OutlineFontFallbackMeta {
    OutlineFontEntry regular{};
    OutlineFontEntry bold{};
    std::string fallback_family{"Inter"};

    [[nodiscard]] bool HasCustomRegular() const noexcept { return regular.present; }
    [[nodiscard]] bool HasCustomBold() const noexcept { return bold.present; }
};

class LocalizationCatalog {
public:
    using StringMap = std::map<std::string, std::string, std::less<>>;

    [[nodiscard]] static bool IsValidKey(std::string_view key) noexcept;
    [[nodiscard]] static bool IsValidValue(std::string_view value) noexcept;
    [[nodiscard]] static bool IsValidEntry(std::string_view key, std::string_view value) noexcept;
    [[nodiscard]] static u64 ComputeVFSFingerprint(const io::Vfs& vfs, std::string_view prefix = {});

    [[nodiscard]] bool LoadToml(std::string_view toml_data);
    [[nodiscard]] bool MergeToml(std::string_view toml_data, bool allow_override = true);
    [[nodiscard]] bool LoadFromVFS(const io::Vfs& vfs, std::string_view prefix = {});
    [[nodiscard]] bool LoadLanguagePackFromVFS(const io::Vfs& vfs, std::string_view code);
    [[nodiscard]] bool PollVFSReload(const io::Vfs& vfs);

    void SetScriptLayer(StringMap entries);
    void SetModLayer(StringMap entries);
    void SetLanguageLayer(StringMap entries);
    void ClearLayers() noexcept;

    [[nodiscard]] std::string_view Resolve(std::string_view key, std::string_view fallback = {}) const noexcept;
    [[nodiscard]] std::string_view ResolveSemantic(std::string_view domain, std::string_view id,
                                                   std::string_view fallback = {}) const noexcept;
    [[nodiscard]] std::string_view ResolveItem(std::string_view id, std::string_view fallback = {}) const noexcept {
        return ResolveSemantic("game.item", id, fallback);
    }
    [[nodiscard]] std::string_view ResolveVitalItem(std::string_view id,
                                                    std::string_view fallback = {}) const noexcept {
        return ResolveSemantic("game.vital_item", id, fallback);
    }
    [[nodiscard]] std::string_view ResolveWeapon(std::string_view id, std::string_view fallback = {}) const noexcept {
        return ResolveSemantic("game.weapon", id, fallback);
    }
    [[nodiscard]] std::string_view ResolveArmor(std::string_view id, std::string_view fallback = {}) const noexcept {
        return ResolveSemantic("game.armor", id, fallback);
    }
    [[nodiscard]] std::string_view ResolveAccessory(std::string_view id,
                                                    std::string_view fallback = {}) const noexcept {
        return ResolveSemantic("game.accessory", id, fallback);
    }
    [[nodiscard]] std::string_view ResolveAbility(std::string_view id, std::string_view fallback = {}) const noexcept {
        return ResolveSemantic("game.ability", id, fallback);
    }
    [[nodiscard]] std::string_view ResolveCharacter(std::string_view id,
                                                    std::string_view fallback = {}) const noexcept {
        return ResolveSemantic("game.character", id, fallback);
    }
    [[nodiscard]] std::string_view ResolveEnemy(std::string_view id, std::string_view fallback = {}) const noexcept {
        return ResolveSemantic("game.enemy", id, fallback);
    }
    [[nodiscard]] std::string_view ResolveMaster(std::string_view id, std::string_view fallback = {}) const noexcept {
        return ResolveSemantic("master", id, fallback);
    }
    [[nodiscard]] std::string_view ResolveArea(std::string_view id, std::string_view fallback = {}) const noexcept {
        return ResolveSemantic("area", id, fallback);
    }
    [[nodiscard]] bool ContainsPrefix(std::string_view prefix) const noexcept;
    [[nodiscard]] usize LocalEntryCount() const noexcept { return m_local_strings.size(); }
    [[nodiscard]] bool HasTranslations() const noexcept;

    [[nodiscard]] const BitmapFontCatalog& BitmapFont() const noexcept { return m_bitmap_font; }
    [[nodiscard]] const OutlineFontFallbackMeta& OutlineFonts() const noexcept { return m_outline_meta; }
    [[nodiscard]] u64 Revision() const noexcept { return m_revision; }

private:
    StringMap m_script_strings;
    StringMap m_mod_strings;
    StringMap m_local_strings;
    StringMap m_language_strings;
    BitmapFontCatalog m_bitmap_font;
    OutlineFontFallbackMeta m_outline_meta;
    std::string m_watch_prefix;
    u64 m_vfs_fingerprint = 0u;
    u64 m_revision = 0u;
};

} // namespace bof3::systems
