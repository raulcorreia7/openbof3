#pragma once

// Coordinates DialogueSession (paging, choices, world variables/flags), typewriter reveal,
// and facial expression snapshots without linking engine::client into bof3_slice.

#include <bof3/audio_cues.hpp>
#include <bof3/dialogue.hpp>
#include <bof3/scenario_state.hpp>

#include "runtime_state.hpp"
#include "sys/dialogue/dialogue_session.hpp"
#include "sys/flags.hpp"

#include <memory>
#include <string>
#include <vector>

namespace bof3 {

inline constexpr f32 kDialogueDefaultCharsPerSec = 30.0f;
inline constexpr f32 kDialogueDefaultTickSec = 1.0f / 60.0f;
inline constexpr u32 kDialogueDefaultLinesPerPage = 3u;
inline constexpr u32 kDialogueDefaultChoicesPerPage = 3u;

enum class DialogueMood : u8 {
    Neutral = 0,
    Happy,
    Sad,
    Angry,
    Surprised,
    Determined,
    Blink,
};

enum class DialogueStepOutcome : u8 {
    Stay = 0,
    Closed,
};

struct DialogueFacialSnapshot {
    Str speaker;
    DialogueMood mood = DialogueMood::Neutral;
    char32_t last_codepoint = 0u;
    usize revealed_bytes = 0u;
    bool mood_changed = false;
    bool has_syllable = false;
    bool page_complete = false;
};

// Optional host/test seam adapting DialogueController updates onto bof3::DialogueFacialBridge.
class IDialogueFacialSink {
public:
    virtual ~IDialogueFacialSink() = default;
    virtual void OnDialogueFrame(const DialogueFrame& frame) = 0;
    virtual void OnDialogueStep(f32 dt_sec, const DialogueFacialSnapshot& snapshot) = 0;
    virtual void OnDialogueReset() = 0;
};

class DialogueController {
public:
    DialogueController();

    void Reset() noexcept;
    void AttachWorldState(ScenarioState* scenario, FlagStore* flags);
    void AttachFacialSink(IDialogueFacialSink* sink) noexcept { m_facial_sink = sink; }

    void SetCharsPerSecond(f32 cps) noexcept { m_chars_per_sec = cps > 0.0f ? cps : kDialogueDefaultCharsPerSec; }
    void SetTypewriterBlocksConfirm(bool block) noexcept { m_typewriter_blocks_confirm = block; }
    void SetLinesPerPage(u32 lines) noexcept {
        m_lines_per_page = lines;
        if (m_session != nullptr) m_session->Bundle().Menu().lines_per_page = m_lines_per_page;
    }
    void SetChoicesPerPage(u32 choices) noexcept {
        m_choices_per_page = choices;
        if (m_session != nullptr) m_session->Bundle().Menu().choices_per_page = m_choices_per_page;
    }

    void OpenRequest(const DialogueRequest& req, sim::EventBus* bus, AudioCueRing* ring);
    [[nodiscard]] bool OpenStory(DialogueStory story, sim::EventBus* bus, AudioCueRing* ring, StrView locale = {});

    [[nodiscard]] bool SetVariable(StrView key, i64 value);
    [[nodiscard]] bool GetVariable(StrView key, i64& out) const noexcept {
        return m_session != nullptr && m_session->State() != nullptr && m_session->State()->ReadVariable(key, out);
    }
    [[nodiscard]] bool SetFlag(StrView key, bool value);
    [[nodiscard]] bool GetFlag(StrView key, bool& out) const noexcept {
        return m_session != nullptr && m_session->State() != nullptr && m_session->State()->ReadFlag(key, out);
    }

    void AdvanceTypewriter(f32 dt_sec);
    [[nodiscard]] DialogueStepOutcome Tick(u32 repeated, u32 pressed, f32 dt_sec, sim::EventBus* bus,
                                           AudioCueRing* ring);

    void Render(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio) const;

    [[nodiscard]] bool IsPresenting() const noexcept {
        return m_presenting && m_session != nullptr && m_session->Presenting();
    }
    [[nodiscard]] const DialogueFrame& Frame() const noexcept {
        static const DialogueFrame k_empty{};
        return m_session != nullptr ? m_session->Frame() : k_empty;
    }
    [[nodiscard]] DialogueMenu::PageView CurrentPage() const noexcept {
        return m_session != nullptr ? m_session->Bundle().Page() : DialogueMenu::PageView{};
    }
    [[nodiscard]] DialogueMenu::ChoiceView CurrentChoices() const noexcept {
        return m_session != nullptr ? m_session->Bundle().Choices() : DialogueMenu::ChoiceView{};
    }
    [[nodiscard]] StrView VisiblePageText() const noexcept {
        const StrView text = CurrentPage().text;
        return text.substr(0u, m_typewriter_bytes < text.size() ? m_typewriter_bytes : text.size());
    }
    [[nodiscard]] DialogueMood CurrentMood() const noexcept { return m_facial.mood; }
    [[nodiscard]] const DialogueFacialSnapshot& LastFacialSnapshot() const noexcept { return m_facial; }
    [[nodiscard]] usize TypewriterBytes() const noexcept { return m_typewriter_bytes; }
    [[nodiscard]] bool PageComplete() const noexcept { return m_facial.page_complete; }
    [[nodiscard]] const std::vector<Str>& ChoiceLabels() const noexcept { return m_choice_labels; }

private:
    void EnsureSession();
    void ResetSessionBinding();
    void SyncFrameState(bool reset_typewriter);
    void SyncChoiceLabels();
    void RevealCurrentPage();
    [[nodiscard]] DialogueStepOutcome ApplyMenuStep(const DialogueMenu::Step& step, sim::EventBus* bus,
                                                    AudioCueRing* ring);
    [[nodiscard]] static StrView ResolveIdentityText(void*, StrView key, StrView) noexcept { return key; }
    [[nodiscard]] static DialogueMood InferMood(StrView line_text, StrView speaker_hint) noexcept;
    [[nodiscard]] static bool DecodeNextUtf8(StrView text, usize& offset, char32_t& out_cp) noexcept;

    ScenarioState m_local_scenario{};
    FlagStore m_local_flags{};
    ScenarioState* m_scenario = nullptr;
    FlagStore* m_flags = nullptr;
    std::unique_ptr<DialogueSession> m_session;
    IDialogueFacialSink* m_facial_sink = nullptr;
    DialogueFacialSnapshot m_facial{};
    std::vector<Str> m_choice_labels;
    std::string m_bound_node_id;
    usize m_bound_page = 0u;
    usize m_typewriter_bytes = 0u;
    f32 m_char_accum = 0.0f;
    f32 m_chars_per_sec = kDialogueDefaultCharsPerSec;
    u32 m_lines_per_page = kDialogueDefaultLinesPerPage;
    u32 m_choices_per_page = kDialogueDefaultChoicesPerPage;
    bool m_typewriter_blocks_confirm = false;
    bool m_presenting = false;
};

} // namespace bof3
