#pragma once

// Bridges HOOK_TEXT_GET / HOOK_TEXT_ADVANCE / HOOK_TEXT_WRAP / HOOK_TEXT_DRAW
// directly to the engine-generic UTF-8 core::i18n::LocalizationCatalog (--lang,
// BCP-47 fallback, CLDR plurals, TextBoxMetrics width/wrap, strict --vanilla bypass).

#include <engine/core/i18n/catalog.hpp>
#include <engine/core/i18n/text_metrics.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include "games/bof3/bridge/ext/enhancement_policy.hpp"

#include <cstdarg>
#include <sdk/contract.hpp>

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
    static constexpr i32 kDefaultViewportBottom = 240;
    static constexpr i32 kDefaultGlyphAdvance = 8;
    static constexpr u32 kTextOverlayBaseLayer = 920u;

    void Attach(::core::i18n::LocalizationCatalog* catalog, bool vanilla = false) noexcept;
    void BindServices(const sdk::HostServiceTable* services) noexcept;
    void SetGlyphDrawCallback(TextGlyphDrawFn fn, void* user_data = nullptr) noexcept;
    void SetViewportRight(i32 right_px) noexcept {
        m_viewport_right = right_px > 0 ? right_px : kDefaultViewportRight;
        m_metrics.SetViewportWidth(m_viewport_right);
    }
    // Sets the PS1 virtual coordinate space (320x240, or 320 + 2 * vis_extra by 240; never host window pixels).
    void SetViewportSize(i32 width_px, i32 height_px) noexcept {
        m_viewport_right = width_px > 0 ? width_px : kDefaultViewportRight;
        m_viewport_bottom = height_px > 0 ? height_px : kDefaultViewportBottom;
        m_metrics.SetViewportWidth(m_viewport_right);
    }
    [[nodiscard]] i32 ViewportWidth() const noexcept { return m_viewport_right; }
    [[nodiscard]] i32 ViewportHeight() const noexcept { return m_viewport_bottom; }
    void SetEnhancementPolicy(const EnhancementPolicy& policy) noexcept { m_vanilla = !policy.i18n; }
    void SetVanillaMode(bool vanilla) noexcept { m_vanilla = vanilla; }
    [[nodiscard]] bool IsVanillaMode() const noexcept { return m_vanilla; }
    [[nodiscard]] ::core::i18n::LocalizationCatalog* Catalog() const noexcept { return m_catalog; }
    [[nodiscard]] const sdk::HostServiceTable* Services() const noexcept { return m_services; }
    [[nodiscard]] StrView ServiceLocale() const noexcept { return m_service_locale; }

    // Canonical lookup key format: "game.text.<family>.<group>.<area>.<slot>"
    // Falls back to "game.text.<family>.<group>.<slot>" then empty (native PS1 glyph path).
    [[nodiscard]] Str ResolveTranslation(const TextObservation& obs) const;
    [[nodiscard]] i32 MeasureAdvance(const u8* source, i32 glyph, i32 style, i32 fallback_advance) const;
    [[nodiscard]] bool ShouldWrap(const u8* source, i32 x, i32 y, i32 left, i32 style) const;

    void Observe(const u8* source, i32 family, i32 group, i32 slot, i32 area);
    [[nodiscard]] bool Draw(const u8* source, i32 x, i32 y, i32 glyph, i32 style, i32 palette, i32 layer);
    void Clear() noexcept;

    // Live dialogue text captured from HOOK_TEXT_GET / HOOK_TEXT_DRAW or decoded from PS1 message bytes.
    [[nodiscard]] static Str DecodeBof3MessageBytes(const u8* bytes, ::core::usize max_len);
    void SetLiveDialogue(StrView speaker, StrView body);
    void ClearLiveDialogue() noexcept;
    [[nodiscard]] StrView LiveDialogueSpeaker() const noexcept { return m_live_dialogue_speaker; }
    [[nodiscard]] StrView LiveDialogueBody() const noexcept { return m_live_dialogue_body; }
    [[nodiscard]] bool HasLiveDialogue() const noexcept { return !m_live_dialogue_body.empty(); }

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
    [[nodiscard]] bool DrawViaHostService(const TextDrawCell& cell, const TextObservation& obs) const noexcept;

    ::core::i18n::LocalizationCatalog* m_catalog = nullptr;
    const sdk::HostServiceTable* m_services = nullptr;
    Str m_service_locale{};
    ::core::i18n::TextBoxMetrics m_metrics{};
    TextGlyphDrawFn m_draw_fn = nullptr;
    void* m_draw_user_data = nullptr;
    i32 m_viewport_right = kDefaultViewportRight;
    i32 m_viewport_bottom = kDefaultViewportBottom;
    bool m_vanilla = false;
    ::core::StringMap<CachedSlot> m_observed{};
    u64 m_last_source_key = 0u;
    Str m_live_dialogue_speaker{};
    Str m_live_dialogue_body{};
};

[[nodiscard]] TextI18nBridge& ActiveTextI18nBridge() noexcept;

} // namespace bof3::bridge
