#pragma once

// Bridges bof3-decomp HOOK_TEXT_GET / HOOK_TEXT_ADVANCE / HOOK_TEXT_WRAP / HOOK_TEXT_DRAW
// directly to OpenBOF3's engine-generic UTF-8 core::i18n::LocalizationCatalog (--lang,
// BCP-47 fallback, CLDR plurals, TextBoxMetrics width/wrap, strict --vanilla bypass).

#include <engine/core/i18n/catalog.hpp>
#include <engine/core/i18n/text_metrics.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <cstdarg>
#include <string>

namespace bof3::bridge {

using ::core::i32;
using ::core::i64;
using ::core::Str;
using ::core::StrView;
using ::core::u32;
using ::core::u64;
using ::core::u8;

struct TextObservation {
    u64 source_key = 0u;
    i32 family = 0;
    i32 group = 0;
    i32 slot = 0;
    i32 area = 0;
};

struct TextDrawCell {
    i32 x = 0;
    i32 y = 0;
    i32 glyph = 0;
    i32 style = 0;
    i32 palette = 0;
    i32 layer = 0;
    Str utf8{};
};

using TextGlyphDrawFn = bool (*)(void* user_data, const TextDrawCell& cell);

class TextI18nBridge {
public:
    static constexpr i32 kDefaultViewportRight = 320;
    static constexpr i32 kDefaultGlyphAdvance = 8;

    void Attach(::core::i18n::LocalizationCatalog* catalog, bool vanilla = false) noexcept;
    void SetGlyphDrawCallback(TextGlyphDrawFn fn, void* user_data = nullptr) noexcept;
    void SetViewportRight(i32 right_px) noexcept { m_viewport_right = right_px; }
    void SetVanillaMode(bool vanilla) noexcept { m_vanilla = vanilla; }
    [[nodiscard]] bool IsVanillaMode() const noexcept { return m_vanilla; }
    [[nodiscard]] ::core::i18n::LocalizationCatalog* Catalog() const noexcept { return m_catalog; }

    // Canonical lookup key format: "game.text.<family>.<group>.<area>.<slot>"
    // Falls back to "game.text.<family>.<group>.<slot>" then empty (retail PS1 glyph path).
    [[nodiscard]] Str ResolveTranslation(const TextObservation& obs) const;
    [[nodiscard]] i32 MeasureAdvance(const u8* source, i32 glyph, i32 style, i32 fallback_advance) const;
    [[nodiscard]] bool ShouldWrap(const u8* source, i32 x, i32 y, i32 left, i32 style) const;

    void Observe(const u8* source, i32 family, i32 group, i32 slot, i32 area);
    [[nodiscard]] bool Draw(const u8* source, i32 x, i32 y, i32 glyph, i32 style, i32 palette, i32 layer);
    void Clear() noexcept;

    [[nodiscard]] bool TryDispatchValue(i32 id, i64 fallback, std::va_list args, i64& out);
    [[nodiscard]] bool TryDispatchEvent(i32 id, std::va_list args, i32& out);

private:
    struct CachedSlot {
        TextObservation obs{};
        Str translated{};
        u64 content_revision = 0u;
        bool has_translation = false;
    };

    [[nodiscard]] const CachedSlot* Lookup(const u8* source) const;

    ::core::i18n::LocalizationCatalog* m_catalog = nullptr;
    ::core::i18n::TextBoxMetrics m_metrics{};
    TextGlyphDrawFn m_draw_fn = nullptr;
    void* m_draw_user_data = nullptr;
    i32 m_viewport_right = kDefaultViewportRight;
    bool m_vanilla = false;
    ::core::StringMap<CachedSlot> m_observed{};
    u64 m_last_source_key = 0u;
};

[[nodiscard]] TextI18nBridge& ActiveTextI18nBridge() noexcept;

} // namespace bof3::bridge
