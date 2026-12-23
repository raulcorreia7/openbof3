#pragma once

#include <bof3/events.hpp>
#include <bof3/systems/localization.hpp>
#include <bof3/types.hpp>

#include "menu/window_chrome.hpp"

#include <array>
#include <entt/signal/dispatcher.hpp>
#include <vector>

namespace bof3 {

using namespace core;

enum class PortraitMood : u8 {
    Neutral = 0,
    Happy,
    Sad,
    Angry,
    Surprised,
    Determined,
    Blink,
};

inline constexpr usize kSupportedLocaleCount = 13u;

inline constexpr std::array<StrView, kSupportedLocaleCount> kSupportedLocales = {{
    "en",
    "ja",
    "fr",
    "de",
    "es",
    "it",
    "pt-BR",
    "zh-Hans",
    "zh-Hant",
    "ko",
    "ru",
    "pl",
    "nl",
}};

struct DialogueTokens {
    Str hero_name{"Ryu"};
    Str gene_name{"Whelp"};
    std::vector<std::pair<Str, Str>> custom{};
};

struct DialogueScriptRequest {
    u32 area_index = 0u;
    usize message_index = 0u;
    Str speaker{};
    Str text_key{};
    Str fallback_text{};
    std::vector<Str> choices{};
    i32 portrait_slot = -1;
    PortraitMood mood = PortraitMood::Neutral;
    bool allow_cancel = false;
};

struct DialoguePage {
    std::vector<Str> lines{};
    std::vector<u32> pause_positions{};
    std::vector<u32> pause_ticks{};
    i32 portrait_slot = -1;
    PortraitMood mood = PortraitMood::Neutral;
};

enum class DialogueBoxState : u8 {
    Closed = 0,
    Typing,
    Paused,
    WaitPage,
    Choosing,
};

inline constexpr usize kDefaultMaxCharsPerLine = 38u;
inline constexpr usize kDefaultMaxLinesPerPage = 3u;

struct DialogueBoxConfig {
    usize max_chars_per_line = kDefaultMaxCharsPerLine;
    usize max_lines_per_page = kDefaultMaxLinesPerPage;
    u32 speed_level = 1u; // 0: Slow, 1: Normal, 2: Fast
};

// Token-based dialogue box with typewriter cadence, pause tags, pagination,
// portrait/mood cues, choice menu, and 13-locale lookup.
class DialogueBox {
public:
    static constexpr f32 kSlowCharsPerSec = 18.0f;
    static constexpr f32 kNormalCharsPerSec = 36.0f;
    static constexpr f32 kFastCharsPerSec = 72.0f;

    void SetConfig(const DialogueBoxConfig& config) noexcept { m_config = config; }
    void SetLocale(StrView locale);
    [[nodiscard]] StrView Locale() const noexcept { return m_locale; }

    [[nodiscard]] static StrView ResolveLocaleText(const systems::LocalizationCatalog* catalog, StrView locale,
                                                   StrView key, StrView fallback) noexcept;
    [[nodiscard]] static f32 SpeedCharsPerSecond(u8 message_speed) noexcept;
    [[nodiscard]] static Str ExpandTokens(StrView raw, const DialogueTokens& tokens);

    void Open(const DialogueScriptRequest& request, const DialogueTokens& tokens,
              const systems::LocalizationCatalog* catalog = nullptr, entt::dispatcher* bus = nullptr);
    void Close() noexcept;

    void Tick(f64 dt, u32 repeated, u32 pressed, u8 message_speed, entt::dispatcher* bus = nullptr);
    void Render(ChromeDrawBuffer& out, WindowSkin skin, const ViewportCanvas& canvas,
                Span<const u64> portrait_textures = {}) const;

    [[nodiscard]] bool Active() const noexcept { return m_state != DialogueBoxState::Closed; }
    [[nodiscard]] DialogueBoxState State() const noexcept { return m_state; }
    [[nodiscard]] usize CurrentPageIndex() const noexcept { return m_page_index; }
    [[nodiscard]] usize PageCount() const noexcept { return m_pages.size(); }
    [[nodiscard]] usize RevealedChars() const noexcept { return m_revealed; }
    [[nodiscard]] usize CurrentPageLength() const noexcept { return m_page_chars; }
    [[nodiscard]] i32 PortraitSlot() const noexcept { return m_portrait_slot; }
    [[nodiscard]] PortraitMood CurrentMood() const noexcept { return m_mood; }
    [[nodiscard]] const Str& Speaker() const noexcept { return m_speaker; }
    [[nodiscard]] usize SelectedChoice() const noexcept { return m_choice_cursor; }
    [[nodiscard]] i32 LastChoice() const noexcept { return m_last_choice; }
    [[nodiscard]] usize MessageIndex() const noexcept { return m_message_index; }
    [[nodiscard]] Str VisiblePageText() const;
    [[nodiscard]] Span<const Str> Choices() const noexcept { return m_choices; }

private:
    struct ParsedMeta {
        Str clean_text;
        i32 portrait_slot = -1;
        PortraitMood mood = PortraitMood::Neutral;
        std::vector<u32> pause_pos;
        std::vector<u32> pause_dur;
    };

    [[nodiscard]] ParsedMeta ParseTags(StrView expanded) const;
    void BuildPages(const ParsedMeta& meta);
    void AdvanceTypewriter(f64 dt, u8 message_speed);
    void TickTypingOrPaused(f64 dt, u8 message_speed, bool confirm);
    void TickWaitPage(bool confirm, entt::dispatcher* bus);
    void TickChoosing(u32 repeated, bool confirm, bool cancel, entt::dispatcher* bus);
    f32 RenderPortrait(ChromeDrawBuffer& out, const ViewportCanvas& canvas, const SkinPalette& pal,
                       Span<const u64> portrait_textures) const;
    void RenderSpeaker(ChromeDrawBuffer& out, WindowSkin skin, const ViewportCanvas& canvas,
                       const SkinPalette& pal) const;
    void RenderPageLines(ChromeDrawBuffer& out, const ViewportCanvas& canvas, const SkinPalette& pal, f32 text_x) const;
    void RenderChoices(ChromeDrawBuffer& out, WindowSkin skin, const ViewportCanvas& canvas,
                       const SkinPalette& pal) const;
    void FinishDialogue(i32 choice, entt::dispatcher* bus);
    void EnterPage(usize index) noexcept;

    DialogueBoxConfig m_config{};
    Str m_locale{"en"};
    Str m_speaker{};
    std::vector<DialoguePage> m_pages{};
    std::vector<Str> m_choices{};
    u32 m_area_index = 0u;
    usize m_message_index = 0u;
    usize m_page_index = 0u;
    usize m_page_chars = 0u;
    usize m_revealed = 0u;
    usize m_next_pause_idx = 0u;
    f64 m_char_accum = 0.0;
    u32 m_pause_remaining = 0u;
    usize m_choice_cursor = 0u;
    i32 m_last_choice = -1;
    i32 m_portrait_slot = -1;
    PortraitMood m_mood = PortraitMood::Neutral;
    bool m_allow_cancel = false;
    u32 m_blink_ticks = 0u;
    DialogueBoxState m_state = DialogueBoxState::Closed;
};

} // namespace bof3
