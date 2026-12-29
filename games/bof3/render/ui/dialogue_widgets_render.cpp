#include <bof3/render/ui/retail_ui_presenter.hpp>
#include <bof3/render/ui/widgets_render.hpp>
#include <bof3/systems/field/dialogue_box.hpp>

#include "widgets_internal.hpp"

namespace bof3::ui {

[[nodiscard]] bool ShouldRenderNativeUiScreen(::core::u32 screen_bit) noexcept;

namespace {

using namespace ::core;

constexpr u32 kUiScreenBitDialogue = 1u << 3u;

[[nodiscard]] Viseme MapUiViseme(dialogue::SpeechViseme v) noexcept {
    switch (v) {
    case dialogue::SpeechViseme::Open:
        return Viseme::OpenA;
    case dialogue::SpeechViseme::Wide:
        return Viseme::MidE;
    case dialogue::SpeechViseme::Round:
        return Viseme::RoundU;
    case dialogue::SpeechViseme::Closed:
        return Viseme::ClosedM;
    case dialogue::SpeechViseme::Silence:
        return Viseme::Silence;
    }
    return Viseme::Silence;
}

void RenderDialogueChoices(const RetailUiPresenter& presenter, UiDrawBatch& out, WindowSkin skin,
                           const ViewportCanvas& c, const SkinPalette& pal, Span<const Str> choices,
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
                         kDefaultWindowLayer + kChoiceWindowLayerOffset);
    for (usize i = 0u; i < choices.size(); ++i) {
        const f32 ry = choice_y + kChoicePadY + static_cast<f32>(i) * kChoiceRowH;
        const bool sel = (i == choice_cursor);
        if (sel) {
            presenter.DrawHandCursor(out, c, kChoiceCursorX, ry + 1.0f, kChoiceCursorPx, tick,
                                     kDefaultCursorLayer + kChoiceContentLayerOffset);
        }
        (void)presenter.DrawText(out, c, kChoiceTextX, ry, kFontPx, choices[i], sel ? pal.accent : pal.text,
                                 kDefaultTextLayer + kChoiceContentLayerOffset, viewport_w, viewport_h);
    }
}

} // namespace

void RenderDialogueBox(const dialogue::DialogueBox& box, const RetailUiPresenter& presenter, UiDrawBatch& out,
                       WindowSkin skin, u32 tick, u32 viewport_w, u32 viewport_h) {
    if (!ShouldRenderNativeUiScreen(kUiScreenBitDialogue)) return;
    if (!box.Active()) return;

    constexpr ChromeRect kBoxRect{20.0f, 168.0f, 280.0f, 56.0f};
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

    const ViewportCanvas c = RetailUiPresenter::MakeCanvas(viewport_w, viewport_h);
    const SkinPalette pal = LookupSkinPalette(skin);
    presenter.DrawWindow(out, skin, c, kBoxRect, kDefaultWindowLayer);

    bool has_portrait = false;
    if (box.PortraitId() >= 0) {
        const auto actor = static_cast<PortraitActor>(static_cast<u32>(box.PortraitId()) % kPortraitActorCount);
        const PortraitExpressionState expr{
            .actor = actor,
            .mood = static_cast<FacialMood>(static_cast<u8>(box.CurrentMood())),
            .viseme = box.State() == dialogue::BoxState::Typing ? MapUiViseme(box.LastViseme()) : Viseme::Silence,
            .blinking = (tick % kBlinkPeriodTicks) >= kBlinkStartTick,
            .flip_horizontal = false,
        };
        has_portrait =
            presenter.DrawPortrait(out, c, expr, kPortraitX, kPortraitY, kPortraitH, tick, kDefaultWindowLayer + 2u);
    }

    const f32 text_x = has_portrait ? kTextLeftWithPortrait : kTextLeftNoPortrait;
    f32 line_y = kBodyNoSpeakerY;
    if (!box.Speaker().empty()) {
        (void)presenter.DrawText(out, c, text_x, kSpeakerY, kFontPx, box.Speaker(), pal.accent, kDefaultTextLayer,
                                 viewport_w, viewport_h);
        line_y = kBodyWithSpeakerY;
    }

    const Str visible = box.VisiblePageText();
    usize pos = 0u;
    u32 line_idx = 0u;
    while (pos < visible.size() && line_idx < kMaxVisibleLines) {
        const usize nl = visible.find('\n', pos);
        const StrView seg = nl == Str::npos ? StrView{visible}.substr(pos) : StrView{visible}.substr(pos, nl - pos);
        if (!seg.empty()) {
            (void)presenter.DrawText(out, c, text_x, line_y + static_cast<f32>(line_idx) * kLineStepY, kFontPx, seg,
                                     pal.text, kDefaultTextLayer, viewport_w, viewport_h);
        }
        ++line_idx;
        if (nl == Str::npos) break;
        pos = nl + 1u;
    }

    if (box.State() == dialogue::BoxState::WaitPage) {
        presenter.DrawPageCursor(out, c, kPageCursorX, kPageCursorY, kPageCursorPx, tick, kDefaultCursorLayer);
    }
    if (box.State() == dialogue::BoxState::Choosing && !box.Choices().empty()) {
        RenderDialogueChoices(presenter, out, skin, c, pal, box.Choices(), box.SelectedChoice(), kBoxRect.y, tick,
                              viewport_w, viewport_h);
    }
}

} // namespace bof3::ui
