#include <bof3/systems/field/dialogue_box.hpp>
#include <engine/core/utf8.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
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
constexpr u32 kRetailGapPauseTicks = 8u;
constexpr usize kPortraitTagLen = 9u;     // "portrait:"
constexpr usize kMoodTagLen = 5u;         // "mood:"
constexpr usize kPauseTagLen = 6u;        // "pause:"
constexpr usize kSeTagLen = 3u;           // "se:"
constexpr usize kColorTagLen = 6u;        // "color:"
constexpr usize kBoxTagLen = 4u;          // "box:"
constexpr usize kStyleTagLen = 6u;        // "style:"
constexpr usize kBoxEndTagLen = 7u;       // "boxend:"
constexpr usize kSaveTagLen = 5u;         // "save:"
constexpr usize kSaveBrowserTagLen = 13u; // "save_browser:"
constexpr usize kShopTagLen = 5u;         // "shop:"
constexpr usize kInnTagLen = 4u;          // "inn:"
constexpr usize kGeneTagLen = 5u;         // "gene:"
constexpr usize kFlagTagLen = 5u;         // "flag:"
constexpr usize kWarpTagLen = 5u;         // "warp:"
constexpr u32 kWarpCoordShift = 16u;
constexpr u32 kWarpCoordMask = 0xFFFFu;

// Retail PS1 message byte opcodes (STRING_* from retail message stream).
constexpr u8 kRetailOpEnd = 0x00u;
constexpr u8 kRetailOpNewline = 0x01u;
constexpr u8 kRetailOpPage = 0x02u;
constexpr u8 kRetailOpGoto = 0x03u;
constexpr u8 kRetailOpInsert = 0x04u;
constexpr u8 kRetailOpColor = 0x05u;
constexpr u8 kRetailOpNoColor = 0x06u;
constexpr u8 kRetailOpVar = 0x07u;
constexpr u8 kRetailOpLink = 0x08u;
constexpr u8 kRetailOpNop = 0x09u;
constexpr u8 kRetailOpSe = 0x0Au;
constexpr u8 kRetailOpGap = 0x0Bu;
constexpr u8 kRetailOpBox = 0x0Cu;
constexpr u8 kRetailOpOffset = 0x0Du;
constexpr u8 kRetailOpCursor = 0x0Eu;
constexpr u8 kRetailOpStyle = 0x0Fu;
constexpr u8 kRetailOpStyleAlt = 0x10u;
constexpr u8 kRetailOpWait = 0x11u;
constexpr u8 kRetailOpSkip = 0x12u;
constexpr u8 kRetailOpSkipAlt = 0x13u;
constexpr u8 kRetailOpChoice = 0x14u;
constexpr u8 kRetailOpNum = 0x15u;
constexpr u8 kRetailOpBoxEnd = 0x16u;
constexpr u8 kRetailOpBackspace = 0x90u;
constexpr u8 kRetailSpaceByte = 0xFFu;
constexpr u8 kRetailChoiceCountMask = 0x0Fu;
constexpr u8 kRetailVarNumber = 1u;
constexpr u8 kRetailVarZenny = 2u;

[[nodiscard]] char DecodeRetailPunctuation(u8 b) noexcept {
    switch (b) {
    case 0x3Au:
        return '(';
    case 0x3Bu:
        return ')';
    case 0x3Cu:
        return ',';
    case 0x3Du:
        return '-';
    case 0x3Eu:
        return '.';
    case 0x5Cu:
        return '?';
    case 0x5Du:
        return '!';
    case 0x8Bu:
        return '+';
    case 0x8Du:
        return ',';
    case 0x8Eu:
        return '\'';
    case 0x8Fu:
        return ':';
    case kRetailSpaceByte:
        return ' ';
    default:
        return '\0';
    }
}

[[nodiscard]] bool IsRetailAlphaNum(u8 b) noexcept {
    return (b >= static_cast<u8>('0') && b <= static_cast<u8>('9')) ||
           (b >= static_cast<u8>('A') && b <= static_cast<u8>('Z')) ||
           (b >= static_cast<u8>('a') && b <= static_cast<u8>('z'));
}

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
    const StrView leader = !tokens.leader_name.empty() ? StrView{tokens.leader_name} : StrView{tokens.hero_name};
    ReplaceAll(out, "{hero_name}", tokens.hero_name);
    ReplaceAll(out, "{hero}", tokens.hero_name);
    ReplaceAll(out, "{leader}", leader);
    ReplaceAll(out, "{gene}", tokens.gene_name);
    if (!tokens.item_name.empty()) ReplaceAll(out, "{item}", tokens.item_name);
    if (!tokens.target_name.empty()) ReplaceAll(out, "{target}", tokens.target_name);
    if (!tokens.number_text.empty()) ReplaceAll(out, "{number}", tokens.number_text);
    if (!tokens.zenny_text.empty()) ReplaceAll(out, "{zenny}", tokens.zenny_text);
    for (const auto& [k, v] : tokens.custom) {
        ReplaceAll(out, k, v);
    }
    return out;
}

Str DialogueBox::DecodeRetailMessageStream(Span<const u8> bytes, std::vector<Str>* out_choices) {
    static constexpr auto kPartyNames =
        std::to_array<StrView>({"{hero_name}", "Nina", "Garr", "Teepo", "Rei", "Momo", "Peco"});
    if (out_choices != nullptr) out_choices->clear();
    Str result{};
    Str current{};
    bool selecting = false;
    usize choices_remaining = 0u;

    for (usize i = 0u; i < bytes.size(); ++i) {
        const u8 op = bytes[i];
        auto read_arg = [&]() noexcept -> u8 { return (i + 1u < bytes.size()) ? bytes[++i] : 0u; };
        switch (op) {
        case kRetailOpEnd:
            if (!selecting) {
                result = std::move(current);
                return result;
            }
            if (!current.empty() && out_choices != nullptr) out_choices->push_back(std::move(current));
            current.clear();
            if (choices_remaining <= 1u) return result;
            --choices_remaining;
            break;
        case kRetailOpNewline:
            current.push_back('\n');
            break;
        case kRetailOpPage:
            current.push_back('\f');
            break;
        case kRetailOpGoto:
            current.append("{leader}");
            break;
        case kRetailOpInsert: {
            const u8 char_idx = read_arg();
            current.append(char_idx < kPartyNames.size() ? kPartyNames[char_idx] : StrView{"{target}"});
            break;
        }
        case kRetailOpColor: {
            const u8 color = read_arg();
            current.append(std::format("[color:{}]", color));
            break;
        }
        case kRetailOpNoColor:
            current.append("[/color]");
            break;
        case kRetailOpVar: {
            const u8 slot = read_arg();
            if (slot == kRetailVarNumber) {
                current.append("{number}");
            } else if (slot == kRetailVarZenny) {
                current.append("{zenny}");
            } else {
                current.append("{item}");
            }
            break;
        }
        case kRetailOpLink: {
            const u8 link_id = read_arg();
            current.append(std::format("{{link:{}}}", link_id));
            break;
        }
        case kRetailOpNop:
            break;
        case kRetailOpSe: {
            const u8 se_id = read_arg();
            current.append(std::format("[se:{}]", se_id));
            break;
        }
        case kRetailOpGap:
            current.append("[gap]");
            break;
        case kRetailOpBox: {
            const u8 arg = read_arg();
            if (selecting) {
                choices_remaining = arg & kRetailChoiceCountMask;
            } else {
                current.append(std::format("[box:{}]", arg));
            }
            break;
        }
        case kRetailOpOffset:
            current.append("[shake]");
            break;
        case kRetailOpCursor:
            current.append("[/shake]");
            break;
        case kRetailOpStyle: {
            const u8 style = read_arg();
            current.append(std::format("[style:{}]", style));
            break;
        }
        case kRetailOpStyleAlt:
        case kRetailOpWait:
            current.append("[instant]");
            break;
        case kRetailOpSkip:
        case kRetailOpSkipAlt:
            (void)read_arg();
            break;
        case kRetailOpChoice:
            (void)read_arg();
            result = std::move(current);
            current.clear();
            selecting = true;
            break;
        case kRetailOpNum:
            (void)read_arg();
            current.append("{number}");
            break;
        case kRetailOpBoxEnd: {
            const u8 ticks = read_arg();
            if (selecting) {
                if (!current.empty() && out_choices != nullptr) out_choices->push_back(std::move(current));
                current.clear();
                if (choices_remaining <= 1u) return result;
                --choices_remaining;
            } else {
                current.append(std::format("[boxend:{}]", ticks));
            }
            break;
        }
        case kRetailOpBackspace:
            if (!current.empty()) current.pop_back();
            break;
        default:
            if (IsRetailAlphaNum(op)) {
                current.push_back(static_cast<char>(op));
            } else if (const char punct = DecodeRetailPunctuation(op); punct != '\0') {
                current.push_back(punct);
            }
            break;
        }
    }
    if (!selecting) result = std::move(current);
    return result;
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

namespace {

[[nodiscard]] bool ParsePairParams(StrView s, u32& out_a, u32& out_b, u32 default_a, u32 default_b) noexcept {
    const usize sep = s.find(':');
    if (sep == StrView::npos) {
        out_a = ParseInt<u32>(s, default_a);
        out_b = default_b;
        return true;
    }
    out_a = ParseInt<u32>(s.substr(0u, sep), default_a);
    out_b = ParseInt<u32>(s.substr(sep + 1u), default_b);
    return true;
}

[[nodiscard]] bool TryParseOpcodeTag(StrView tag, u32 cp_pos, bool has_choices, u8& panel_placement, u32& box_end_ticks,
                                     std::vector<u32>& pause_pos, std::vector<u32>& pause_dur,
                                     std::vector<MessageOpcodeEvent>& opcodes, Str& clean_text) {
    if (tag == "page") {
        clean_text.push_back('\f');
        return true;
    }
    if (tag == "gap") {
        pause_pos.push_back(cp_pos);
        pause_dur.push_back(kRetailGapPauseTicks);
        return true;
    }
    if (tag.starts_with("se:")) {
        opcodes.push_back({.kind = MessageOpcodeKind::PlaySe,
                           .char_position = cp_pos,
                           .param_a = ParseInt<u32>(tag.substr(kSeTagLen), 0u)});
        return true;
    }
    if (tag.starts_with("color:")) {
        opcodes.push_back({.kind = MessageOpcodeKind::SetColor,
                           .char_position = cp_pos,
                           .param_a = ParseInt<u32>(tag.substr(kColorTagLen), 0u)});
        return true;
    }
    if (tag == "/color" || tag == "nocolor") {
        opcodes.push_back({.kind = MessageOpcodeKind::ResetColor, .char_position = cp_pos});
        return true;
    }
    if (tag.starts_with("box:")) {
        const u32 placement = ParseInt<u32>(tag.substr(kBoxTagLen), 0u);
        panel_placement = static_cast<u8>(placement & 0xFFu);
        opcodes.push_back({.kind = MessageOpcodeKind::SetBoxPlacement, .char_position = cp_pos, .param_a = placement});
        return true;
    }
    if (tag.starts_with("style:")) {
        opcodes.push_back({.kind = MessageOpcodeKind::SetStyle,
                           .char_position = cp_pos,
                           .param_a = ParseInt<u32>(tag.substr(kStyleTagLen), 0u)});
        return true;
    }
    if (tag == "shake" || tag == "offset") {
        opcodes.push_back({.kind = MessageOpcodeKind::ToggleShake, .char_position = cp_pos, .param_a = 1u});
        return true;
    }
    if (tag == "/shake" || tag == "cursor") {
        opcodes.push_back({.kind = MessageOpcodeKind::ToggleShake, .char_position = cp_pos, .param_a = 0u});
        return true;
    }
    if (tag == "instant" || tag == "/instant" || tag == "wait") {
        opcodes.push_back({.kind = MessageOpcodeKind::ToggleInstant, .char_position = cp_pos});
        return true;
    }
    if (tag.starts_with("boxend:")) {
        box_end_ticks = ParseInt<u32>(tag.substr(kBoxEndTagLen), 0u);
        opcodes.push_back({.kind = MessageOpcodeKind::BoxEndDelay, .char_position = cp_pos, .param_a = box_end_ticks});
        return true;
    }
    if (tag == "save" || tag == "save_browser" || tag.starts_with("save:") || tag.starts_with("save_browser:")) {
        u32 slot = 1u;
        u32 port = 0u;
        if (tag.starts_with("save:")) {
            (void)ParsePairParams(tag.substr(kSaveTagLen), slot, port, 1u, 0u);
        } else if (tag.starts_with("save_browser:")) {
            (void)ParsePairParams(tag.substr(kSaveBrowserTagLen), slot, port, 1u, 0u);
        }
        opcodes.push_back({.kind = MessageOpcodeKind::OpenSaveBrowser,
                           .char_position = cp_pos,
                           .param_a = slot,
                           .param_b = port,
                           .on_confirm_choice0 = has_choices});
        return true;
    }
    if (tag.starts_with("shop:")) {
        opcodes.push_back({.kind = MessageOpcodeKind::OpenShop,
                           .char_position = cp_pos,
                           .param_a = ParseInt<u32>(tag.substr(kShopTagLen), 0u),
                           .on_confirm_choice0 = has_choices});
        return true;
    }
    if (tag.starts_with("inn:")) {
        opcodes.push_back({.kind = MessageOpcodeKind::OpenInn,
                           .char_position = cp_pos,
                           .param_a = ParseInt<u32>(tag.substr(kInnTagLen), 10u),
                           .on_confirm_choice0 = has_choices});
        return true;
    }
    if (tag.starts_with("gene:")) {
        opcodes.push_back({.kind = MessageOpcodeKind::GrantGene,
                           .char_position = cp_pos,
                           .param_a = ParseInt<u32>(tag.substr(kGeneTagLen), 0u)});
        return true;
    }
    if (tag.starts_with("flag:")) {
        u32 flag_id = 0u;
        u32 val = 1u;
        (void)ParsePairParams(tag.substr(kFlagTagLen), flag_id, val, 0u, 1u);
        opcodes.push_back(
            {.kind = MessageOpcodeKind::SetFlag, .char_position = cp_pos, .param_a = flag_id, .param_b = val});
        return true;
    }
    if (tag.starts_with("warp:")) {
        const StrView body = tag.substr(kWarpTagLen);
        u32 area_id = 0u;
        u32 x = 0u;
        u32 z = 0u;
        const usize sep1 = body.find(':');
        if (sep1 == StrView::npos) {
            area_id = ParseInt<u32>(body, 0u);
        } else {
            area_id = ParseInt<u32>(body.substr(0u, sep1), 0u);
            (void)ParsePairParams(body.substr(sep1 + 1u), x, z, 0u, 0u);
        }
        opcodes.push_back({.kind = MessageOpcodeKind::WarpArea,
                           .char_position = cp_pos,
                           .param_a = area_id,
                           .param_b = ((x & kWarpCoordMask) << kWarpCoordShift) | (z & kWarpCoordMask)});
        return true;
    }
    return false;
}

} // namespace

DialogueBox::ParsedMeta DialogueBox::ParseTags(StrView expanded, i32 default_portrait,
                                               PortraitMood default_mood) const {
    ParsedMeta meta{};
    meta.portrait_id = default_portrait;
    meta.mood = default_mood;
    bool mood_explicit = (default_mood != PortraitMood::Neutral);
    const bool has_choices = !m_choices.empty();

    usize i = 0u;
    while (i < expanded.size()) {
        if (expanded[i] == '[') {
            const usize close = expanded.find(']', i + 1u);
            if (close != StrView::npos) {
                const StrView tag = expanded.substr(i + 1u, close - (i + 1u));
                const u32 cp_pos = static_cast<u32>(internal::CountUtf8Codepoints(meta.clean_text));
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
                    meta.pause_pos.push_back(cp_pos);
                    meta.pause_dur.push_back(ParseInt<u32>(tag.substr(kPauseTagLen), kDefaultPauseTicks));
                    i = close + 1u;
                    continue;
                }
                if (TryParseOpcodeTag(tag, cp_pos, has_choices, meta.panel_placement, meta.box_end_ticks,
                                      meta.pause_pos, meta.pause_dur, meta.opcodes, meta.clean_text)) {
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
    const usize per_page = std::max<usize>(m_config.max_lines_per_page, 1u);

    // Retail STRING_PAGE ('\f') forces hard page breaks; each segment then wraps to box dimensions.
    usize seg_byte_start = 0u;
    usize raw_cp_offset = 0u;
    while (seg_byte_start <= meta.clean_text.size()) {
        const usize ff = meta.clean_text.find('\f', seg_byte_start);
        const StrView seg = (ff == Str::npos) ? StrView{meta.clean_text}.substr(seg_byte_start)
                                              : StrView{meta.clean_text}.substr(seg_byte_start, ff - seg_byte_start);
        const auto lines = WrapLines(seg, m_config.max_chars_per_line);
        const usize seg_visible_cps = internal::CountUtf8Codepoints(seg);
        usize seg_page_cp = 0u;
        for (usize start = 0u; start < lines.size(); start += per_page) {
            DialoguePage page{};
            page.portrait_id = meta.portrait_id;
            page.mood = meta.mood;
            page.panel_placement = meta.panel_placement;
            page.box_end_ticks = meta.box_end_ticks;
            const usize end = std::min(lines.size(), start + per_page);
            usize page_chars = 0u;
            for (usize j = start; j < end; ++j) {
                page.lines.push_back(lines[j]);
                page_chars += internal::CountUtf8Codepoints(lines[j]);
            }
            const usize page_raw_lo = raw_cp_offset + seg_page_cp;
            const usize page_raw_hi = page_raw_lo + page_chars;
            for (usize p = 0u; p < meta.pause_pos.size(); ++p) {
                const u32 pos = meta.pause_pos[p];
                if (pos >= page_raw_lo && pos <= page_raw_hi) {
                    page.pause_positions.push_back(pos - static_cast<u32>(page_raw_lo));
                    page.pause_ticks.push_back(meta.pause_dur[p]);
                }
            }
            for (const auto& op : meta.opcodes) {
                if (op.on_confirm_choice0) continue;
                if (op.char_position >= page_raw_lo && op.char_position <= page_raw_hi) {
                    MessageOpcodeEvent local = op;
                    local.char_position = op.char_position - static_cast<u32>(page_raw_lo);
                    page.opcodes.push_back(local);
                }
            }
            seg_page_cp += page_chars;
            m_pages.push_back(std::move(page));
        }
        raw_cp_offset += seg_visible_cps;
        if (ff == Str::npos) break;
        ++raw_cp_offset; // account for '\f' codepoint in meta.clean_text
        seg_byte_start = ff + 1u;
    }

    if (m_pages.empty()) {
        DialoguePage empty{};
        empty.portrait_id = meta.portrait_id;
        empty.mood = meta.mood;
        empty.panel_placement = meta.panel_placement;
        empty.box_end_ticks = meta.box_end_ticks;
        empty.lines.emplace_back();
        m_pages.push_back(std::move(empty));
    }
}

} // namespace bof3::dialogue
