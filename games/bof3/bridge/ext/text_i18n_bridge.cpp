#include "games/bof3/bridge/ext/text_i18n_bridge.hpp"

#include "games/bof3/bridge/ext/hook_bridge.hpp"

#include <algorithm>
#include <array>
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

[[nodiscard]] sdk::ColorRGBA PaletteColor(i32 palette) noexcept {
    switch (palette & 7) {
    case 1:
        return sdk::ColorRGBA{0.98f, 0.90f, 0.45f, 1.0f}; // Gold / highlight
    case 2:
        return sdk::ColorRGBA{0.58f, 0.85f, 1.00f, 1.0f}; // Cyan / magic
    case 3:
        return sdk::ColorRGBA{0.62f, 0.96f, 0.62f, 1.0f}; // Green / heal
    case 4:
        return sdk::ColorRGBA{1.00f, 0.56f, 0.52f, 1.0f}; // Red / danger
    case 5:
        return sdk::ColorRGBA{0.70f, 0.74f, 0.82f, 1.0f}; // Muted / disabled
    default:
        return sdk::ColorRGBA{1.00f, 1.00f, 1.00f, 1.0f}; // Classic white
    }
}

} // namespace

void TextI18nBridge::Attach(::core::i18n::LocalizationCatalog* catalog, bool vanilla) noexcept {
    m_catalog = catalog;
    m_vanilla = vanilla;
    m_observed.clear();
    m_last_source_key = 0u;
    if (m_catalog == nullptr) {
        m_services = nullptr;
        m_service_locale.clear();
    } else if (!m_vanilla && !m_service_locale.empty()) {
        (void)m_catalog->SetActiveLocaleTag(m_service_locale);
    }
}

void TextI18nBridge::BindServices(const sdk::HostServiceTable* services) noexcept {
    m_services = services;
    if (m_vanilla || services == nullptr) return;
    const char* raw_locale = sdk::ActiveLocale(services);
    if (raw_locale == nullptr || raw_locale[0] == '\0') return;
    const StrView incoming{raw_locale};
    if (incoming != m_service_locale) {
        try {
            m_service_locale.assign(incoming);
        } catch (...) {
            return;
        }
        m_observed.clear();
    }
    if (m_catalog != nullptr) {
        const auto snap = m_catalog->Snapshot();
        if (!snap || snap->active_locale_tag != incoming) {
            (void)m_catalog->SetActiveLocaleTag(incoming);
            m_observed.clear();
        }
    }
}

void TextI18nBridge::SetGlyphDrawCallback(TextGlyphDrawFn fn, void* user_data) noexcept {
    m_draw_fn = fn;
    m_draw_user_data = user_data;
}

void TextI18nBridge::Clear() noexcept {
    m_observed.clear();
    m_last_source_key = 0u;
    ClearLiveDialogue();
}

Str TextI18nBridge::DecodeBof3MessageBytes(const u8* bytes, ::core::usize max_len) {
    if (bytes == nullptr || max_len == 0u) return {};
    Str out;
    out.reserve(std::min<::core::usize>(max_len, 256u));
    for (::core::usize i = 0u; i < max_len; ++i) {
        const u8 c = bytes[i];
        if (c == 0x00u || c == 0xFEu) break;
        if (c == 0x01u || c == 0x02u || c == '\n') {
            if (!out.empty() && out.back() != '\n') out.push_back('\n');
            continue;
        }
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) {
            out.push_back(static_cast<char>(c));
            continue;
        }
        switch (c) {
        case 0x20u:
        case 0xFFu:
            out.push_back(' ');
            break;
        case 0x3Au:
            out.push_back('(');
            break;
        case 0x3Bu:
            out.push_back(')');
            break;
        case 0x3Cu:
        case 0x8Du:
            out.push_back(',');
            break;
        case 0x3Du:
            out.push_back('-');
            break;
        case 0x3Eu:
            out.push_back('.');
            break;
        case 0x5Cu:
            out.push_back('?');
            break;
        case 0x5Du:
            out.push_back('!');
            break;
        case 0x8Bu:
            out.push_back('+');
            break;
        case 0x8Eu:
            out.push_back('\'');
            break;
        case 0x8Fu:
            out.push_back(':');
            break;
        default:
            if (c >= 0x21u && c <= 0x7Eu) out.push_back(static_cast<char>(c));
            break;
        }
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '\n')) out.pop_back();
    const ::core::usize first = out.find_first_not_of(" \n");
    if (first == Str::npos) return {};
    if (first > 0u) out.erase(0u, first);
    return out;
}

void TextI18nBridge::SetLiveDialogue(StrView speaker, StrView body) {
    m_live_dialogue_speaker.assign(speaker);
    m_live_dialogue_body.assign(body);
}

void TextI18nBridge::ClearLiveDialogue() noexcept {
    m_live_dialogue_speaker.clear();
    m_live_dialogue_body.clear();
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
    if (family == 0) {
        if (!resolved.empty()) {
            m_live_dialogue_body = resolved;
        } else if (Str decoded = DecodeBof3MessageBytes(source, 255u); !decoded.empty()) {
            m_live_dialogue_body = std::move(decoded);
        }
    }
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

bool TextI18nBridge::DrawViaHostService(const TextDrawCell& cell, const TextObservation& obs) const noexcept {
    if (m_vanilla || !sdk::SupportsUiDrawText(m_services) || cell.utf8.empty()) return false;
    if (HookSystem::ShouldSuppressNativeUiLayer(HookSystem::ReplacedUiScreensMask())) return true;
    const auto text_style = static_cast<::core::i18n::TextStyle>(cell.style);
    const auto text_family = static_cast<::core::i18n::TextFamily>(obs.family);
    const ::core::i18n::TextBoxBounds bounds = m_metrics.BoundsFor(cell.y, text_style, text_family);
    const i32 avail_w = std::max(kMinBoxWidth, bounds.right - cell.x);
    const i32 box_h = std::max(bounds.line_height, bounds.line_height * std::max(1, bounds.max_rows));
    const sdk::UiTextDraw desc{
        .struct_size = static_cast<u32>(sizeof(sdk::UiTextDraw)),
        .flags = sdk::kUiTextFlagShadow | sdk::kUiTextFlagWrap | sdk::kUiTextFlagClip,
        .utf8 = cell.utf8.c_str(),
        .utf8_size = cell.utf8.size(),
        .x = static_cast<::core::f32>(cell.x),
        .y = static_cast<::core::f32>(cell.y),
        .box_width = static_cast<::core::f32>(avail_w),
        .box_height = static_cast<::core::f32>(box_h),
        .font_scale = 1.0f,
        .line_height = static_cast<::core::f32>(bounds.line_height),
        .viewport_w = static_cast<u32>(std::max(1, m_viewport_right)),
        .viewport_h = static_cast<u32>(std::max(1, m_viewport_bottom)),
        .color = PaletteColor(cell.palette),
        .shadow_color = sdk::ColorRGBA{0.0f, 0.0f, 0.0f, 0.88f},
        .clip = sdk::ScissorRect{0, 0, m_viewport_right, m_viewport_bottom, true},
        .layer = kTextOverlayBaseLayer + static_cast<u32>(std::max(0, cell.layer)),
        .style_hint = cell.style,
        .family_hint = obs.family,
    };
    return m_services->ui->draw_text(m_services->host, &desc);
}

bool TextI18nBridge::Draw(const u8* source, i32 x, i32 y, i32 glyph, i32 style, i32 palette, i32 layer) {
    if (m_vanilla) return false;
    const CachedSlot* slot = Lookup(source);
    if (slot == nullptr) return false;
    const TextDrawCell cell{
        .x = x,
        .y = y,
        .glyph = glyph,
        .style = style,
        .palette = palette,
        .layer = layer,
        .utf8 = slot->translated,
    };
    if (m_draw_fn != nullptr) return m_draw_fn(m_draw_user_data, cell);
    return DrawViaHostService(cell, slot->obs);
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
