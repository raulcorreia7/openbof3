#include "dialogue_controller.hpp"

#include <algorithm>
#include <array>
#include <format>

namespace bof3 {
namespace {

constexpr u8 kUtf8OneByteMask = 0x80u;
constexpr u8 kUtf8TwoByteMask = 0xE0u;
constexpr u8 kUtf8TwoByteTag = 0xC0u;
constexpr u8 kUtf8ThreeByteMask = 0xF0u;
constexpr u8 kUtf8ThreeByteTag = 0xE0u;
constexpr u8 kUtf8FourByteMask = 0xF8u;
constexpr u8 kUtf8FourByteTag = 0xF0u;
constexpr u8 kUtf8ContMask = 0xC0u;
constexpr u8 kUtf8ContTag = 0x80u;
constexpr u8 kUtf8ContDataMask = 0x3Fu;
constexpr usize kUtf8Len2 = 2u;
constexpr usize kUtf8Len3 = 3u;
constexpr usize kUtf8Len4 = 4u;
constexpr u32 kUtf8Shift6 = 6u;
constexpr char32_t kReplacementCp = 0xFFFDu;

struct MoodPattern {
    StrView needle;
    DialogueMood mood;
};

constexpr std::array<MoodPattern, 20u> kMoodPatterns{{{"[mood:happy]", DialogueMood::Happy},
                                                      {"[mood:sad]", DialogueMood::Sad},
                                                      {"[mood:angry]", DialogueMood::Angry},
                                                      {"[mood:surprised]", DialogueMood::Surprised},
                                                      {"[mood:determined]", DialogueMood::Determined},
                                                      {"[mood:blink]", DialogueMood::Blink},
                                                      {"?!", DialogueMood::Surprised},
                                                      {"!?", DialogueMood::Surprised},
                                                      {"...", DialogueMood::Sad},
                                                      {"sorry", DialogueMood::Sad},
                                                      {"Sorry", DialogueMood::Sad},
                                                      {"alas", DialogueMood::Sad},
                                                      {"Alas", DialogueMood::Sad},
                                                      {"!!", DialogueMood::Angry},
                                                      {"fury", DialogueMood::Angry},
                                                      {"destroy", DialogueMood::Angry},
                                                      {"fool", DialogueMood::Angry},
                                                      {"haha", DialogueMood::Happy},
                                                      {"thank", DialogueMood::Happy},
                                                      {"Thank", DialogueMood::Happy}}};

constexpr char32_t kAsciiMaxCodepoint = 0x7Fu;

[[nodiscard]] bool IsSyllableCodepoint(char32_t cp) noexcept {
    constexpr StrView kSilencePunct = ".,!?:;";
    return cp > U' ' && (cp > kAsciiMaxCodepoint || kSilencePunct.find(static_cast<char>(cp)) == StrView::npos);
}

[[nodiscard]] DialogueStory BuildStoryFromRequest(const DialogueRequest& req) {
    DialogueStory story{"runtime.dialogue", "entry", {}};
    DialogueNode entry{"entry", {}};
    if (req.choices.empty()) {
        entry.body = DialogueLine{req.speaker, req.text.empty() ? Str{" "} : req.text, "end"};
    } else {
        DialogueChoiceNode node{req.text, {}};
        node.choices.reserve(req.choices.size());
        for (usize i = 0u; i < req.choices.size(); ++i) {
            node.choices.push_back(DialogueChoice{std::format("choice_{}", i), req.choices[i], {}, {}, "end"});
        }
        entry.body = std::move(node);
    }
    story.nodes.push_back(std::move(entry));
    story.nodes.push_back(DialogueNode{"end", DialogueEnd{"done"}});
    return story;
}

} // namespace

DialogueController::DialogueController() : m_scenario(&m_local_scenario), m_flags(&m_local_flags) {
    EnsureSession();
}
void DialogueController::EnsureSession() {
    if (m_session != nullptr) return;
    m_session = std::make_unique<DialogueSession>(m_scenario != nullptr ? *m_scenario : m_local_scenario,
                                                  m_flags != nullptr ? *m_flags : m_local_flags);
    m_session->SetTextResolver(&DialogueController::ResolveIdentityText, nullptr);
    m_session->Bundle().Menu().lines_per_page = m_lines_per_page;
    m_session->Bundle().Menu().choices_per_page = m_choices_per_page;
}

void DialogueController::ResetSessionBinding() {
    m_bound_node_id.clear();
    m_bound_page = m_typewriter_bytes = 0u;
    m_char_accum = 0.0f;
    m_facial = {};
    m_choice_labels.clear();
    m_presenting = false;
    if (m_facial_sink != nullptr) m_facial_sink->OnDialogueReset();
}

void DialogueController::Reset() noexcept {
    m_session.reset();
    ResetSessionBinding();
}
void DialogueController::AttachWorldState(ScenarioState* scenario, FlagStore* flags) {
    m_scenario = scenario != nullptr ? scenario : &m_local_scenario;
    m_flags = flags != nullptr ? flags : &m_local_flags;
    m_session.reset();
    ResetSessionBinding();
    EnsureSession();
}

void DialogueController::OpenRequest(const DialogueRequest& req, sim::EventBus* bus, AudioCueRing* ring) {
    (void)OpenStory(BuildStoryFromRequest(req), bus, ring);
}
bool DialogueController::OpenStory(DialogueStory story, sim::EventBus* bus, AudioCueRing* ring, StrView locale) {
    EnsureSession();
    if (!m_session->Bundle().LoadStory(std::move(story), locale)) return false;
    ResetSessionBinding();
    if (!m_session->Start()) return false;
    m_presenting = true;
    SyncFrameState(true);
    EmitAudioCue(bus, ring, AudioCueKind::DialogueOpen);
    return true;
}

bool DialogueController::SetVariable(StrView key, i64 value) {
    EnsureSession();
    DialogueState* state = m_session->State();
    if (state == nullptr) return false;
    (void)state->RegisterVariable(key);
    const DialogueWrite write{.value = value, .key = key, .kind = DialogueValueKind::Variable, .flag = false};
    return state->Commit(std::span<const DialogueWrite>(&write, 1u));
}
bool DialogueController::SetFlag(StrView key, bool value) {
    EnsureSession();
    DialogueState* state = m_session->State();
    if (state == nullptr) return false;
    (void)state->RegisterFlag(key);
    const DialogueWrite write{.value = 0, .key = key, .kind = DialogueValueKind::Flag, .flag = value};
    return state->Commit(std::span<const DialogueWrite>(&write, 1u));
}

void DialogueController::SyncChoiceLabels() {
    m_choice_labels.clear();
    if (m_session == nullptr) return;
    for (const DialogueChoiceView& ch : m_session->Frame().choices)
        m_choice_labels.emplace_back(ch.text.empty() ? ch.text_key : ch.text);
}
void DialogueController::SyncFrameState(bool reset_typewriter) {
    if (m_session == nullptr) return;
    const DialogueFrame& frame = m_session->Frame();
    const DialogueMenu::PageView page = m_session->Bundle().Page();
    const bool node_changed = StrView(m_bound_node_id) != frame.node_id;
    const bool page_changed = m_bound_page != page.page;
    if (node_changed || reset_typewriter) {
        m_bound_node_id.assign(frame.node_id);
        const DialogueMood next_mood = InferMood(frame.text, frame.speaker);
        m_facial.mood_changed = (next_mood != m_facial.mood) || reset_typewriter;
        m_facial.mood = next_mood;
        m_facial.speaker.assign(frame.speaker);
        SyncChoiceLabels();
    }
    if (node_changed || page_changed || reset_typewriter) {
        m_bound_page = page.page;
        m_typewriter_bytes = 0u;
        m_char_accum = 0.0f;
        m_facial.revealed_bytes = 0u;
        m_facial.last_codepoint = 0u;
        m_facial.has_syllable = false;
        m_facial.page_complete = page.text.empty();
        if (m_facial_sink != nullptr) m_facial_sink->OnDialogueFrame(frame);
    }
}

void DialogueController::RevealCurrentPage() {
    m_typewriter_bytes = CurrentPage().text.size();
    m_char_accum = 0.0f;
    m_facial.revealed_bytes = m_typewriter_bytes;
    m_facial.page_complete = true;
}

void DialogueController::AdvanceTypewriter(f32 dt_sec) {
    if (!IsPresenting()) return;
    const StrView text = CurrentPage().text;
    if (m_typewriter_bytes < text.size()) {
        if (dt_sec > 0.0f) m_char_accum += dt_sec * m_chars_per_sec;
        while (m_char_accum >= 1.0f && m_typewriter_bytes < text.size()) {
            m_char_accum -= 1.0f;
            char32_t cp = 0u;
            if (!DecodeNextUtf8(text, m_typewriter_bytes, cp)) break;
            m_facial.last_codepoint = cp;
            m_facial.has_syllable = IsSyllableCodepoint(cp);
        }
        m_facial.revealed_bytes = m_typewriter_bytes;
    }
    m_facial.page_complete = m_typewriter_bytes >= text.size();
    if (m_facial_sink != nullptr) m_facial_sink->OnDialogueStep(dt_sec, m_facial);
    m_facial.mood_changed = false;
}

DialogueStepOutcome DialogueController::ApplyMenuStep(const DialogueMenu::Step& step, sim::EventBus* bus,
                                                      AudioCueRing* ring) {
    switch (step.action) {
    case DialogueMenu::Action::Page:
        SyncFrameState(false);
        EmitAudioCue(bus, ring, AudioCueKind::DialogueAdvance);
        return DialogueStepOutcome::Stay;
    case DialogueMenu::Action::Advance:
        (void)m_session->Advance();
        if (IsPresenting() && m_session->Status() == DialogueStatus::Active) {
            SyncFrameState(false);
            EmitAudioCue(bus, ring, AudioCueKind::DialogueAdvance);
            return DialogueStepOutcome::Stay;
        }
        break;
    case DialogueMenu::Action::Choose:
        (void)m_session->Choose(step.choice_id);
        EmitAudioCue(bus, ring, AudioCueKind::DialogueChoice);
        if (IsPresenting() && m_session->Status() == DialogueStatus::Active) {
            SyncFrameState(false);
            return DialogueStepOutcome::Stay;
        }
        break;
    case DialogueMenu::Action::Cancel:
    case DialogueMenu::Action::Close:
        break;
    case DialogueMenu::Action::Wait:
        if (step.moved) EmitAudioCue(bus, ring, AudioCueKind::MenuCursor);
        return DialogueStepOutcome::Stay;
    }
    ResetSessionBinding();
    EmitAudioCue(bus, ring, AudioCueKind::DialogueClose);
    return DialogueStepOutcome::Closed;
}

DialogueStepOutcome DialogueController::Tick(u32 repeated, u32 pressed, f32 dt_sec, sim::EventBus* bus,
                                             AudioCueRing* ring) {
    if (!IsPresenting()) return DialogueStepOutcome::Closed;
    AdvanceTypewriter(dt_sec);

    const bool confirm = (pressed & sim::HostInputConfirm) != 0u;
    const bool cancel = (pressed & sim::HostInputCancel) != 0u;
    bool up = ((repeated | pressed) & sim::HostInputUp) != 0u;
    bool down = ((repeated | pressed) & sim::HostInputDown) != 0u;
    if (!confirm && !cancel && !up && !down) return DialogueStepOutcome::Stay;
    if (up && down) up = down = false;

    if (confirm && !m_facial.page_complete) {
        RevealCurrentPage();
        if (m_typewriter_blocks_confirm) return DialogueStepOutcome::Stay;
    }
    const DialogueMenu::Step step = m_session->Bundle().MenuStep({confirm, cancel, up, down});
    return ApplyMenuStep(step, bus, ring);
}

DialogueMood DialogueController::InferMood(StrView line_text, StrView speaker_hint) noexcept {
    for (const MoodPattern& pat : kMoodPatterns)
        if (line_text.find(pat.needle) != StrView::npos) return pat.mood;
    if (line_text.find('!') != StrView::npos || speaker_hint.find("Boss") != StrView::npos ||
        speaker_hint.find("boss") != StrView::npos)
        return DialogueMood::Determined;
    return DialogueMood::Neutral;
}
bool DialogueController::DecodeNextUtf8(StrView text, usize& offset, char32_t& out_cp) noexcept {
    if (offset >= text.size()) return false;
    const auto b0 = static_cast<u8>(text[offset]);
    if ((b0 & kUtf8OneByteMask) == 0u) {
        out_cp = static_cast<char32_t>(b0);
        ++offset;
        return true;
    }
    usize seq_len = 0u;
    if ((b0 & kUtf8TwoByteMask) == kUtf8TwoByteTag) seq_len = kUtf8Len2;
    if ((b0 & kUtf8ThreeByteMask) == kUtf8ThreeByteTag) seq_len = kUtf8Len3;
    if ((b0 & kUtf8FourByteMask) == kUtf8FourByteTag) seq_len = kUtf8Len4;
    if (seq_len == 0u || offset + seq_len > text.size()) {
        out_cp = kReplacementCp;
        ++offset;
        return true;
    }
    const auto lead_mask = static_cast<u8>((1u << (7u - seq_len)) - 1u);
    auto cp = static_cast<char32_t>(b0 & lead_mask);
    for (usize i = 1u; i < seq_len; ++i) {
        const auto cont = static_cast<u8>(text[offset + i]);
        if ((cont & kUtf8ContMask) != kUtf8ContTag) {
            out_cp = kReplacementCp;
            ++offset;
            return true;
        }
        cp = (cp << kUtf8Shift6) | static_cast<char32_t>(cont & kUtf8ContDataMask);
    }
    out_cp = cp;
    offset += seq_len;
    return true;
}

} // namespace bof3
