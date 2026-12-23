#pragma once

// Pure bridge emitting speaker mood and typewriter syllable pulses from active
// BoF3 DialogueFrame text so openbof::FacialRig animates 2D portraits and 3D faces.

#include <bof3/dialogue.hpp>
#include <engine/base/strings.hpp>
#include <engine/base/types.hpp>
#include <openbof/sdk/ui.hpp>

#include <initializer_list>

namespace bof3 {

inline constexpr f32 kDefaultTypewriterCharsPerSec = 30.0f;
inline constexpr f32 kDefaultSyllablePulseSec = 0.085f;
inline constexpr u8 kUtf8OneByteMask = 0x80u;
inline constexpr u8 kUtf8TwoByteMask = 0xE0u;
inline constexpr u8 kUtf8TwoByteTag = 0xC0u;
inline constexpr u8 kUtf8ThreeByteMask = 0xF0u;
inline constexpr u8 kUtf8ThreeByteTag = 0xE0u;
inline constexpr u8 kUtf8FourByteMask = 0xF8u;
inline constexpr u8 kUtf8FourByteTag = 0xF0u;
inline constexpr u8 kUtf8ContMask = 0xC0u;
inline constexpr u8 kUtf8ContTag = 0x80u;
inline constexpr u8 kUtf8ContDataMask = 0x3Fu;
inline constexpr u8 kUtf8TwoByteDataMask = 0x1Fu;
inline constexpr u8 kUtf8ThreeByteDataMask = 0x0Fu;
inline constexpr u8 kUtf8FourByteDataMask = 0x07u;
inline constexpr u32 kUtf8Shift6 = 6u;
inline constexpr u32 kUtf8Shift12 = 12u;
inline constexpr u32 kUtf8Shift18 = 18u;
inline constexpr char32_t kReplacementCodepoint = 0xFFFDu;

struct DialogueFacialEvent {
    core::StrView speaker{};
    openbof::FacialMood mood = openbof::FacialMood::Neutral;
    char32_t codepoint = 0u;
    openbof::Viseme viseme = openbof::Viseme::Silence;
    f32 syllable_duration_sec = 0.0f;
    bool mood_changed = false;
    bool has_syllable = false;
};

class DialogueFacialBridge {
public:
    DialogueFacialBridge() = default;

    void SetEnabled(bool enabled) noexcept { m_enabled = enabled; }
    [[nodiscard]] bool IsEnabled() const noexcept { return m_enabled; }
    void SetCharsPerSecond(f32 cps) noexcept { m_chars_per_sec = cps > 0.0f ? cps : kDefaultTypewriterCharsPerSec; }
    void SetSyllablePulseSec(f32 sec) noexcept { m_syllable_pulse_sec = sec > 0.0f ? sec : kDefaultSyllablePulseSec; }

    void Reset() noexcept {
        m_node_id = {};
        m_speaker = {};
        m_text = {};
        m_cursor = 0u;
        m_char_accum = 0.0f;
        m_mood = openbof::FacialMood::Neutral;
        m_mood_dirty = false;
    }

    void BindFrame(const DialogueFrame& frame) noexcept {
        if (!m_enabled) return;
        if (frame.status != DialogueStatus::Active || frame.kind != DialogueNodeKind::Line) {
            Reset();
            return;
        }
        const bool line_changed = frame.node_id != m_node_id || frame.text != m_text || frame.speaker != m_speaker;
        if (!line_changed) {
            return;
        }
        m_node_id = frame.node_id;
        m_speaker = frame.speaker;
        m_text = frame.text;
        m_cursor = 0u;
        m_char_accum = 0.0f;
        const openbof::FacialMood next_mood = InferMood(frame.text, frame.speaker);
        m_mood_dirty = next_mood != m_mood || m_cursor == 0u;
        m_mood = next_mood;
    }

    [[nodiscard]] bool Step(f32 dt_sec, DialogueFacialEvent& out_event) noexcept {
        if (!m_enabled) {
            out_event = {};
            return false;
        }
        out_event = DialogueFacialEvent{
            .speaker = m_speaker,
            .mood = m_mood,
            .mood_changed = m_mood_dirty,
        };
        const bool emit_mood = m_mood_dirty;
        m_mood_dirty = false;
        if (m_cursor >= m_text.size()) {
            return emit_mood;
        }
        if (dt_sec > 0.0f) {
            m_char_accum += dt_sec * m_chars_per_sec;
        }
        if (m_char_accum < 1.0f) {
            return emit_mood;
        }
        m_char_accum -= 1.0f;
        char32_t cp = 0u;
        if (!DecodeNextUtf8(m_text, m_cursor, cp)) {
            return emit_mood;
        }
        out_event.codepoint = cp;
        out_event.viseme = openbof::FacialRig::ClassifySyllable(cp);
        out_event.has_syllable = out_event.viseme != openbof::Viseme::Silence;
        out_event.syllable_duration_sec = out_event.has_syllable ? m_syllable_pulse_sec : 0.0f;
        return true;
    }

    void ApplyToRig(f32 dt_sec, openbof::FacialRig& rig) noexcept {
        if (!m_enabled) return;
        DialogueFacialEvent ev{};
        if (Step(dt_sec, ev)) {
            if (ev.mood_changed) {
                rig.SetMood(ev.mood);
            }
            if (ev.has_syllable) {
                rig.FeedDialogueSyllable(ev.codepoint, ev.syllable_duration_sec);
            }
        }
        rig.Update(dt_sec);
    }

    [[nodiscard]] openbof::FacialMood CurrentMood() const noexcept { return m_mood; }
    [[nodiscard]] usize CursorBytes() const noexcept { return m_cursor; }
    [[nodiscard]] bool Finished() const noexcept { return m_cursor >= m_text.size(); }

    [[nodiscard]] static openbof::FacialMood InferMood(core::StrView line_text,
                                                       core::StrView speaker_hint = {}) noexcept {
        if (const auto tagged = ParseMoodTag(line_text); tagged != openbof::FacialMood::Neutral) {
            return tagged;
        }
        if (ContainsAny(line_text, {"?!", "!?"})) {
            return openbof::FacialMood::Surprised;
        }
        if (ContainsAny(line_text, {"...", "sorry", "Sorry", "alas", "Alas"})) {
            return openbof::FacialMood::Sad;
        }
        if (ContainsAny(line_text, {"!!", "fury", "Fury", "destroy", "Destroy", "fool", "Fool"})) {
            return openbof::FacialMood::Angry;
        }
        if (ContainsAny(line_text, {"haha", "Haha", "smile", "thank", "Thank", "glad", "welcome", "Welcome"})) {
            return openbof::FacialMood::Happy;
        }
        if (line_text.find('!') != core::StrView::npos || ContainsAny(speaker_hint, {"boss", "Boss"})) {
            return openbof::FacialMood::Determined;
        }
        return openbof::FacialMood::Neutral;
    }

    [[nodiscard]] static bool DecodeNextUtf8(core::StrView text, usize& offset, char32_t& out_cp) noexcept {
        if (offset >= text.size()) {
            return false;
        }
        const auto b0 = static_cast<u8>(text[offset]);
        if ((b0 & kUtf8OneByteMask) == 0u) {
            out_cp = static_cast<char32_t>(b0);
            ++offset;
            return true;
        }
        const auto read_cont = [&](usize idx, u8& dst) noexcept {
            if (idx >= text.size()) return false;
            const auto b = static_cast<u8>(text[idx]);
            if ((b & kUtf8ContMask) != kUtf8ContTag) return false;
            dst = static_cast<u8>(b & kUtf8ContDataMask);
            return true;
        };
        u8 c1 = 0u;
        u8 c2 = 0u;
        u8 c3 = 0u;
        if ((b0 & kUtf8TwoByteMask) == kUtf8TwoByteTag && read_cont(offset + 1u, c1)) {
            out_cp = (static_cast<char32_t>(b0 & kUtf8TwoByteDataMask) << kUtf8Shift6) | static_cast<char32_t>(c1);
            offset += 2u;
            return true;
        }
        if ((b0 & kUtf8ThreeByteMask) == kUtf8ThreeByteTag && read_cont(offset + 1u, c1) &&
            read_cont(offset + 2u, c2)) {
            out_cp = (static_cast<char32_t>(b0 & kUtf8ThreeByteDataMask) << kUtf8Shift12) |
                     (static_cast<char32_t>(c1) << kUtf8Shift6) | static_cast<char32_t>(c2);
            offset += 3u;
            return true;
        }
        if ((b0 & kUtf8FourByteMask) == kUtf8FourByteTag && read_cont(offset + 1u, c1) && read_cont(offset + 2u, c2) &&
            read_cont(offset + 3u, c3)) {
            out_cp = (static_cast<char32_t>(b0 & kUtf8FourByteDataMask) << kUtf8Shift18) |
                     (static_cast<char32_t>(c1) << kUtf8Shift12) | (static_cast<char32_t>(c2) << kUtf8Shift6) |
                     static_cast<char32_t>(c3);
            offset += 4u;
            return true;
        }
        out_cp = kReplacementCodepoint;
        ++offset;
        return true;
    }

private:
    [[nodiscard]] static bool ContainsAny(core::StrView text, std::initializer_list<core::StrView> needles) noexcept {
        for (const core::StrView needle : needles) {
            if (text.find(needle) != core::StrView::npos) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] static openbof::FacialMood ParseMoodTag(core::StrView text) noexcept {
        if (text.find("[mood:happy]") != core::StrView::npos) return openbof::FacialMood::Happy;
        if (text.find("[mood:sad]") != core::StrView::npos) return openbof::FacialMood::Sad;
        if (text.find("[mood:angry]") != core::StrView::npos) return openbof::FacialMood::Angry;
        if (text.find("[mood:surprised]") != core::StrView::npos) return openbof::FacialMood::Surprised;
        if (text.find("[mood:determined]") != core::StrView::npos) return openbof::FacialMood::Determined;
        if (text.find("[mood:blink]") != core::StrView::npos) return openbof::FacialMood::Blink;
        return openbof::FacialMood::Neutral;
    }

    core::StrView m_node_id{};
    core::StrView m_speaker{};
    core::StrView m_text{};
    usize m_cursor = 0u;
    f32 m_char_accum = 0.0f;
    f32 m_chars_per_sec = kDefaultTypewriterCharsPerSec;
    f32 m_syllable_pulse_sec = kDefaultSyllablePulseSec;
    openbof::FacialMood m_mood = openbof::FacialMood::Neutral;
    bool m_mood_dirty = false;
    bool m_enabled = true;
};

} // namespace bof3
