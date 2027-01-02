#include "games/bof3/bridge/ext/text_i18n_bridge.hpp"

#include <bof3/data/disc_content_compiler.hpp>

#include "games/bof3/bridge/ext/hook_bridge.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <utility>

extern "C" {
#include "engine/slus/slus.h"
#include "engine/state/mode/mode.h"
#include "game.h"
#include "games/bof3/bridge/host/port.h"
#include "match/bss_aliases.h"
#include "menu/gameui.h"
#include "slus/exports.h"
#include "sys/sched.h"

#include <hooks/mods/ids.h>
}

namespace bof3::bridge {
namespace {

constexpr i32 kMinBoxWidth = 32;

[[nodiscard]] u64 PtrKey(const u8* ptr) noexcept {
    return static_cast<u64>(reinterpret_cast<::core::uptr>(ptr));
}

[[nodiscard]] i32 EstimateUtf8Advance(StrView utf8, i32 fallback) noexcept {
    if (utf8.empty()) return fallback;
    const i32 w = ::core::i18n::EstimatePixelWidth(utf8, fallback, fallback + (fallback / 2));
    return std::max(1, w);
}

[[nodiscard]] sdk::ColorRGBA PaletteColor(i32 palette) noexcept {
    constexpr i32 kPaletteMask = 7;
    constexpr auto kColors = std::to_array<sdk::ColorRGBA>({
        {1.00f, 1.00f, 1.00f, 1.0f}, // Classic white
        {0.98f, 0.90f, 0.45f, 1.0f}, // Gold / highlight
        {0.58f, 0.85f, 1.00f, 1.0f}, // Cyan / magic
        {0.62f, 0.96f, 0.62f, 1.0f}, // Green / heal
        {1.00f, 0.56f, 0.52f, 1.0f}, // Red / danger
        {0.70f, 0.74f, 0.82f, 1.0f}, // Muted / disabled
    });
    const auto index = static_cast<::core::usize>(palette & kPaletteMask);
    return index < kColors.size() ? kColors[index] : kColors.front();
}

} // namespace

void TextI18nBridge::Attach(::core::i18n::LocalizationCatalog* catalog, bool vanilla) noexcept {
    Clear();
    m_catalog = catalog;
    m_vanilla = vanilla;
    m_observed_revision = 0u;
    m_has_game_text = false;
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
    m_imported = {};
    m_capture = {};
    m_observed.clear();
    m_last_source_key = 0u;
}

Str TextI18nBridge::DecodeBof3MessageBytes(const u8* bytes, ::core::usize max_len) {
    if (bytes == nullptr || max_len == 0u) return {};
    Str out;
    constexpr ::core::usize kInitialTextCapacity = 256u;
    constexpr u8 kMessageEnd = 0xFEu;
    out.reserve(std::min(max_len, kInitialTextCapacity));
    for (::core::usize i = 0u; i < max_len; ++i) {
        const u8 c = bytes[i];
        if (c == 0x00u || c == kMessageEnd) break;
        if (c == 0x01u || c == 0x02u || c == '\n') {
            if (!out.empty() && out.back() != '\n') out.push_back('\n');
            continue;
        }
        constexpr u8 kPunctuationStart = 0x8Bu;
        constexpr char kPunctuation[] = "+\0,':\"";
        constexpr u8 kBlank = 0xFFu;
        if (c == kBlank) {
            out.push_back(' ');
        } else if (c >= kPunctuationStart &&
                   static_cast<::core::usize>(c - kPunctuationStart) < std::size(kPunctuation) - 1u) {
            if (const char glyph = kPunctuation[c - kPunctuationStart]) out.push_back(glyph);
        } else if (c >= ':' && c <= '>') {
            out.push_back("(),-."[c - ':']);
        } else if (c == '\\' || c == ']') {
            out.push_back(c == '\\' ? '?' : '!');
        } else if (c >= ' ' && c <= '~') {
            out.push_back(static_cast<char>(c));
        }
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '\n')) out.pop_back();
    const ::core::usize first = out.find_first_not_of(" \n");
    if (first == Str::npos) return {};
    if (first > 0u) out.erase(0u, first);
    return out;
}

StrView TextI18nBridge::DialogueTranslation(const u8* source) const {
    const auto* slot = source ? Lookup(source) : nullptr;
    if (!slot || slot->obs.family != HOOK_TEXT_DIALOGUE) return {};
    return slot->translated;
}

StrView TextI18nBridge::ImportedDialoguePage(const u8* entry, const u8* cursor, bool last_page) {
    if (m_vanilla || !m_catalog || !entry || m_imported.text.empty() ||
        m_catalog->ContentRevision() != m_observed_revision)
        return {};
    if (entry != m_imported.entry) {
        if (entry != m_imported.next) return {};
        const auto split = m_imported.text.find('\f', m_imported.start);
        if (split == Str::npos) return {};
        m_imported.start = split + 1u;
        m_imported.entry = entry;
        m_imported.next = nullptr;
    }
    const StrView rest = StrView{m_imported.text}.substr(m_imported.start);
    const auto split = rest.find('\f');
    if (last_page != (split == StrView::npos)) return {};
    if (!last_page) m_imported.next = cursor;
    return rest.substr(0u, split);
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
    const auto it = m_observed.find(key);
    if (it == m_observed.end() || it->second.translated.empty()) return nullptr;
    return &it->second;
}

void TextI18nBridge::Observe(const u8* source, i32 family, i32 group, i32 slot, i32 area) {
    if (m_vanilla || m_catalog == nullptr || source == nullptr) return;
    const u64 ptr_key = PtrKey(source);
    m_last_source_key = ptr_key;

    // A locale can supply only menu labels. Check its game text namespace once per revision.
    const u64 revision = m_catalog->ContentRevision();
    if (revision != m_observed_revision) {
        m_observed.clear();
        m_has_game_text = m_catalog->ContainsPrefix("game.text.");
        m_has_imported_dialogue = m_catalog->ContainsPrefix("game.dialogue.");
        m_imported = {};
        m_observed_revision = revision;
    }
    if (m_has_imported_dialogue && family == HOOK_TEXT_DIALOGUE) {
        m_imported = {};
        if (group == 0 && slot >= 0 && area >= 0) {
            const auto key =
                data::catalog_text::ImportedDialogueKey(std::format("area{:03}", area), static_cast<u32>(slot));
            m_imported.entry = source;
            m_imported.text = data::catalog_text::DialogueDisplayText(m_catalog->Resolve(key));
        }
    }
    if (!m_has_game_text) return;

    const TextObservation obs{
        .source_key = ptr_key,
        .family = family,
        .group = group,
        .slot = slot,
        .area = area,
    };
    const auto it = m_observed.find(ptr_key);
    if (it != m_observed.end() && it->second.obs == obs) return;
    m_observed.insert_or_assign(ptr_key, CachedSlot{obs, ResolveTranslation(obs)});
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

std::span<const TextI18nBridge::DialogueCell> TextI18nBridge::DialogueCells(const u8* entry, u32 frame) const noexcept {
    return m_capture.Cells(entry, frame);
}

std::span<const DialogueCapture::Cell> DialogueCapture::Cells(const u8* entry, u32 frame) const noexcept {
    const auto& run = m_runs[frame & 1u];
    if (!run.valid || run.entry != entry || run.frame != frame) return {};
    return std::span{run.cells}.first(run.count);
}

void DialogueCapture::Record(const u8* entry, u32 frame, Cell cell, bool supported) noexcept {
    auto& run = m_runs[frame & 1u];
    if (run.frame != frame || run.entry != entry) {
        run.count = 0;
        run.entry = entry;
        run.frame = frame;
        run.valid = true;
    }
    static_assert(kMaxDialogueCells == TEXT_LENGTH_MAX);
    if (!supported || run.count == run.cells.size()) run.valid = false;
    if (run.valid) run.cells[run.count++] = cell;
}

bool TextI18nBridge::Draw(const u8* source, i32 x, i32 y, i32 glyph, i32 style, i32 palette, i32 layer) {
    if (m_vanilla) return false;
    const CachedSlot* slot = Lookup(source);
    // The script has already expanded names, variables and links. Observe
    // only its own pen, before SYS_LinkOT increments the game frame.
    if (g_GameMode == GAME_MODE_MESSAGE && g_SysThreads[0].entry == Game_UpdateMain && g_UIMessageState.index &&
        std::cmp_equal(x, g_UIMessageWindow.text.x) && y == g_UIMessageWindow.text.y + 1) {
        const bool supported = style == HOOK_TEXT_NORMAL && std::in_range<u8>(glyph) && !palette &&
                               layer == GFX_LAYER_UI && slot == nullptr;
        m_capture.Record(g_UIMessageState.entry, g_FrameCount + 1u, {x, y, static_cast<u8>(glyph)}, supported);
    }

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
