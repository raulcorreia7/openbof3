#include <bof3/systems/field/dialogue_box.hpp>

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

[[nodiscard]] char32_t DecodeUtf8(StrView s, usize& pos) noexcept {
    constexpr u8 kAsciiLimit = 0x80u;
    constexpr u8 kContMask = 0xC0u;
    constexpr u8 kContTag = 0x80u;
    constexpr u32 kContPayloadMask = 0x3Fu;
    constexpr u32 kContShift = 6u;
    constexpr u8 kLead2Mask = 0xE0u;
    constexpr u8 kLead2Tag = 0xC0u;
    constexpr u32 kLead2PayloadMask = 0x1Fu;
    constexpr u8 kLead3Mask = 0xF0u;
    constexpr u8 kLead3Tag = 0xE0u;
    constexpr u32 kLead3PayloadMask = 0x0Fu;
    constexpr u32 kLead3Shift = 12u;
    constexpr usize kSeq3Bytes = 3u;
    constexpr u8 kLead4Mask = 0xF8u;
    constexpr u8 kLead4Tag = 0xF0u;
    constexpr u32 kLead4PayloadMask = 0x07u;
    constexpr u32 kLead4Shift = 18u;
    constexpr usize kSeq4Bytes = 4u;
    constexpr char32_t kReplacementChar = 0xFFFDu;

    if (pos >= s.size()) return 0u;
    const auto b0 = static_cast<u8>(s[pos]);
    if (b0 < kAsciiLimit) {
        ++pos;
        return static_cast<char32_t>(b0);
    }
    if ((b0 & kLead2Mask) == kLead2Tag && pos + 1u < s.size()) {
        const auto b1 = static_cast<u8>(s[pos + 1u]);
        if ((b1 & kContMask) == kContTag) {
            pos += 2u;
            return static_cast<char32_t>(((b0 & kLead2PayloadMask) << kContShift) | (b1 & kContPayloadMask));
        }
    } else if ((b0 & kLead3Mask) == kLead3Tag && pos + 2u < s.size()) {
        const auto b1 = static_cast<u8>(s[pos + 1u]);
        const auto b2 = static_cast<u8>(s[pos + 2u]);
        if ((b1 & kContMask) == kContTag && (b2 & kContMask) == kContTag) {
            pos += kSeq3Bytes;
            return static_cast<char32_t>(((b0 & kLead3PayloadMask) << kLead3Shift) |
                                         ((b1 & kContPayloadMask) << kContShift) | (b2 & kContPayloadMask));
        }
    } else if ((b0 & kLead4Mask) == kLead4Tag && pos + kSeq3Bytes < s.size()) {
        const auto b1 = static_cast<u8>(s[pos + 1u]);
        const auto b2 = static_cast<u8>(s[pos + 2u]);
        const auto b3 = static_cast<u8>(s[pos + kSeq3Bytes]);
        if ((b1 & kContMask) == kContTag && (b2 & kContMask) == kContTag && (b3 & kContMask) == kContTag) {
            pos += kSeq4Bytes;
            return static_cast<char32_t>(((b0 & kLead4PayloadMask) << kLead4Shift) |
                                         ((b1 & kContPayloadMask) << kLead3Shift) |
                                         ((b2 & kContPayloadMask) << kContShift) | (b3 & kContPayloadMask));
        }
    }
    ++pos;
    return kReplacementChar;
}

[[nodiscard]] usize CountUtf8Codepoints(StrView s) noexcept {
    usize pos = 0u;
    usize count = 0u;
    while (pos < s.size()) {
        (void)DecodeUtf8(s, pos);
        ++count;
    }
    return count;
}

[[nodiscard]] usize Utf8ByteOffset(StrView s, usize cp_index) noexcept {
    usize pos = 0u;
    usize idx = 0u;
    while (pos < s.size() && idx < cp_index) {
        (void)DecodeUtf8(s, pos);
        ++idx;
    }
    return pos;
}

[[nodiscard]] std::vector<Str> WrapSegmentUtf8(StrView seg, usize limit) {
    std::vector<Str> out;
    if (seg.empty()) {
        out.emplace_back();
        return out;
    }
    usize cur_byte = 0u;
    while (cur_byte < seg.size()) {
        usize scan = cur_byte;
        usize cps = 0u;
        usize last_space_byte = StrView::npos;
        while (scan < seg.size() && cps < limit) {
            if (seg[scan] == ' ') last_space_byte = scan;
            (void)DecodeUtf8(seg, scan);
            ++cps;
        }
        if (scan >= seg.size()) {
            out.emplace_back(seg.substr(cur_byte));
            break;
        }
        if (seg[scan] == ' ') {
            out.emplace_back(seg.substr(cur_byte, scan - cur_byte));
            cur_byte = scan + 1u;
        } else if (last_space_byte != StrView::npos && last_space_byte > cur_byte) {
            out.emplace_back(seg.substr(cur_byte, last_space_byte - cur_byte));
            cur_byte = last_space_byte + 1u;
        } else {
            out.emplace_back(seg.substr(cur_byte, scan - cur_byte));
            cur_byte = scan;
        }
    }
    return out;
}

[[nodiscard]] std::vector<Str> WrapLines(StrView text, usize max_chars) {
    std::vector<Str> out;
    const usize limit = std::max<usize>(max_chars, 1u);
    usize start = 0u;
    while (start < text.size()) {
        const usize nl = text.find('\n', start);
        const StrView seg = nl == StrView::npos ? text.substr(start) : text.substr(start, nl - start);
        auto wrapped = WrapSegmentUtf8(seg, limit);
        for (auto& line : wrapped) out.push_back(std::move(line));
        if (nl == StrView::npos) break;
        start = nl + 1u;
    }
    if (out.empty()) out.emplace_back();
    return out;
}

[[nodiscard]] usize PageCharCount(const DialoguePage& page) noexcept {
    usize total = 0u;
    for (const auto& line : page.lines) {
        total += CountUtf8Codepoints(line);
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
                    meta.pause_pos.push_back(static_cast<u32>(CountUtf8Codepoints(meta.clean_text)));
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
            page_chars += CountUtf8Codepoints(lines[j]);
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
    m_pause_remaining_sec = 0.0;
    m_portrait_id = page.portrait_id;
    m_mood = page.mood;
    m_mood_dirty = true;
    m_state = m_page_chars == 0u ? BoxState::WaitPage : BoxState::Typing;
}

void DialogueBox::Open(const RetailMessageRequest& request, const DialogueTokens& tokens, sim::EventBus* bus) {
    m_area_index = request.area_index;
    m_message_index = request.message_index;
    m_tokens = tokens;
    m_speaker = request.speaker;
    m_speaker_key = request.speaker_key;
    m_message_key = request.message_key;
    m_choices = request.choices;
    m_choice_keys = request.choice_keys;
    m_choice_action_ids.clear();
    m_choice_action_ids.reserve(m_choices.size());
    for (usize i = 0u; i < m_choices.size(); ++i) {
        const i32 action_id = i < request.choice_action_ids.size() ? request.choice_action_ids[i] : static_cast<i32>(i);
        m_choice_action_ids.push_back(action_id);
    }
    m_speaker_lease = {};
    m_message_lease = {};
    m_choice_leases.assign(m_choices.size(), {});
    m_choice_cursor = 0u;
    m_last_choice = -1;
    m_last_choice_action_id = -1;
    m_default_portrait_id = request.portrait_id;
    m_default_mood = request.mood;
    m_allow_cancel = request.allow_cancel;
    m_last_viseme = SpeechViseme::Silence;

    const Str expanded = ExpandTokens(request.raw_text, tokens);
    const ParsedMeta meta = ParseTags(expanded, request.portrait_id, request.mood);
    BuildPages(meta);
    EnterPage(0u);
    if (bus != nullptr) {
        bus->Emit<DialogueStarted>(DialogueStarted{.area_index = m_area_index, .message_index = m_message_index});
    }
}

void DialogueBox::Close() noexcept {
    m_state = BoxState::Closed;
    m_pages.clear();
    m_choices.clear();
    m_choice_keys.clear();
    m_choice_action_ids.clear();
    m_speaker_lease = {};
    m_message_lease = {};
    m_choice_leases.clear();
    m_revealed = 0u;
    m_page_chars = 0u;
    m_last_viseme = SpeechViseme::Silence;
    m_mood_dirty = false;
}

i32 DialogueBox::SelectedChoiceActionId() const noexcept {
    if (m_choice_cursor >= m_choice_action_ids.size()) return -1;
    return m_choice_action_ids[m_choice_cursor];
}

bool DialogueBox::RefreshLiveText(const modding::MessageTable& table) {
    if (!Active()) return false;
    bool refreshed = false;

    if (!m_speaker_key.empty()) {
        if (auto lease = table.Lookup(m_speaker_key)) {
            m_speaker = ExpandTokens(lease.text, m_tokens);
            m_speaker_lease = std::move(lease);
            refreshed = true;
        }
    }

    const Str fallback_msg_key = "area." + std::to_string(m_area_index) + ".msg." + std::to_string(m_message_index);
    const StrView msg_key = !m_message_key.empty() ? StrView{m_message_key} : StrView{fallback_msg_key};
    if (auto lease = table.Lookup(msg_key)) {
        const BoxState saved_state = m_state;
        const usize saved_page = m_page_index;
        const usize saved_revealed = m_revealed;
        const usize saved_cursor = m_choice_cursor;

        const Str expanded = ExpandTokens(lease.text, m_tokens);
        const ParsedMeta meta = ParseTags(expanded, m_default_portrait_id, m_default_mood);
        BuildPages(meta);
        m_page_index = std::min(saved_page, m_pages.empty() ? 0u : m_pages.size() - 1u);
        const auto& page = m_pages[m_page_index];
        m_page_chars = PageCharCount(page);
        if (saved_state == BoxState::WaitPage || saved_state == BoxState::Choosing) {
            m_revealed = m_page_chars;
        } else {
            m_revealed = std::min(saved_revealed, m_page_chars);
        }
        m_next_pause_idx = 0u;
        while (m_next_pause_idx < page.pause_positions.size() && page.pause_positions[m_next_pause_idx] <= m_revealed) {
            ++m_next_pause_idx;
        }
        m_portrait_id = page.portrait_id;
        m_mood = page.mood;
        m_state = saved_state;
        m_choice_cursor = m_choices.empty() ? 0u : std::min(saved_cursor, m_choices.size() - 1u);
        m_message_lease = std::move(lease);
        refreshed = true;
    }

    if (m_choice_leases.size() < m_choices.size()) {
        m_choice_leases.resize(m_choices.size());
    }
    for (usize i = 0u; i < m_choices.size(); ++i) {
        const Str fallback_choice_key = fallback_msg_key + ".choice." + std::to_string(i);
        const StrView choice_key = (i < m_choice_keys.size() && !m_choice_keys[i].empty())
                                       ? StrView{m_choice_keys[i]}
                                       : StrView{fallback_choice_key};
        if (auto lease = table.Lookup(choice_key)) {
            m_choices[i] = ExpandTokens(lease.text, m_tokens);
            m_choice_leases[i] = std::move(lease);
            refreshed = true;
        }
    }
    return refreshed;
}

void DialogueBox::FinishDialogue(i32 choice, sim::EventBus* bus) {
    m_last_choice = choice;
    if (choice >= 0 && static_cast<usize>(choice) < m_choice_action_ids.size()) {
        m_last_choice_action_id = m_choice_action_ids[static_cast<usize>(choice)];
    } else {
        m_last_choice_action_id = choice;
    }
    m_state = BoxState::Closed;
    if (bus != nullptr) {
        bus->Emit<DialogueFinished>(DialogueFinished{.message_index = m_message_index, .choice = choice});
    }
}

namespace {

void ApplyRevealedChar(const std::vector<Str>& lines, usize char_idx, SpeechViseme& last_viseme, FacialCue& cue) {
    usize rem = char_idx;
    for (const auto& line : lines) {
        const usize line_cps = CountUtf8Codepoints(line);
        if (rem < line_cps) {
            usize byte_pos = Utf8ByteOffset(line, rem);
            const char32_t cp = DecodeUtf8(line, byte_pos);
            last_viseme = DialogueBox::ClassifyViseme(cp);
            cue.codepoint = cp;
            cue.viseme = last_viseme;
            cue.syllable_pulse = (last_viseme != SpeechViseme::Silence);
            return;
        }
        rem -= line_cps;
    }
}

void StepChoiceCursor(u32 repeated_mask, usize choice_count, usize& cursor) noexcept {
    if (choice_count == 0u) return;
    if ((repeated_mask & DialogueBox::kInputUp) != 0u) cursor = (cursor + choice_count - 1u) % choice_count;
    if ((repeated_mask & DialogueBox::kInputDown) != 0u) cursor = (cursor + 1u) % choice_count;
}

struct TypingAdvanceState {
    usize page_chars = 0u;
    f64 char_accum = 0.0;
    usize revealed = 0u;
    usize next_pause_idx = 0u;
    f64 pause_remaining_sec = 0.0;
    SpeechViseme last_viseme = SpeechViseme::Silence;
    BoxState state = BoxState::Typing;
};

void StepTypingChars(const DialoguePage& page, f64 dt_sec, u8 speed, TypingAdvanceState& st, FacialCue& cue) {
    const bool instant = (speed >= DialogueBox::kInstantMessageSpeed);
    if (!instant) {
        st.char_accum += std::max(0.0, dt_sec) * static_cast<f64>(DialogueBox::SpeedCharsPerSecond(speed));
    }
    while ((instant || st.char_accum >= 1.0) && st.revealed < st.page_chars) {
        if (!instant) st.char_accum -= 1.0;
        ++st.revealed;
        ApplyRevealedChar(page.lines, st.revealed - 1u, st.last_viseme, cue);
        if (st.next_pause_idx < page.pause_positions.size() && st.revealed == page.pause_positions[st.next_pause_idx]) {
            st.pause_remaining_sec =
                static_cast<f64>(page.pause_ticks[st.next_pause_idx]) / DialogueBox::kPauseTickRateHz;
            ++st.next_pause_idx;
            st.state = BoxState::Paused;
            return;
        }
    }
    if (st.revealed >= st.page_chars) st.state = BoxState::WaitPage;
}

void AdvanceTypingOrPaused(const DialoguePage& page, bool instant_skip, f64 dt_sec, u8 speed, TypingAdvanceState& st,
                           FacialCue& cue) {
    if (instant_skip) {
        st.revealed = st.page_chars;
        st.pause_remaining_sec = 0.0;
        st.state = BoxState::WaitPage;
        return;
    }
    if (st.state == BoxState::Paused) {
        st.pause_remaining_sec -= std::max(0.0, dt_sec);
        if (st.pause_remaining_sec <= 0.0) {
            st.pause_remaining_sec = 0.0;
            st.state = BoxState::Typing;
        }
        return;
    }
    StepTypingChars(page, dt_sec, speed, st, cue);
}

} // namespace

FacialCue DialogueBox::Tick(f64 dt_sec, u32 repeated_mask, u32 pressed_mask, sim::EventBus* bus) {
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
    const bool fast_forward = (repeated_mask & kInputFastForward) != 0u;

    if (m_state == BoxState::Typing || m_state == BoxState::Paused) {
        TypingAdvanceState st{
            .page_chars = m_page_chars,
            .char_accum = m_char_accum,
            .revealed = m_revealed,
            .next_pause_idx = m_next_pause_idx,
            .pause_remaining_sec = m_pause_remaining_sec,
            .last_viseme = m_last_viseme,
            .state = m_state,
        };
        const u8 eff_speed = fast_forward ? kInstantMessageSpeed : m_config.message_speed;
        AdvanceTypingOrPaused(m_pages[m_page_index], confirm, dt_sec, eff_speed, st, cue);
        m_char_accum = st.char_accum;
        m_revealed = st.revealed;
        m_next_pause_idx = st.next_pause_idx;
        m_pause_remaining_sec = st.pause_remaining_sec;
        m_last_viseme = st.last_viseme;
        m_state = st.state;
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
        const usize line_cps = CountUtf8Codepoints(page.lines[i]);
        const usize take_cps = std::min(rem, line_cps);
        const usize take_bytes = Utf8ByteOffset(page.lines[i], take_cps);
        out.append(page.lines[i], 0u, take_bytes);
        rem -= take_cps;
    }
    return out;
}

} // namespace bof3::dialogue
