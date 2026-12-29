#include <bof3/systems/field/dialogue_box.hpp>
#include <engine/core/utf8.hpp>

#include <algorithm>
#include <charconv>
#include <initializer_list>

namespace bof3::dialogue {
namespace internal {

[[nodiscard]] usize CountUtf8Codepoints(StrView s) noexcept {
    usize pos = 0u;
    usize count = 0u;
    while (pos < s.size()) {
        (void)::core::DecodeUtf8Next(s, pos);
        ++count;
    }
    return count;
}

[[nodiscard]] usize Utf8ByteOffset(StrView s, usize cp_index) noexcept {
    usize pos = 0u;
    usize idx = 0u;
    while (pos < s.size() && idx < cp_index) {
        (void)::core::DecodeUtf8Next(s, pos);
        ++idx;
    }
    return pos;
}

[[nodiscard]] usize PageCharCount(const DialoguePage& page) noexcept {
    usize total = 0u;
    for (const auto& line : page.lines) total += CountUtf8Codepoints(line);
    return total;
}

} // namespace internal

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

template <typename T> [[nodiscard]] T ParseInt(StrView sv, T fallback) noexcept {
    T out = fallback;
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
            (void)::core::DecodeUtf8Next(seg, scan);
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

} // namespace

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
                    meta.portrait_id = ParseInt<i32>(tag.substr(kPortraitTagLen), meta.portrait_id);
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
                    meta.pause_pos.push_back(static_cast<u32>(internal::CountUtf8Codepoints(meta.clean_text)));
                    meta.pause_dur.push_back(ParseInt<u32>(tag.substr(kPauseTagLen), kDefaultPauseTicks));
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
            page_chars += internal::CountUtf8Codepoints(lines[j]);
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

} // namespace bof3::dialogue
