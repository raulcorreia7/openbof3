#pragma once

#include <bof3/overlays/title/title_overlay.hpp>

#include <array>
#include <format>
#include <utility>

namespace bof3::overlays::title::detail {

inline constexpr u32 kCommandRowStart = 3u;
inline constexpr u32 kCommandRowBack = 4u;
inline constexpr u32 kCommandRowQuit = 5u;
inline constexpr u32 kCommandColStart = 10u;
inline constexpr u32 kCommandColMax = 11u;

inline constexpr i32 kMsgSpeedCount = 3;
inline constexpr i32 kWindowStyleCount = 4;
inline constexpr i32 kBackdropCount = 4;
inline constexpr u32 kConfigOptionCount = 6u;

inline constexpr f32 kMinAlpha = 0.001f;
inline constexpr u32 kBlinkMask = 0x20u;
inline constexpr f32 kDimAlpha = 0.42f;
inline constexpr f32 kIdleOptionAlpha = 0.45f;

inline constexpr u32 kNameGridFirstGapCol = 5u;
inline constexpr f32 kNameGridOriginX = 28.0f;
inline constexpr f32 kNameGridCellW = 20.0f;
inline constexpr f32 kNameGridGapW = 8.0f;
inline constexpr f32 kNameGridOriginY = 109.0f;
inline constexpr f32 kNameGridRowH = 14.0f;
inline constexpr usize kRetailNameLen = 5u;
inline constexpr usize kVisibleBrowserSlots = 8u;
inline constexpr f32 kFontPx = 12.0f;
inline constexpr f32 kSlotFontPx = 10.0f;
inline constexpr u8 kOrnateSkinOffset = 4u;

inline constexpr u32 kLayerMural = 4u;
inline constexpr u32 kLayerNumeral = 6u;
inline constexpr u32 kLayerWordmark = 7u;
inline constexpr u32 kLayerOverlay = 8u;
inline constexpr u32 kLayerPrompt = 9u;
inline constexpr u32 kLayerWindow = 10u;
inline constexpr u32 kLayerStartOption = 12u;
inline constexpr u32 kLayerBrowserWindow = 14u;
inline constexpr u32 kLayerPortrait = 15u;
inline constexpr u32 kLayerStartCursor = 16u;
inline constexpr u32 kLayerText = 20u;
inline constexpr u32 kLayerCursor = 22u;
inline constexpr u32 kLayerFade = 50u;

inline constexpr ui::ChromeRect kMuralRect{320.0f, 24.0f, 1024.0f, 192.0f};
inline constexpr ui::ChromeRect kNumeralRect{26.0f, 24.0f, 288.0f, 160.0f};
inline constexpr ui::ChromeRect kWordmarkRect{-6.0f, 28.0f, 320.0f, 128.0f};
inline constexpr ui::ChromeRect kCopyright1Rect{12.0f, 200.0f, 160.0f, 16.0f};
inline constexpr ui::ChromeRect kCopyright2Rect{12.0f, 212.0f, 304.0f, 16.0f};
inline constexpr ui::ChromeRect kTrademarkRect{262.0f, 130.0f, 12.0f, 10.0f};
inline constexpr ui::ChromeRect kPressStartRect{48.0f, 184.0f, 224.0f, 16.0f};
inline constexpr ui::ChromeRect kNewGameRect{96.0f, 80.0f, 128.0f, 16.0f};
inline constexpr ui::ChromeRect kLoadGameRect{92.0f, 112.0f, 144.0f, 16.0f};
inline constexpr f32 kStartCursorX = 66.0f;
inline constexpr f32 kStartCursorOffsetY = 2.0f;

inline constexpr ui::ChromeRect kBrowserWindowRect{28.0f, 20.0f, 264.0f, 200.0f};
inline constexpr ui::ChromeRect kBrowserTabsRect{36.0f, 26.0f, 248.0f, 16.0f};
inline constexpr f32 kBrowserRowStartY = 52.0f;
inline constexpr f32 kBrowserRowStepY = 19.0f;
inline constexpr f32 kBrowserCursorX = 34.0f;
inline constexpr f32 kBrowserTextX = 56.0f;

inline constexpr ui::ChromeRect kNameBannerRect{34.0f, 18.0f, 252.0f, 16.0f};
inline constexpr ui::ChromeRect kNameFieldRect{35.0f, 46.0f, 125.0f, 47.0f};
inline constexpr ui::ChromeRect kNameGridRect{24.0f, 103.0f, 272.0f, 123.0f};
inline constexpr f32 kNameBannerTextX = 38.0f;
inline constexpr f32 kNameBannerTextY = 20.0f;
inline constexpr f32 kNamePortraitX = 38.0f;
inline constexpr f32 kNamePortraitY = 45.0f;
inline constexpr f32 kNamePortraitH = 48.0f;
inline constexpr f32 kNameLabelX = 91.0f;
inline constexpr f32 kNameHeaderY = 56.0f;
inline constexpr f32 kNameValueY = 68.0f;

inline constexpr ui::ChromeRect kConfigWindowRect{32.0f, 20.0f, 256.0f, 200.0f};
inline constexpr f32 kConfigTitleX = 56.0f;
inline constexpr f32 kConfigTitleY = 32.0f;
inline constexpr f32 kConfigRowStartY = 56.0f;
inline constexpr f32 kConfigRowStepY = 20.0f;
inline constexpr f32 kConfigLabelX = 60.0f;
inline constexpr f32 kConfigValueX = 176.0f;
inline constexpr f32 kConfigStartX = 132.0f;
inline constexpr f32 kConfigStartY = 188.0f;
inline constexpr f32 kConfigCursorStartX = 112.0f;
inline constexpr f32 kConfigCursorRowX = 38.0f;
inline constexpr f32 kConfigCursorStartY = 190.0f;
inline constexpr f32 kConfigCursorRowOffsetY = 2.0f;

inline constexpr Vec4 kNameHeaderColor{1.0f, 0.72f, 0.45f, 1.0f};
inline constexpr Vec4 kEditCmdColor{1.0f, 0.92f, 0.35f, 1.0f};
inline constexpr Vec4 kExitCmdColor{0.92f, 0.42f, 0.36f, 1.0f};
inline constexpr Vec4 kConfigTitleColor{1.0f, 0.96f, 0.72f, 1.0f};
inline constexpr Vec4 kConfigSelLabelColor{1.0f, 0.96f, 0.62f, 1.0f};
inline constexpr Vec4 kConfigIdleLabelColor{0.92f, 0.94f, 1.0f, 1.0f};
inline constexpr Vec4 kConfigSelValueColor{1.0f, 0.98f, 0.78f, 1.0f};
inline constexpr Vec4 kConfigIdleValueColor{0.82f, 0.88f, 0.98f, 1.0f};

inline constexpr std::array<const char*, TitleOverlay::kNameGridRows> kNameGrid{{
    "ABCDEFGHIJ!?",
    "KLMNOPQRST-,",
    "UVWXYZ    . ",
    "abcdefghij  ",
    "klmnopqrst  ",
    "uvwxyz      ",
    "0123456789  ",
}};
inline constexpr std::array<const char*, 4> kNameCommands{{"Next", "Back", "Quit", "Start"}};
inline constexpr auto kMsgSpeedLabels = std::to_array<const char*>({"Slow", "Normal", "Fast"});
inline constexpr std::array<const char*, 4> kWindowColorLabels{{"Stone", "Blue", "Green", "Amber"}};
inline constexpr std::array<const char*, 4> kBackdropLabels{{"Tapestry 1", "Tapestry 2", "Tapestry 3", "Tapestry 4"}};
inline constexpr std::array<StrView, 2> kPortTabs{"Port 1 (1-15)", "Port 2 (1-15)"};

[[nodiscard]] inline ui::WindowSkin MakeSkin(const TitleConfigOptions& options) noexcept {
    return ui::SkinFromIndex(static_cast<u8>(options.window_style + kOrnateSkinOffset), options.window_clut);
}

[[nodiscard]] inline f32 NameGridX(u32 col) noexcept {
    const f32 gap1 = col >= kNameGridFirstGapCol ? kNameGridGapW : 0.0f;
    const f32 gap2 = col >= kCommandColStart ? kNameGridGapW : 0.0f;
    return kNameGridOriginX + static_cast<f32>(col) * kNameGridCellW + gap1 + gap2;
}

[[nodiscard]] inline Str FormatRetailName(const u8 name[kRetailNameLen]) {
    Str out;
    for (usize i = 0u; i < kRetailNameLen; ++i) {
        if (name[i] == 0u) break;
        out.push_back(static_cast<char>(name[i]));
    }
    return out.empty() ? Str{"---"} : out;
}

[[nodiscard]] inline Str FormatBrowserSlotLine(const save::MemoryCardSlotInfo& s, bool bracket_corrupt) {
    if (s.corrupt) return std::format("{:02}  {}", s.slot, bracket_corrupt ? "[CORRUPT]" : "CORRUPT");
    if (!s.occupied) return std::format("{:02}  --- Empty ---", s.slot);
    const auto& sum = s.summary;
    return std::format("{:02}  {} Lv{} {:02}:{:02}:{:02}", s.slot, FormatRetailName(sum.name), sum.level,
                       sum.play_clock.hours, sum.play_clock.minutes, sum.play_clock.seconds);
}

[[nodiscard]] inline auto MakeConfigRows(const TitleConfigOptions& options)
    -> std::array<std::pair<StrView, StrView>, kConfigOptionCount> {
    return {{
        {"Msg Speed", kMsgSpeedLabels[options.message_speed % static_cast<u32>(kMsgSpeedCount)]},
        {"Window Clr", kWindowColorLabels[options.window_style % static_cast<u32>(kWindowStyleCount)]},
        {"Background", kBackdropLabels[options.window_clut % static_cast<u32>(kBackdropCount)]},
        {"Sound", options.mono_sound ? "Mono" : "Stereo"},
        {"Autorun", options.autorun ? "On" : "Off"},
        {"Controller", options.controller_preset == 0u ? "Type A" : "Type B"},
    }};
}

} // namespace bof3::overlays::title::detail
