#include "dialogue/dialogue_box.hpp"

#include <algorithm>
#include <charconv>

namespace bof3 {
namespace {

constexpr f32 kBoxX = 14.0f;
constexpr f32 kBoxY = 166.0f;
constexpr f32 kBoxW = 292.0f;
constexpr f32 kBoxH = 62.0f;
constexpr f32 kPortraitSizePx = 44.0f;
constexpr f32 kSpeakerBoxH = 14.0f;
constexpr f32 kChoiceBoxW = 112.0f;
constexpr f32 kLineStepPx = 13.0f;
constexpr f32 kFontPx = 10.0f;
constexpr u32 kBlinkMask = 0x10u;
constexpr usize kEnSuffixBytes = 3u;
constexpr u32 kDefaultPauseTicks = 12u;
constexpr usize kPortraitPrefixLen = 9u;
constexpr usize kExprPrefixLen = 5u;
constexpr usize kMoodPrefixLen = 6u;
constexpr u32 kBoxWindowLayer = 30u;
constexpr u32 kPortraitAndChoiceLayer = 31u;
constexpr u32 kTextLayer = 32u;
constexpr u32 kIndicatorAndCursorLayer = 33u;
constexpr f32 kBoxTextPadX = 10.0f;
constexpr f32 kBoxTextPadY = 10.0f;
constexpr f32 kPortraitPadX = 8.0f;
constexpr f32 kPortraitPadY = 9.0f;
constexpr f32 kPortraitTextGap = 8.0f;
constexpr f32 kSpeakerOffsetX = 6.0f;
constexpr f32 kSpeakerWidth = 92.0f;
constexpr f32 kSpeakerTextPadX = 12.0f;
constexpr f32 kIndicatorMarginX = 16.0f;
constexpr f32 kIndicatorMarginY = 14.0f;
constexpr f32 kChoicePadH = 12.0f;
constexpr f32 kChoiceGapY = 4.0f;
constexpr f32 kChoiceRowPadY = 6.0f;
constexpr f32 kChoiceCursorPadX = 6.0f;
constexpr f32 kChoiceTextPadX = 16.0f;

[[nodiscard]] PortraitMood ParseMoodWord(StrView word) noexcept {
    if (word == "happy") return PortraitMood::Happy;
    if (word == "sad") return PortraitMood::Sad;
    if (word == "angry") return PortraitMood::Angry;
    if (word == "surprised") return PortraitMood::Surprised;
    if (word == "determined") return PortraitMood::Determined;
    if (word == "blink") return PortraitMood::Blink;
    return PortraitMood::Neutral;
}

[[nodiscard]] PortraitMood InferMood(StrView text) noexcept {
    if (text.find('!') != StrView::npos) return PortraitMood::Surprised;
    if (text.find("...") != StrView::npos) return PortraitMood::Sad;
    return PortraitMood::Neutral;
}

[[nodiscard]] bool ParseU32(StrView text, u32& out) noexcept {
    const char* begin = text.data();
    const char* end = begin + text.size();
    const auto [ptr, ec] = std::from_chars(begin, end, out);
    return ec == std::errc{} && ptr == end;
}

[[nodiscard]] i32 ParseI32(StrView text, i32 fallback) noexcept {
    i32 value = fallback;
    const char* begin = text.data();
    const char* end = begin + text.size();
    const auto [ptr, ec] = std::from_chars(begin, end, value);
    return (ec == std::errc{} && ptr == end) ? value : fallback;
}

void ReplaceAll(Str& target, StrView needle, StrView replacement) {
    if (needle.empty()) return;
    usize pos = 0u;
    while ((pos = target.find(needle, pos)) != Str::npos) {
        target.replace(pos, needle.size(), replacement);
        pos += replacement.size();
    }
}

[[nodiscard]] std::vector<Str> WrapLines(StrView text, usize max_chars) {
    std::vector<Str> out;
    if (max_chars == 0u) max_chars = 1u;
    usize start = 0u;
    while (start < text.size()) {
        const usize nl = text.find('\n', start);
        const StrView seg = nl == StrView::npos ? text.substr(start) : text.substr(start, nl - start);
        if (seg.empty()) {
            out.emplace_back();
        } else {
            usize cur = 0u;
            while (cur < seg.size()) {
                const usize rem = seg.size() - cur;
                if (rem <= max_chars) {
                    out.emplace_back(seg.substr(cur));
                    break;
                }
                usize cut = seg.rfind(' ', cur + max_chars);
                if (cut == StrView::npos || cut <= cur) {
                    cut = cur + max_chars;
                    out.emplace_back(seg.substr(cur, cut - cur));
                    cur = cut;
                } else {
                    out.emplace_back(seg.substr(cur, cut - cur));
                    cur = cut + 1u;
                }
            }
        }
        if (nl == StrView::npos) break;
        start = nl + 1u;
    }
    if (out.empty()) out.emplace_back();
    return out;
}

[[nodiscard]] usize PageCharCount(const DialoguePage& page) noexcept {
    usize total = 0u;
    for (usize i = 0u; i < page.lines.size(); ++i) {
        total += page.lines[i].size();
        if (i + 1u < page.lines.size()) ++total;
    }
    return total;
}

} // namespace

void DialogueBox::SetLocale(StrView locale) {
    m_locale = locale.empty() ? Str("en") : Str(locale);
}

StrView DialogueBox::ResolveLocaleText(const systems::LocalizationCatalog* catalog, StrView locale, StrView key,
                                       StrView fallback) noexcept {
    if (catalog == nullptr || key.empty()) return fallback;
    if (!locale.empty()) {
        Str localized_key;
        localized_key.reserve(key.size() + 1u + locale.size());
        localized_key.append(key);
        localized_key.push_back('.');
        localized_key.append(locale);
        const StrView hit = catalog->Resolve(localized_key);
        if (!hit.empty()) return hit;
    }
    const StrView direct = catalog->Resolve(key);
    if (!direct.empty()) return direct;
    if (locale != "en") {
        Str en_key;
        en_key.reserve(key.size() + kEnSuffixBytes);
        en_key.append(key);
        en_key.append(".en");
        const StrView en_hit = catalog->Resolve(en_key);
        if (!en_hit.empty()) return en_hit;
    }
    return fallback;
}

f32 DialogueBox::SpeedCharsPerSecond(u8 message_speed) noexcept {
    switch (message_speed) {
    case 0u:
        return kSlowCharsPerSec;
    case 2u:
        return kFastCharsPerSec;
    default:
        return kNormalCharsPerSec;
    }
}

Str DialogueBox::ExpandTokens(StrView raw, const DialogueTokens& tokens) {
    Str out(raw);
    ReplaceAll(out, "{hero_name}", tokens.hero_name);
    ReplaceAll(out, "{gene}", tokens.gene_name);
    for (const auto& [k, v] : tokens.custom) {
        Str needle;
        needle.reserve(k.size() + 2u);
        needle.push_back('{');
        needle.append(k);
        needle.push_back('}');
        ReplaceAll(out, needle, v);
    }
    return out;
}

DialogueBox::ParsedMeta DialogueBox::ParseTags(StrView expanded) const {
    ParsedMeta meta{};
    meta.portrait_slot = m_portrait_slot;
    meta.mood = m_mood;
    meta.clean_text.reserve(expanded.size());
    usize i = 0u;
    while (i < expanded.size()) {
        if (expanded[i] == '{') {
            const usize end = expanded.find('}', i + 1u);
            if (end != StrView::npos) {
                const StrView tag = expanded.substr(i + 1u, end - i - 1u);
                if (tag.starts_with("pause:") || tag.starts_with("wait:")) {
                    const usize colon = tag.find(':');
                    u32 ticks = kDefaultPauseTicks;
                    if (ParseU32(tag.substr(colon + 1u), ticks)) {
                        meta.pause_pos.push_back(static_cast<u32>(meta.clean_text.size()));
                        meta.pause_dur.push_back(ticks);
                    }
                    i = end + 1u;
                    continue;
                }
                if (tag == "page") {
                    meta.clean_text.push_back('\f');
                    i = end + 1u;
                    continue;
                }
                if (tag.starts_with("portrait:")) {
                    meta.portrait_slot = ParseI32(tag.substr(kPortraitPrefixLen), meta.portrait_slot);
                    i = end + 1u;
                    continue;
                }
                if (tag.starts_with("expr:")) {
                    meta.mood = ParseMoodWord(tag.substr(kExprPrefixLen));
                    i = end + 1u;
                    continue;
                }
            }
        }
        if (expanded[i] == '[' && expanded.substr(i).starts_with("[mood:")) {
            const usize end = expanded.find(']', i + kMoodPrefixLen);
            if (end != StrView::npos) {
                meta.mood = ParseMoodWord(expanded.substr(i + kMoodPrefixLen, end - (i + kMoodPrefixLen)));
                i = end + 1u;
                continue;
            }
        }
        meta.clean_text.push_back(expanded[i]);
        ++i;
    }
    return meta;
}

void DialogueBox::BuildPages(const ParsedMeta& meta) {
    m_pages.clear();
    usize start = 0u;
    usize global_offset = 0u;
    while (start <= meta.clean_text.size()) {
        const usize brk = meta.clean_text.find('\f', start);
        const StrView chunk = brk == StrView::npos ? StrView{meta.clean_text}.substr(start)
                                                   : StrView{meta.clean_text}.substr(start, brk - start);
        const auto wrapped = WrapLines(chunk, m_config.max_chars_per_line);
        usize line_idx = 0u;
        usize chunk_pos = 0u;
        while (line_idx < wrapped.size() || wrapped.empty()) {
            DialoguePage page{};
            page.portrait_slot = meta.portrait_slot;
            page.mood = meta.mood;
            const usize take = std::min(m_config.max_lines_per_page, wrapped.size() - line_idx);
            const usize page_start = global_offset + chunk_pos;
            for (usize k = 0u; k < take; ++k) {
                page.lines.push_back(wrapped[line_idx + k]);
                chunk_pos += wrapped[line_idx + k].size() + (k + 1u < take ? 1u : 0u);
            }
            const usize page_end = global_offset + chunk_pos;
            for (usize p = 0u; p < meta.pause_pos.size(); ++p) {
                if (meta.pause_pos[p] >= page_start && meta.pause_pos[p] <= page_end) {
                    page.pause_positions.push_back(static_cast<u32>(meta.pause_pos[p] - page_start));
                    page.pause_ticks.push_back(meta.pause_dur[p]);
                }
            }
            m_pages.push_back(std::move(page));
            line_idx += take;
            if (line_idx >= wrapped.size()) break;
        }
        if (brk == StrView::npos) break;
        global_offset = brk + 1u;
        start = brk + 1u;
    }
    if (m_pages.empty()) {
        m_pages.push_back(DialoguePage{{""}, {}, {}, meta.portrait_slot, meta.mood});
    }
}

void DialogueBox::EnterPage(usize index) noexcept {
    m_page_index = index;
    m_revealed = 0u;
    m_next_pause_idx = 0u;
    m_char_accum = 0.0;
    m_pause_remaining = 0u;
    if (index < m_pages.size()) {
        m_page_chars = PageCharCount(m_pages[index]);
        m_portrait_slot = m_pages[index].portrait_slot;
        m_mood = m_pages[index].mood;
    } else {
        m_page_chars = 0u;
    }
    m_state = DialogueBoxState::Typing;
}

void DialogueBox::Open(const DialogueScriptRequest& request, const DialogueTokens& tokens,
                       const systems::LocalizationCatalog* catalog, entt::dispatcher* bus) {
    m_area_index = request.area_index;
    m_message_index = request.message_index;
    m_speaker = request.speaker;
    m_portrait_slot = request.portrait_slot;
    m_mood = request.mood;
    m_allow_cancel = request.allow_cancel;
    m_choices = request.choices;
    m_choice_cursor = 0u;
    m_last_choice = -1;
    m_blink_ticks = 0u;

    const StrView resolved = ResolveLocaleText(catalog, m_locale, request.text_key, request.fallback_text);
    const Str expanded = ExpandTokens(resolved, tokens);
    const ParsedMeta meta = ParseTags(expanded);
    if (meta.mood == PortraitMood::Neutral && request.mood == PortraitMood::Neutral) {
        m_mood = InferMood(meta.clean_text);
    } else {
        m_mood = meta.mood;
    }
    m_portrait_slot = meta.portrait_slot;
    ParsedMeta final_meta = meta;
    final_meta.mood = m_mood;
    BuildPages(final_meta);
    EnterPage(0u);

    if (bus != nullptr) {
        bus->trigger(DialogueStarted{m_area_index, m_message_index});
    }
}

void DialogueBox::Close() noexcept {
    m_state = DialogueBoxState::Closed;
    m_pages.clear();
    m_choices.clear();
    m_revealed = 0u;
    m_page_chars = 0u;
}

void DialogueBox::FinishDialogue(i32 choice, entt::dispatcher* bus) {
    m_last_choice = choice;
    m_state = DialogueBoxState::Closed;
    if (bus != nullptr) {
        if (choice >= 0) {
            bus->trigger(ChoicePicked{m_message_index, choice});
        }
        bus->trigger(DialogueFinished{m_message_index, choice});
    }
}

void DialogueBox::AdvanceTypewriter(f64 dt, u8 message_speed) {
    if (m_page_index >= m_pages.size()) return;
    const auto& page = m_pages[m_page_index];
    if (m_state == DialogueBoxState::Paused) {
        if (m_pause_remaining > 0u) --m_pause_remaining;
        if (m_pause_remaining == 0u) m_state = DialogueBoxState::Typing;
        return;
    }
    if (m_state != DialogueBoxState::Typing) return;
    m_char_accum += static_cast<f64>(SpeedCharsPerSecond(message_speed)) * std::max(0.0, dt);
    while (m_char_accum >= 1.0 && m_revealed < m_page_chars) {
        m_char_accum -= 1.0;
        ++m_revealed;
        if (m_next_pause_idx < page.pause_positions.size() &&
            m_revealed >= static_cast<usize>(page.pause_positions[m_next_pause_idx])) {
            m_pause_remaining = page.pause_ticks[m_next_pause_idx];
            ++m_next_pause_idx;
            if (m_pause_remaining > 0u) {
                m_state = DialogueBoxState::Paused;
                return;
            }
        }
    }
    if (m_revealed >= m_page_chars) {
        const bool last_page = (m_page_index + 1u >= m_pages.size());
        m_state = (last_page && !m_choices.empty()) ? DialogueBoxState::Choosing : DialogueBoxState::WaitPage;
    }
}

void DialogueBox::TickTypingOrPaused(f64 dt, u8 message_speed, bool confirm) {
    if (!confirm) {
        AdvanceTypewriter(dt, message_speed);
        return;
    }
    m_revealed = m_page_chars;
    m_pause_remaining = 0u;
    const bool last_page = (m_page_index + 1u >= m_pages.size());
    m_state = (last_page && !m_choices.empty()) ? DialogueBoxState::Choosing : DialogueBoxState::WaitPage;
}

void DialogueBox::TickWaitPage(bool confirm, entt::dispatcher* bus) {
    if (!confirm) return;
    if (m_page_index + 1u < m_pages.size()) {
        EnterPage(m_page_index + 1u);
    } else {
        FinishDialogue(-1, bus);
    }
}

void DialogueBox::TickChoosing(u32 repeated, bool confirm, bool cancel, entt::dispatcher* bus) {
    const usize count = m_choices.size();
    if (count > 0u) {
        if ((repeated & openbof::kInputUp) != 0u) m_choice_cursor = (m_choice_cursor + count - 1u) % count;
        if ((repeated & openbof::kInputDown) != 0u) m_choice_cursor = (m_choice_cursor + 1u) % count;
    }
    if (confirm) {
        FinishDialogue(static_cast<i32>(m_choice_cursor), bus);
    } else if (cancel && m_allow_cancel && count > 0u) {
        FinishDialogue(static_cast<i32>(count - 1u), bus);
    }
}

void DialogueBox::Tick(f64 dt, u32 repeated, u32 pressed, u8 message_speed, entt::dispatcher* bus) {
    if (m_state == DialogueBoxState::Closed) return;
    ++m_blink_ticks;
    const bool confirm = (pressed & openbof::kInputConfirm) != 0u;
    const bool cancel = (pressed & openbof::kInputCancel) != 0u;
    switch (m_state) {
    case DialogueBoxState::Typing:
    case DialogueBoxState::Paused:
        TickTypingOrPaused(dt, message_speed, confirm);
        break;
    case DialogueBoxState::WaitPage:
        TickWaitPage(confirm, bus);
        break;
    case DialogueBoxState::Choosing:
        TickChoosing(repeated, confirm, cancel, bus);
        break;
    case DialogueBoxState::Closed:
        break;
    }
}

Str DialogueBox::VisiblePageText() const {
    if (m_page_index >= m_pages.size()) return {};
    const auto& page = m_pages[m_page_index];
    Str out;
    usize remaining = m_revealed;
    for (usize i = 0u; i < page.lines.size() && remaining > 0u; ++i) {
        const usize take = std::min(remaining, page.lines[i].size());
        out.append(page.lines[i].data(), take);
        remaining -= take;
        if (remaining > 0u && i + 1u < page.lines.size()) {
            out.push_back('\n');
            --remaining;
        }
    }
    return out;
}

f32 DialogueBox::RenderPortrait(ChromeDrawBuffer& out, const ViewportCanvas& canvas, const SkinPalette& pal,
                                Span<const u64> portrait_textures) const {
    if (m_portrait_slot < 0) return kBoxX + kBoxTextPadX;
    const f32 px = kBoxX + kPortraitPadX;
    const f32 py = kBoxY + kPortraitPadY;
    const auto idx = static_cast<usize>(m_portrait_slot);
    if (idx < portrait_textures.size() && portrait_textures[idx] != 0u) {
        out.PushSprite({{canvas.X(px), canvas.Y(py), 0.0f},
                        {canvas.W(kPortraitSizePx), canvas.H(kPortraitSizePx)},
                        {0.0f, 0.0f},
                        {0.0f, 0.0f},
                        {1.0f, 1.0f},
                        {1.0f, 1.0f, 1.0f, 1.0f},
                        portrait_textures[idx],
                        0u,
                        kPortraitAndChoiceLayer,
                        openbof::kBlendAlpha,
                        false,
                        false,
                        false,
                        false,
                        false});
    } else {
        out.PushQuad({canvas.X(px), canvas.Y(py), canvas.W(kPortraitSizePx), canvas.H(kPortraitSizePx)}, pal.shadow,
                     kPortraitAndChoiceLayer);
    }
    return px + kPortraitSizePx + kPortraitTextGap;
}

void DialogueBox::RenderSpeaker(ChromeDrawBuffer& out, WindowSkin skin, const ViewportCanvas& canvas,
                                const SkinPalette& pal) const {
    if (m_speaker.empty()) return;
    DrawChromeWindow(out, skin, canvas,
                     {kBoxX + kSpeakerOffsetX, kBoxY - kSpeakerBoxH - 2.0f, kSpeakerWidth, kSpeakerBoxH},
                     kBoxWindowLayer);
    DrawChromeText(out, canvas, kBoxX + kSpeakerTextPadX, kBoxY - kSpeakerBoxH, kFontPx, m_speaker, pal.accent,
                   kTextLayer);
}

void DialogueBox::RenderPageLines(ChromeDrawBuffer& out, const ViewportCanvas& canvas, const SkinPalette& pal,
                                  f32 text_x) const {
    const auto& page = m_pages[m_page_index];
    usize rem = m_revealed;
    for (usize i = 0u; i < page.lines.size() && rem > 0u; ++i) {
        const usize take = std::min(rem, page.lines[i].size());
        DrawChromeText(out, canvas, text_x, kBoxY + kBoxTextPadY + static_cast<f32>(i) * kLineStepPx, kFontPx,
                       StrView{page.lines[i]}.substr(0u, take), pal.text, kTextLayer);
        rem -= take;
        if (rem > 0u) --rem;
    }
}

void DialogueBox::RenderChoices(ChromeDrawBuffer& out, WindowSkin skin, const ViewportCanvas& canvas,
                                const SkinPalette& pal) const {
    if (m_state != DialogueBoxState::Choosing || m_choices.empty()) return;
    const f32 ch = kChoicePadH + static_cast<f32>(m_choices.size()) * kLineStepPx;
    const f32 cy = kBoxY - ch - kChoiceGapY;
    const f32 cx = kBoxX + kBoxW - kChoiceBoxW;
    DrawChromeWindow(out, skin, canvas, {cx, cy, kChoiceBoxW, ch}, kPortraitAndChoiceLayer);
    for (usize i = 0u; i < m_choices.size(); ++i) {
        const f32 row_y = cy + kChoiceRowPadY + static_cast<f32>(i) * kLineStepPx;
        const bool active = (i == m_choice_cursor);
        if (active) {
            DrawChromeCursor(out, canvas, cx + kChoiceCursorPadX, row_y, kFontPx, pal.accent, kIndicatorAndCursorLayer);
        }
        DrawChromeText(out, canvas, cx + kChoiceTextPadX, row_y, kFontPx, m_choices[i], active ? pal.accent : pal.text,
                       kTextLayer);
    }
}

void DialogueBox::Render(ChromeDrawBuffer& out, WindowSkin skin, const ViewportCanvas& canvas,
                         Span<const u64> portrait_textures) const {
    if (m_state == DialogueBoxState::Closed || m_page_index >= m_pages.size()) return;
    const SkinPalette pal = LookupSkinPalette(skin);
    DrawChromeWindow(out, skin, canvas, {kBoxX, kBoxY, kBoxW, kBoxH}, kBoxWindowLayer);
    const f32 text_x = RenderPortrait(out, canvas, pal, portrait_textures);
    RenderSpeaker(out, skin, canvas, pal);
    RenderPageLines(out, canvas, pal, text_x);
    if (m_state == DialogueBoxState::WaitPage && (m_blink_ticks & kBlinkMask) == 0u) {
        DrawChromeText(out, canvas, kBoxX + kBoxW - kIndicatorMarginX, kBoxY + kBoxH - kIndicatorMarginY, kFontPx, "v",
                       pal.accent, kIndicatorAndCursorLayer);
    }
    RenderChoices(out, skin, canvas, pal);
}

} // namespace bof3
