#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/core/events.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/modding/message_table.hpp>
#include <engine/sim/event_bus.hpp>

#include <vector>

namespace bof3::dialogue {

using ::core::f32;
using ::core::f64;
using ::core::i32;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u32;
using ::core::u8;
using ::core::usize;
inline constexpr usize kDefaultMaxCharsPerLine = 38u;
inline constexpr usize kDefaultMaxLinesPerPage = 3u;

// Matches sdk::FacialMood values 1:1 without pulling presentation/client dependencies into simulation.
enum class PortraitMood : u8 {
    Neutral = 0,
    Happy,
    Sad,
    Angry,
    Surprised,
    Determined,
    Blink,
};

// Matches sdk::Viseme values 1:1 for portrait lip-sync pulses.
enum class SpeechViseme : u8 {
    Silence = 0,
    Open,
    Wide,
    Round,
    Closed,
};

struct FacialCue {
    i32 portrait_id = -1;
    PortraitMood mood = PortraitMood::Neutral;
    SpeechViseme viseme = SpeechViseme::Silence;
    char32_t codepoint = 0u;
    bool mood_changed = false;
    bool syllable_pulse = false;
};

struct DialogueTokens {
    Str hero_name{"Ryu"};
    Str gene_name{"Whelp"};
    std::vector<std::pair<Str, Str>> custom{};
    Str leader_name{};
    Str item_name{};
    Str target_name{};
    Str number_text{};
    Str zenny_text{};
};

// Retail PS1 message control opcodes (0x05..0x16) plus opcode-driven scene/interaction commands.
enum class MessageOpcodeKind : u8 {
    None = 0u,
    PlaySe,
    SetColor,
    ResetColor,
    SetBoxPlacement,
    SetStyle,
    ToggleInstant,
    ToggleShake,
    BoxEndDelay,
    OpenSaveBrowser,
    OpenShop,
    OpenInn,
    GrantGene,
    SetFlag,
    WarpArea,
};

struct MessageOpcodeEvent {
    MessageOpcodeKind kind = MessageOpcodeKind::None;
    u32 char_position = 0u;
    u32 param_a = 0u;
    u32 param_b = 0u;
    bool on_confirm_choice0 = false;
};

struct RetailMessageRequest {
    u32 area_index = 0u;
    usize message_index = 0u;
    Str speaker{};
    Str raw_text{};
    std::vector<Str> choices{};
    i32 portrait_id = -1;
    PortraitMood mood = PortraitMood::Neutral;
    bool allow_cancel = false;
    Str speaker_key{};
    Str message_key{};
    std::vector<Str> choice_keys{};
    std::vector<i32> choice_action_ids{};
};

struct DialoguePage {
    std::vector<Str> lines{};
    std::vector<u32> pause_positions{};
    std::vector<u32> pause_ticks{};
    std::vector<MessageOpcodeEvent> opcodes{};
    i32 portrait_id = -1;
    PortraitMood mood = PortraitMood::Neutral;
    u8 panel_placement = 0u;
    u32 box_end_ticks = 0u;
};

enum class BoxState : u8 {
    Closed = 0,
    Typing,
    Paused,
    WaitPage,
    Choosing,
};

struct BoxConfig {
    usize max_chars_per_line = kDefaultMaxCharsPerLine;
    usize max_lines_per_page = kDefaultMaxLinesPerPage;
    u8 message_speed = 1u; // 0: Slow, 1: Normal, 2: Fast, 3+: Instant
};

// Portrait-wired DialogueBox consuming retail script text, speakers, choices, and portrait/facial IDs,
// emitting FacialCue mood/viseme updates in lockstep with typewriter cadence.
class DialogueBox {
public:
    static constexpr f32 kSlowCharsPerSec = 18.0f;
    static constexpr f32 kNormalCharsPerSec = 36.0f;
    static constexpr f32 kFastCharsPerSec = 72.0f;
    static constexpr u8 kInstantMessageSpeed = 3u;
    static constexpr f64 kPauseTickRateHz = 60.0;
    static constexpr u32 kInputUp = 1u << 0u;
    static constexpr u32 kInputDown = 1u << 1u;
    static constexpr u32 kInputConfirm = 1u << 4u;
    static constexpr u32 kInputCancel = 1u << 5u;
    static constexpr u32 kInputFastForward = 1u << 6u;

    void SetConfig(const BoxConfig& config) noexcept { m_config = config; }
    [[nodiscard]] const BoxConfig& Config() const noexcept { return m_config; }

    [[nodiscard]] static f32 SpeedCharsPerSecond(u8 message_speed) noexcept;
    [[nodiscard]] static Str ExpandTokens(StrView raw, const DialogueTokens& tokens);
    [[nodiscard]] static Str DecodeRetailMessageStream(Span<const u8> bytes, std::vector<Str>* out_choices = nullptr);
    [[nodiscard]] static PortraitMood InferMood(StrView text, StrView speaker = {}) noexcept;
    [[nodiscard]] static SpeechViseme ClassifyViseme(char32_t cp) noexcept;

    void Open(const RetailMessageRequest& request, const DialogueTokens& tokens = {}, sim::EventBus* bus = nullptr);
    void Close() noexcept;

    // Refreshes active localized speaker, body pages, and choice labels from an immutable MessageTable
    // without resetting choice action IDs, re-firing events, or leaving dangling views.
    bool RefreshLiveText(const modding::MessageTable& table);

    FacialCue Tick(f64 dt_sec, u32 repeated_mask, u32 pressed_mask, sim::EventBus* bus = nullptr);

    [[nodiscard]] bool Active() const noexcept { return m_state != BoxState::Closed; }
    [[nodiscard]] BoxState State() const noexcept { return m_state; }
    [[nodiscard]] const Str& Speaker() const noexcept { return m_speaker; }
    [[nodiscard]] i32 PortraitId() const noexcept { return m_portrait_id; }
    [[nodiscard]] PortraitMood CurrentMood() const noexcept { return m_mood; }
    [[nodiscard]] SpeechViseme LastViseme() const noexcept { return m_last_viseme; }
    [[nodiscard]] usize CurrentPageIndex() const noexcept { return m_page_index; }
    [[nodiscard]] usize PageCount() const noexcept { return m_pages.size(); }
    [[nodiscard]] usize RevealedChars() const noexcept { return m_revealed; }
    [[nodiscard]] usize SelectedChoice() const noexcept { return m_choice_cursor; }
    [[nodiscard]] i32 LastChoice() const noexcept { return m_last_choice; }
    [[nodiscard]] i32 SelectedChoiceActionId() const noexcept;
    [[nodiscard]] i32 LastChoiceActionId() const noexcept { return m_last_choice_action_id; }
    [[nodiscard]] Span<const Str> Choices() const noexcept { return m_choices; }
    [[nodiscard]] Span<const i32> ChoiceActionIds() const noexcept { return m_choice_action_ids; }
    [[nodiscard]] const modding::MessageLease& ActiveMessageLease() const noexcept { return m_message_lease; }
    [[nodiscard]] Span<const modding::MessageLease> ChoiceLeases() const noexcept { return m_choice_leases; }
    [[nodiscard]] Span<const MessageOpcodeEvent> PendingOpcodeEvents() const noexcept { return m_pending_opcodes; }
    void ClearPendingOpcodeEvents() noexcept { m_pending_opcodes.clear(); }
    void DrainOpcodeEvents(std::vector<MessageOpcodeEvent>& out);
    [[nodiscard]] u8 ActiveColor() const noexcept { return m_active_color; }
    [[nodiscard]] u8 PanelPlacement() const noexcept { return m_panel_placement; }
    [[nodiscard]] bool ShakeTextActive() const noexcept { return m_shake_active; }
    [[nodiscard]] bool InstantModeActive() const noexcept { return m_instant_mode; }
    [[nodiscard]] bool HasPendingSaveBrowser() const noexcept;
    [[nodiscard]] Str VisiblePageText() const;

private:
    struct ParsedMeta {
        Str clean_text{};
        i32 portrait_id = -1;
        PortraitMood mood = PortraitMood::Neutral;
        u8 panel_placement = 0u;
        u32 box_end_ticks = 0u;
        std::vector<u32> pause_pos{};
        std::vector<u32> pause_dur{};
        std::vector<MessageOpcodeEvent> opcodes{};
    };

    [[nodiscard]] ParsedMeta ParseTags(StrView expanded, i32 default_portrait, PortraitMood default_mood) const;
    void BuildPages(const ParsedMeta& meta);
    void EnterPage(usize index);
    void DispatchPageOpcodesUpTo(usize revealed_cps);
    void FinishDialogue(i32 choice, sim::EventBus* bus);

    BoxConfig m_config{};
    DialogueTokens m_tokens{};
    Str m_speaker{};
    Str m_speaker_key{};
    Str m_message_key{};
    std::vector<DialoguePage> m_pages{};
    std::vector<Str> m_choices{};
    std::vector<Str> m_choice_keys{};
    std::vector<i32> m_choice_action_ids{};
    std::vector<MessageOpcodeEvent> m_pending_opcodes{};
    std::vector<MessageOpcodeEvent> m_confirm_opcodes{};
    modding::MessageLease m_speaker_lease{};
    modding::MessageLease m_message_lease{};
    std::vector<modding::MessageLease> m_choice_leases{};
    u32 m_area_index = 0u;
    usize m_message_index = 0u;
    usize m_page_index = 0u;
    usize m_page_chars = 0u;
    usize m_revealed = 0u;
    usize m_next_pause_idx = 0u;
    usize m_next_opcode_idx = 0u;
    f64 m_char_accum = 0.0;
    f64 m_pause_remaining_sec = 0.0;
    f64 m_box_end_remaining_sec = 0.0;
    usize m_choice_cursor = 0u;
    i32 m_last_choice = -1;
    i32 m_last_choice_action_id = -1;
    i32 m_default_portrait_id = -1;
    PortraitMood m_default_mood = PortraitMood::Neutral;
    i32 m_portrait_id = -1;
    PortraitMood m_mood = PortraitMood::Neutral;
    SpeechViseme m_last_viseme = SpeechViseme::Silence;
    u8 m_active_color = 0u;
    u8 m_panel_placement = 0u;
    bool m_shake_active = false;
    bool m_instant_mode = false;
    bool m_mood_dirty = false;
    bool m_allow_cancel = false;
    BoxState m_state = BoxState::Closed;
};

} // namespace bof3::dialogue
