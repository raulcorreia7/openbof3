#include "games/bof3/bridge/text_i18n_bridge.hpp"

#include <engine/core/i18n/text_metrics.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>

extern "C" {
#include <hooks/mods/ids.h>
}

namespace bof3::bridge {
namespace {

constexpr i32 kMinBoxWidth = 32;

[[nodiscard]] u64 PtrKey(const u8* ptr) noexcept {
    return static_cast<u64>(reinterpret_cast<::core::uptr>(ptr));
}

[[nodiscard]] Str HexKey(u64 key) {
    return std::format("{:016x}", key);
}

[[nodiscard]] i32 EstimateUtf8Advance(StrView utf8, i32 fallback) noexcept {
    if (utf8.empty()) return fallback;
    const i32 w = ::core::i18n::EstimatePixelWidth(utf8, fallback, fallback + (fallback / 2));
    return std::max(1, w);
}

} // namespace

void TextI18nBridge::Attach(::core::i18n::LocalizationCatalog* catalog, bool vanilla) noexcept {
    m_catalog = catalog;
    m_vanilla = vanilla;
    m_observed.clear();
    m_last_source_key = 0u;
}

void TextI18nBridge::SetGlyphDrawCallback(TextGlyphDrawFn fn, void* user_data) noexcept {
    m_draw_fn = fn;
    m_draw_user_data = user_data;
}

void TextI18nBridge::Clear() noexcept {
    m_observed.clear();
    m_last_source_key = 0u;
}

Str TextI18nBridge::ResolveTranslation(const TextObservation& obs) const {
    if (m_vanilla || m_catalog == nullptr) return {};
    const auto snapshot = m_catalog->Snapshot();
    if (!snapshot || !snapshot->HasTranslations()) return {};

    const std::array<Str, 3> candidates{{
        std::format("game.text.{}.{}.{}.{}", obs.family, obs.group, obs.area, obs.slot),
        std::format("game.text.{}.{}.{}", obs.family, obs.group, obs.slot),
        std::format("game.text.{}.{}", obs.family, obs.slot),
    }};
    for (const Str& key : candidates) {
        const StrView hit = snapshot->Text(key);
        if (!hit.empty()) return Str{hit};
    }
    return {};
}

const TextI18nBridge::CachedSlot* TextI18nBridge::Lookup(const u8* source) const {
    if (m_vanilla || m_catalog == nullptr || m_observed.empty()) return nullptr;
    const u64 key = source != nullptr ? PtrKey(source) : m_last_source_key;
    if (key == 0u) return nullptr;
    const auto it = m_observed.find(HexKey(key));
    if (it == m_observed.end() || !it->second.has_translation) return nullptr;
    return &it->second;
}

void TextI18nBridge::Observe(const u8* source, i32 family, i32 group, i32 slot, i32 area) {
    if (m_vanilla || m_catalog == nullptr || source == nullptr) return;
    const u64 ptr_key = PtrKey(source);
    m_last_source_key = ptr_key;

    const TextObservation obs{
        .source_key = ptr_key,
        .family = family,
        .group = group,
        .slot = slot,
        .area = area,
    };
    const Str key_str = HexKey(ptr_key);
    const u64 rev = m_catalog->ContentRevision();
    if (const auto it = m_observed.find(key_str); it != m_observed.end()) {
        if (it->second.content_revision == rev && it->second.obs.family == family && it->second.obs.group == group &&
            it->second.obs.slot == slot && it->second.obs.area == area) {
            return;
        }
    }

    Str resolved = ResolveTranslation(obs);
    CachedSlot entry{};
    entry.obs = obs;
    entry.content_revision = rev;
    entry.has_translation = !resolved.empty();
    entry.translated = std::move(resolved);
    m_observed.insert_or_assign(key_str, std::move(entry));
}

i32 TextI18nBridge::MeasureAdvance(const u8* source, i32 glyph, i32 /*style*/, i32 fallback_advance) const {
    (void)glyph;
    const CachedSlot* slot = Lookup(source);
    if (slot == nullptr) return fallback_advance;
    return EstimateUtf8Advance(slot->translated, fallback_advance);
}

bool TextI18nBridge::ShouldWrap(const u8* source, i32 x, i32 y, i32 left, i32 style) const {
    const CachedSlot* slot = Lookup(source);
    if (slot == nullptr) return false;
    const i32 available = std::max(kMinBoxWidth, m_viewport_right - left);
    if (x <= left) return false;
    const i32 pixel_width = EstimateUtf8Advance(slot->translated, kDefaultGlyphAdvance);
    const i32 next_x = x - left + pixel_width;
    const auto text_style = static_cast<::core::i18n::TextStyle>(style);
    const auto text_family = static_cast<::core::i18n::TextFamily>(slot->obs.family);
    return next_x >= available || !m_metrics.FitsSingleRow(pixel_width, y, text_style, text_family);
}

bool TextI18nBridge::Draw(const u8* source, i32 x, i32 y, i32 glyph, i32 style, i32 palette, i32 layer) {
    const CachedSlot* slot = Lookup(source);
    if (slot == nullptr) return false;
    if (m_draw_fn == nullptr) return false;
    const TextDrawCell cell{
        .x = x,
        .y = y,
        .glyph = glyph,
        .style = style,
        .palette = palette,
        .layer = layer,
        .utf8 = slot->translated,
    };
    return m_draw_fn(m_draw_user_data, cell);
}

bool TextI18nBridge::TryDispatchValue(i32 id, i64 fallback, std::va_list args, i64& out) {
    if (id != HOOK_TEXT_ADVANCE && id != HOOK_TEXT_WRAP) return false;
    if (m_vanilla || m_catalog == nullptr) {
        out = fallback;
        return true;
    }
    std::va_list copy;
    va_copy(copy, args);
    if (id == HOOK_TEXT_ADVANCE) {
        const i32 glyph = va_arg(copy, int);
        const i32 style = va_arg(copy, int);
        const auto* source = va_arg(copy, const u8*);
        out = MeasureAdvance(source, glyph, style, static_cast<i32>(fallback));
    } else {
        const i32 x = va_arg(copy, int);
        const i32 y = va_arg(copy, int);
        const i32 left = va_arg(copy, int);
        const i32 style = va_arg(copy, int);
        const auto* source = va_arg(copy, const u8*);
        out = ShouldWrap(source, x, y, left, style) ? 1 : 0;
    }
    va_end(copy);
    return true;
}

bool TextI18nBridge::TryDispatchEvent(i32 id, std::va_list args, i32& out) {
    if (id != HOOK_TEXT_GET && id != HOOK_TEXT_DRAW) return false;
    if (m_vanilla || m_catalog == nullptr) {
        out = 0;
        return true;
    }
    std::va_list copy;
    va_copy(copy, args);
    if (id == HOOK_TEXT_GET) {
        const auto* source = va_arg(copy, const u8*);
        const i32 family = va_arg(copy, int);
        const i32 group = va_arg(copy, int);
        const i32 slot = va_arg(copy, int);
        const i32 area = va_arg(copy, int);
        Observe(source, family, group, slot, area);
        out = 0;
    } else {
        const i32 x = va_arg(copy, int);
        const i32 y = va_arg(copy, int);
        const i32 glyph = va_arg(copy, int);
        const i32 style = va_arg(copy, int);
        const i32 palette = va_arg(copy, int);
        const auto* source = va_arg(copy, const u8*);
        const i32 layer = va_arg(copy, int);
        out = Draw(source, x, y, glyph, style, palette, layer) ? 1 : 0;
    }
    va_end(copy);
    return true;
}

TextI18nBridge& ActiveTextI18nBridge() noexcept {
    static TextI18nBridge s_bridge;
    return s_bridge;
}

} // namespace bof3::bridge
