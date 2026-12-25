#include <bof3/dialogue/dialogue_box.hpp>

#include <algorithm>
#include <charconv>
#include <initializer_list>

namespace bof3::dialogue {
namespace {

constexpr u32 kDefaultPauseTicks = 12u;
constexpr usize kPortraitTagLen = 9u; // "portrait:"
constexpr usize kMoodTagLen = 5u;     // "mood:"
constexpr usize kPauseTagLen = 6u;    // "pause:"

[[nodiscard]] PortraitMood ParseMoodName(StrView word) noexcept {
    if (word == "happy") return PortraitMood::Happy;
    if (word == "sad") return PortraitMood::Sad;
    if (word == "angry") return PortraitMood::Angry;
    if (word == "surprised") return PortraitMood::Surprised;
    if (word == "determined") return PortraitMood::Determined;
    if (word == "blink") return PortraitMood::Blink;
    return PortraitMood::Neutral;
}

[[nodiscard]] bool ContainsAny(StrView text, std::initializer_list<StrView> needles) noexcept {
    return std::ranges::any_of(needles, [text](StrView needle) noexcept { return text.find(needle) != StrView::npos; });
}

[[nodiscard]] i32 ParseI32(StrView sv, i32 fallback) noexcept {
    i32 out = fallback;
    const char* begin = sv.data();
    const char* end = begin + sv.size();
    const auto [ptr, ec] = std::from_chars(begin, end, out);
    return (ec == std::errc{} && ptr == end) ? out : fallback;
}

[[nodiscard]] u32 ParseU32(StrView sv, u32 fallback) noexcept {
    u32 out = fallback;
    const char* begin = sv.data();
    const char* end = begin + sv.size();
    const auto [ptr, ec] = std::from_chars(begin, end, out);
    return (ec == std::errc{} && ptr == end) ? out : fallback;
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
    const usize limit = std::max<usize>(max_chars, 1u);
    usize start = 0u;
    while (start < text.size()) {
        const usize nl = text.find('\n', start);
        const StrView seg = nl == StrView::npos ? text.substr(start) : text.substr(start, nl - start);
        if (seg.empty()) {
            out.emplace_back();
        } else {
            usize cur = 0u;
            while (cur < seg.size()) {
                if (seg.size() - cur <= limit) {
                    out.emplace_back(seg.substr(cur));
                    break;
                }
                usize cut = seg.rfind(' ', cur + limit);
                if (cut == StrView::npos || cut <= cur) {
                    cut = cur + limit;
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
    for (const auto& line : page.lines) {
        total += line.size();
    }
    return total;
}

} // namespace

f32 DialogueBox::SpeedCharsPerSecond(u8 message_speed) noexcept {
    if (message_speed == 0u) return kSlowCharsPerSec;
    if (message_speed >= 2u) return kFastCharsPerSec;
    return kNormalCharsPerSec;
}

Str DialogueBox::ExpandTokens(StrView raw, const DialogueTokens& tokens) {
    Str out{raw};
    ReplaceAll(out, "{hero}", tokens.hero_name);
    ReplaceAll(out, "{gene}", tokens.gene_name);
    for (const auto& [k, v] : tokens.custom) {
        ReplaceAll(out, k, v);
    }
    return out;
}

PortraitMood DialogueBox::InferMood(StrView text, StrView speaker) noexcept {
    if (ContainsAny(text, {"?!", "!?"})) return PortraitMood::Surprised;
    if (ContainsAny(text, {"...", "sorry", "Sorry", "alas", "Alas"})) return PortraitMood::Sad;
    if (ContainsAny(text, {"!!", "fury", "Fury", "destroy", "Destroy", "fool", "Fool"})) return PortraitMood::Angry;
    if (ContainsAny(text, {"haha", "Haha", "smile", "thank", "Thank", "glad", "welcome", "Welcome"}))
        return PortraitMood::Happy;
    if (text.find('!') != StrView::npos || ContainsAny(speaker, {"boss", "Boss"})) return PortraitMood::Determined;
    return PortraitMood::Neutral;
}

SpeechViseme DialogueBox::ClassifyViseme(char32_t cp) noexcept {
    constexpr std::u32string_view kSilenceChars = U" \n.,!?";
    if (kSilenceChars.find(cp) != std::u32string_view::npos) return SpeechViseme::Silence;
    const char32_t lower = (cp >= U'A' && cp <= U'Z') ? static_cast<char32_t>(cp + (U'a' - U'A')) : cp;
    switch (lower) {
    case U'e':
    case U'i':
        return SpeechViseme::Wide;
    case U'o':
    case U'u':
        return SpeechViseme::Round;
    case U'm':
    case U'b':
    case U'p':
        return SpeechViseme::Closed;
    default:
        return SpeechViseme::Open;
    }
}

DialogueBox::ParsedMeta DialogueBox::ParseTags(StrView expanded, i32 default_portrait,
                                               PortraitMood default_mood) const {
    ParsedMeta meta{};
    meta.portrait_id = default_portrait;
    meta.mood = default_mood;
    bool mood_explicit = (default_mood != PortraitMood::Neutral);

    usize i = 0u;
    while (i < expanded.size()) {
        if (expanded[i] == '[') {
            const usize close = expanded.find(']', i + 1u);
            if (close != StrView::npos) {
                const StrView tag = expanded.substr(i + 1u, close - (i + 1u));
                if (tag.starts_with("portrait:")) {
                    meta.portrait_id = ParseI32(tag.substr(kPortraitTagLen), meta.portrait_id);
                    i = close + 1u;
                    continue;
                }
                if (tag.starts_with("mood:")) {
                    meta.mood = ParseMoodName(tag.substr(kMoodTagLen));
                    mood_explicit = true;
                    i = close + 1u;
                    continue;
                }
                if (tag.starts_with("pause:")) {
                    meta.pause_pos.push_back(static_cast<u32>(meta.clean_text.size()));
                    meta.pause_dur.push_back(ParseU32(tag.substr(kPauseTagLen), kDefaultPauseTicks));
                    i = close + 1u;
                    continue;
                }
            }
        }
        meta.clean_text.push_back(expanded[i]);
        ++i;
    }

    if (!mood_explicit) {
        meta.mood = InferMood(meta.clean_text, m_speaker);
    }
    return meta;
}

void DialogueBox::BuildPages(const ParsedMeta& meta) {
    m_pages.clear();
    const auto lines = WrapLines(meta.clean_text, m_config.max_chars_per_line);
    const usize per_page = std::max<usize>(m_config.max_lines_per_page, 1u);

    usize char_offset = 0u;
    for (usize start = 0u; start < lines.size(); start += per_page) {
        DialoguePage page{};
        page.portrait_id = meta.portrait_id;
        page.mood = meta.mood;
        const usize end = std::min(lines.size(), start + per_page);
        usize page_chars = 0u;
        for (usize j = start; j < end; ++j) {
            page.lines.push_back(lines[j]);
            page_chars += lines[j].size();
        }
        for (usize p = 0u; p < meta.pause_pos.size(); ++p) {
            const u32 pos = meta.pause_pos[p];
            if (pos >= char_offset && pos <= char_offset + page_chars) {
                page.pause_positions.push_back(pos - static_cast<u32>(char_offset));
                page.pause_ticks.push_back(meta.pause_dur[p]);
            }
        }
        char_offset += page_chars;
        m_pages.push_back(std::move(page));
    }
    if (m_pages.empty()) {
        DialoguePage empty{};
        empty.portrait_id = meta.portrait_id;
        empty.mood = meta.mood;
        empty.lines.emplace_back();
        m_pages.push_back(std::move(empty));
    }
}

void DialogueBox::EnterPage(usize index) noexcept {
    m_page_index = index;
    const auto& page = m_pages[index];
    m_page_chars = PageCharCount(page);
    m_revealed = 0u;
    m_next_pause_idx = 0u;
    m_char_accum = 0.0;
    m_pause_remaining = 0u;
    m_portrait_id = page.portrait_id;
    m_mood = page.mood;
    m_mood_dirty = true;
    m_state = m_page_chars == 0u ? BoxState::WaitPage : BoxState::Typing;
}

void DialogueBox::Open(const RetailMessageRequest& request, const DialogueTokens& tokens, entt::dispatcher* bus) {
    m_area_index = request.area_index;
    m_message_index = request.message_index;
    m_speaker = request.speaker;
    m_choices = request.choices;
    m_choice_cursor = 0u;
    m_last_choice = -1;
    m_allow_cancel = request.allow_cancel;
    m_last_viseme = SpeechViseme::Silence;

    const Str expanded = ExpandTokens(request.raw_text, tokens);
    const ParsedMeta meta = ParseTags(expanded, request.portrait_id, request.mood);
    BuildPages(meta);
    EnterPage(0u);
    if (bus != nullptr) {
        bus->enqueue<DialogueStarted>(DialogueStarted{.area_index = m_area_index, .message_index = m_message_index});
    }
}

void DialogueBox::Close() noexcept {
    m_state = BoxState::Closed;
    m_pages.clear();
    m_choices.clear();
    m_revealed = 0u;
    m_page_chars = 0u;
    m_last_viseme = SpeechViseme::Silence;
    m_mood_dirty = false;
}

void DialogueBox::FinishDialogue(i32 choice, entt::dispatcher* bus) {
    m_last_choice = choice;
    m_state = BoxState::Closed;
    if (bus != nullptr) {
        bus->enqueue<DialogueFinished>(DialogueFinished{.message_index = m_message_index, .choice = choice});
    }
}

namespace {

void ApplyRevealedChar(const std::vector<Str>& lines, usize char_idx, SpeechViseme& last_viseme, FacialCue& cue) {
    usize rem = char_idx;
    for (const auto& line : lines) {
        if (rem < line.size()) {
            const auto cp = static_cast<char32_t>(static_cast<u8>(line[rem]));
            last_viseme = DialogueBox::ClassifyViseme(cp);
            cue.codepoint = cp;
            cue.viseme = last_viseme;
            cue.syllable_pulse = (last_viseme != SpeechViseme::Silence);
            return;
        }
        rem -= line.size();
    }
}

void StepChoiceCursor(u32 repeated_mask, usize choice_count, usize& cursor) noexcept {
    if (choice_count == 0u) return;
    if ((repeated_mask & DialogueBox::kInputUp) != 0u) cursor = (cursor + choice_count - 1u) % choice_count;
    if ((repeated_mask & DialogueBox::kInputDown) != 0u) cursor = (cursor + 1u) % choice_count;
}

void StepTypingChars(const DialoguePage& page, f64 dt_sec, u8 speed, usize page_chars, f64& char_accum, usize& revealed,
                     usize& next_pause_idx, u32& pause_remaining, SpeechViseme& last_viseme, BoxState& state,
                     FacialCue& cue) {
    char_accum += std::max(0.0, dt_sec) * static_cast<f64>(DialogueBox::SpeedCharsPerSecond(speed));
    while (char_accum >= 1.0 && revealed < page_chars) {
        char_accum -= 1.0;
        ++revealed;
        ApplyRevealedChar(page.lines, revealed - 1u, last_viseme, cue);
        if (next_pause_idx < page.pause_positions.size() && revealed == page.pause_positions[next_pause_idx]) {
            pause_remaining = page.pause_ticks[next_pause_idx];
            ++next_pause_idx;
            state = BoxState::Paused;
            return;
        }
    }
    if (revealed >= page_chars) state = BoxState::WaitPage;
}

[[nodiscard]] ui::Viseme MapUiViseme(SpeechViseme v) noexcept {
    switch (v) {
    case SpeechViseme::Open:
        return ui::Viseme::OpenA;
    case SpeechViseme::Wide:
        return ui::Viseme::MidE;
    case SpeechViseme::Round:
        return ui::Viseme::RoundU;
    case SpeechViseme::Closed:
        return ui::Viseme::ClosedM;
    case SpeechViseme::Silence:
        return ui::Viseme::Silence;
    }
    return ui::Viseme::Silence;
}

void RenderDialogueChoices(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, ui::WindowSkin skin,
                           const ViewportCanvas& c, const ui::SkinPalette& pal, Span<const Str> choices,
                           usize choice_cursor, f32 box_y, u32 tick, u32 viewport_w, u32 viewport_h) {
    constexpr f32 kChoiceX = 184.0f;
    constexpr f32 kChoiceW = 116.0f;
    constexpr f32 kChoicePadY = 6.0f;
    constexpr f32 kChoiceRowH = 14.0f;
    constexpr f32 kChoiceGapAboveBox = 6.0f;
    constexpr f32 kChoiceCursorX = 188.0f;
    constexpr f32 kChoiceTextX = 208.0f;
    constexpr f32 kChoiceCursorPx = 10.0f;
    constexpr f32 kFontPx = 11.0f;
    constexpr u32 kChoiceWindowLayerOffset = 3u;
    constexpr u32 kChoiceContentLayerOffset = 4u;

    const f32 choice_h = kChoicePadY * 2.0f + static_cast<f32>(choices.size()) * kChoiceRowH;
    const f32 choice_y = box_y - kChoiceGapAboveBox - choice_h;
    presenter.DrawWindow(out, skin, c, {kChoiceX, choice_y, kChoiceW, choice_h},
                         ui::kDefaultWindowLayer + kChoiceWindowLayerOffset);
    for (usize i = 0u; i < choices.size(); ++i) {
        const f32 ry = choice_y + kChoicePadY + static_cast<f32>(i) * kChoiceRowH;
        const bool sel = (i == choice_cursor);
        if (sel) {
            presenter.DrawHandCursor(out, c, kChoiceCursorX, ry + 1.0f, kChoiceCursorPx, tick,
                                     ui::kDefaultCursorLayer + kChoiceContentLayerOffset);
        }
        (void)presenter.DrawText(out, c, kChoiceTextX, ry, kFontPx, choices[i], sel ? pal.accent : pal.text,
                                 ui::kDefaultTextLayer + kChoiceContentLayerOffset, viewport_w, viewport_h);
    }
}

void AdvanceTypingOrPaused(const DialoguePage& page, bool confirm, f64 dt_sec, u8 speed, usize page_chars,
                           f64& char_accum, usize& revealed, usize& next_pause_idx, u32& pause_remaining,
                           SpeechViseme& last_viseme, BoxState& state, FacialCue& cue) {
    if (confirm) {
        revealed = page_chars;
        pause_remaining = 0u;
        state = BoxState::WaitPage;
    } else if (state == BoxState::Paused) {
        if (pause_remaining > 0u) --pause_remaining;
        if (pause_remaining == 0u) state = BoxState::Typing;
    } else {
        StepTypingChars(page, dt_sec, speed, page_chars, char_accum, revealed, next_pause_idx, pause_remaining,
                        last_viseme, state, cue);
    }
}

} // namespace

FacialCue DialogueBox::Tick(f64 dt_sec, u32 repeated_mask, u32 pressed_mask, entt::dispatcher* bus) {
    FacialCue cue{
        .portrait_id = m_portrait_id,
        .mood = m_mood,
        .viseme = SpeechViseme::Silence,
        .codepoint = 0u,
        .mood_changed = m_mood_dirty,
        .syllable_pulse = false,
    };
    m_mood_dirty = false;
    if (m_state == BoxState::Closed) return cue;

    const bool confirm = (pressed_mask & kInputConfirm) != 0u;
    const bool cancel = (pressed_mask & kInputCancel) != 0u;

    if (m_state == BoxState::Typing || m_state == BoxState::Paused) {
        AdvanceTypingOrPaused(m_pages[m_page_index], confirm, dt_sec, m_config.message_speed, m_page_chars,
                              m_char_accum, m_revealed, m_next_pause_idx, m_pause_remaining, m_last_viseme, m_state,
                              cue);
        return cue;
    }
    if (m_state == BoxState::WaitPage && confirm) {
        if (m_page_index + 1u < m_pages.size()) {
            EnterPage(m_page_index + 1u);
        } else if (!m_choices.empty()) {
            m_state = BoxState::Choosing;
        } else {
            FinishDialogue(0, bus);
        }
        return cue;
    }
    if (m_state == BoxState::Choosing) {
        StepChoiceCursor(repeated_mask, m_choices.size(), m_choice_cursor);
        if (confirm)
            FinishDialogue(static_cast<i32>(m_choice_cursor), bus);
        else if (cancel && m_allow_cancel)
            FinishDialogue(-1, bus);
    }
    return cue;
}

Str DialogueBox::VisiblePageText() const {
    if (m_state == BoxState::Closed || m_page_index >= m_pages.size()) {
        return {};
    }
    const auto& page = m_pages[m_page_index];
    Str out;
    usize rem = m_revealed;
    for (usize i = 0u; i < page.lines.size(); ++i) {
        if (rem == 0u) break;
        if (i > 0u) out.push_back('\n');
        const usize take = std::min(rem, page.lines[i].size());
        out.append(page.lines[i], 0u, take);
        rem -= take;
    }
    return out;
}

void DialogueBox::Render(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, ui::WindowSkin skin, u32 tick,
                         u32 viewport_w, u32 viewport_h) const {
    if (!Active()) return;

    constexpr ui::ChromeRect kBoxRect{20.0f, 168.0f, 280.0f, 56.0f};
    constexpr f32 kPortraitX = 24.0f;
    constexpr f32 kPortraitY = 172.0f;
    constexpr f32 kPortraitH = 48.0f;
    constexpr f32 kTextLeftNoPortrait = 28.0f;
    constexpr f32 kTextLeftWithPortrait = 70.0f;
    constexpr f32 kSpeakerY = 171.0f;
    constexpr f32 kBodyWithSpeakerY = 183.0f;
    constexpr f32 kBodyNoSpeakerY = 174.0f;
    constexpr f32 kLineStepY = 12.0f;
    constexpr f32 kFontPx = 11.0f;
    constexpr f32 kPageCursorX = 284.0f;
    constexpr f32 kPageCursorY = 210.0f;
    constexpr f32 kPageCursorPx = 10.0f;
    constexpr u32 kBlinkPeriodTicks = 180u;
    constexpr u32 kBlinkStartTick = 174u;
    constexpr u32 kMaxVisibleLines = 3u;

    const ViewportCanvas c = ui::RetailUiPresenter::MakeCanvas(viewport_w, viewport_h);
    const ui::SkinPalette pal = ui::LookupSkinPalette(skin);
    presenter.DrawWindow(out, skin, c, kBoxRect, ui::kDefaultWindowLayer);

    bool has_portrait = false;
    if (m_portrait_id >= 0) {
        const auto actor = static_cast<ui::PortraitActor>(static_cast<u32>(m_portrait_id) % ui::kPortraitActorCount);
        const ui::PortraitExpressionState expr{
            .actor = actor,
            .mood = static_cast<ui::FacialMood>(static_cast<u8>(m_mood)),
            .viseme = m_state == BoxState::Typing ? MapUiViseme(m_last_viseme) : ui::Viseme::Silence,
            .blinking = (tick % kBlinkPeriodTicks) >= kBlinkStartTick,
            .flip_horizontal = false,
        };
        has_portrait = presenter.DrawPortrait(out, c, expr, kPortraitX, kPortraitY, kPortraitH, tick,
                                              ui::kDefaultWindowLayer + 2u);
    }

    const f32 text_x = has_portrait ? kTextLeftWithPortrait : kTextLeftNoPortrait;
    f32 line_y = kBodyNoSpeakerY;
    if (!m_speaker.empty()) {
        (void)presenter.DrawText(out, c, text_x, kSpeakerY, kFontPx, m_speaker, pal.accent, ui::kDefaultTextLayer,
                                 viewport_w, viewport_h);
        line_y = kBodyWithSpeakerY;
    }

    const Str visible = VisiblePageText();
    usize pos = 0u;
    u32 line_idx = 0u;
    while (pos < visible.size() && line_idx < kMaxVisibleLines) {
        const usize nl = visible.find('\n', pos);
        const StrView seg = nl == Str::npos ? StrView{visible}.substr(pos) : StrView{visible}.substr(pos, nl - pos);
        if (!seg.empty()) {
            (void)presenter.DrawText(out, c, text_x, line_y + static_cast<f32>(line_idx) * kLineStepY, kFontPx, seg,
                                     pal.text, ui::kDefaultTextLayer, viewport_w, viewport_h);
        }
        ++line_idx;
        if (nl == Str::npos) break;
        pos = nl + 1u;
    }

    if (m_state == BoxState::WaitPage) {
        presenter.DrawPageCursor(out, c, kPageCursorX, kPageCursorY, kPageCursorPx, tick, ui::kDefaultCursorLayer);
    }
    if (m_state == BoxState::Choosing && !m_choices.empty()) {
        RenderDialogueChoices(presenter, out, skin, c, pal, m_choices, m_choice_cursor, kBoxRect.y, tick, viewport_w,
                              viewport_h);
    }
}

} // namespace bof3::dialogue
