#include "menus_and_world.hpp"
#include "ui/canvas.hpp"

#include <array>
#include <format>

namespace bof3 {
namespace {

constexpr u32 kMenuPageCount = 10u;
constexpr u32 kCampActionCount = 4u;
constexpr u32 kShopActionCount = 3u;
constexpr u32 kGameOverOptionCount = 2u;
constexpr f32 kShopZennyRowOffset = 4.0f;
constexpr f32 kPanelX = 48.0f;
constexpr f32 kPanelY = 48.0f;
constexpr f32 kPanelW = 224.0f;
constexpr f32 kPanelH = 144.0f;
constexpr f32 kTextX = 64.0f;
constexpr f32 kTextStartY = 64.0f;
constexpr f32 kTextStepY = 12.0f;
constexpr f32 kTextHeight = 9.0f;
constexpr f32 kDialogueBoxX = 16.0f;
constexpr f32 kDialogueBoxY = 120.0f;
constexpr f32 kDialogueBoxW = 288.0f;
constexpr f32 kDialogueBoxH = 108.0f;
constexpr f32 kDialogueTextX = 28.0f;
constexpr f32 kDialogueTextY = 130.0f;
constexpr f32 kDialogueLineH = 12.0f;
constexpr f32 kDialogueLineStep = 16.0f;
constexpr f32 kDialogueChoiceIndent = 12.0f;
constexpr f32 kDialoguePageOffsetX = 248.0f;
constexpr Vec4 kTextColor{0.96f, 0.94f, 0.86f, 1.0f};
constexpr Vec4 kSelectedColor{1.0f, 0.9f, 0.45f, 1.0f};
constexpr Vec4 kChoiceColor{0.92f, 0.94f, 1.0f, 1.0f};
constexpr Vec4 kDisabledColor{0.55f, 0.57f, 0.62f, 1.0f};
constexpr Vec4 kWorldBgColor{0.12f, 0.24f, 0.36f, 1.0f};
constexpr Vec4 kGameOverBgColor{0.08f, 0.02f, 0.03f, 1.0f};

void DrawMultiline(sim::RenderFrameOutput& frame, f32 x, f32& y, f32 h, f32 step, StrView text, Vec4 color, u32 layer) {
    usize start = 0u;
    for (;;) {
        const usize nl = text.find('\n', start);
        const StrView line = nl == StrView::npos ? text.substr(start) : text.substr(start, nl - start);
        if (!line.empty()) Label(frame, x, y, h, line, color, layer);
        y += step;
        if (nl == StrView::npos) break;
        start = nl + 1u;
    }
}

constexpr std::array<const char*, kMenuPageCount> kMenuPageNames{
    "Status", "Items", "Equip", "Skills", "Genes", "Masters", "Party", "Config", "WorldMap", "Camp",
};
constexpr std::array<const char*, kCampActionCount> kCampActionNames{"Rest", "Save", "Config", "Field"};
constexpr std::array<const char*, kShopActionCount> kShopActionNames{"Buy Herb", "Sell Herb", "Exit"};
constexpr std::array<const char*, kGameOverOptionCount> kGameOverNames{"Continue", "Title"};

} // namespace

void MenusAndWorldController::RenderContinueLoad(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art,
                                                 f32 ratio, const RuntimeSessionState& session) const {
    const ViewportCanvas c = MakeViewportCanvas(ratio);
    DrawPanelBox(frame, art, ratio, c.X(kPanelX), c.Y(kPanelY), c.W(kPanelW), c.H(kPanelH));
    for (usize i = 0u; i < session.save_slots.size(); ++i) {
        const auto& s = session.save_slots[i];
        const Str line = s.occupied ? s.label : std::format("Slot {} - Empty", i + 1u);
        Label(frame, c.X(kTextX), c.Y(kTextStartY + static_cast<f32>(i) * kTextStepY), c.H(kTextHeight), line,
              i == m_save_slot_cursor ? kSelectedColor : kTextColor);
    }
    frame.location = "continue_load";
}

void DialogueController::Render(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio) const {
    const ViewportCanvas c = MakeViewportCanvas(ratio);
    const f32 x = c.X(kDialogueBoxX);
    const f32 y = c.Y(kDialogueBoxY);
    DrawPanelBox(frame, art, ratio, x, y, c.W(kDialogueBoxW), c.H(kDialogueBoxH));
    frame.location = "dialogue";
    if (!IsPresenting()) return;

    const DialogueFrame& current = m_session->Frame();
    const f32 left = c.X(kDialogueTextX);
    const f32 h = c.H(kDialogueLineH);
    const f32 step = c.H(kDialogueLineStep);
    f32 cursor_y = c.Y(kDialogueTextY);
    if (!current.speaker.empty()) {
        Label(frame, left, cursor_y, h, current.speaker, kSelectedColor, DialogueSession::kTextLayer);
        cursor_y += step;
    }
    const DialogueMenu::PageView page = CurrentPage();
    if (page.pages > 1u) {
        Label(frame, x + c.W(kDialoguePageOffsetX), c.Y(kDialogueTextY), h,
              std::format("{}/{}", page.page + 1u, page.pages), kSelectedColor, DialogueSession::kTextLayer);
    }
    DrawMultiline(frame, left, cursor_y, h, step, VisiblePageText(), kTextColor, DialogueSession::kTextLayer);

    if (DialogueMenu::CurrentMode(current) != DialogueMenu::Mode::Choices) return;
    const DialogueMenu::ChoiceView choices = CurrentChoices();
    if (!choices.open) return;
    const f32 choice_x = left + c.W(kDialogueChoiceIndent);
    for (usize i = 0u; i < choices.items.size(); ++i) {
        const DialogueChoiceView& item = choices.items[i];
        const bool selected = (choices.first + i) == choices.selected;
        Vec4 color = selected ? kSelectedColor : kChoiceColor;
        if (item.state != DialogueChoiceState::Available) color = kDisabledColor;
        const StrView text = item.text.empty() ? StrView{item.text_key} : StrView{item.text};
        Label(frame, choice_x, cursor_y, h, text, color, DialogueSession::kTextLayer);
        cursor_y += step;
    }
}

void MenusAndWorldController::RenderDialogue(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art,
                                             f32 ratio) const {
    if (m_dialogue_ctrl.IsPresenting()) {
        m_dialogue_ctrl.Render(frame, art, ratio);
        return;
    }
    const ViewportCanvas c = MakeViewportCanvas(ratio);
    DrawPanelBox(frame, art, ratio, c.X(kDialogueBoxX), c.Y(kDialogueBoxY), c.W(kDialogueBoxW), c.H(kDialogueBoxH));
    if (!m_dialogue.speaker.empty()) {
        Label(frame, c.X(kDialogueTextX), c.Y(kDialogueTextY), c.H(kTextHeight), m_dialogue.speaker, kSelectedColor);
    }
    Label(frame, c.X(kDialogueTextX), c.Y(kDialogueTextY + kTextStepY), c.H(kTextHeight), m_dialogue.text, kTextColor);
    frame.location = "dialogue";
}

void MenusAndWorldController::RenderFieldMenu(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art,
                                              f32 ratio, const RuntimeSessionState& session) const {
    const ViewportCanvas c = MakeViewportCanvas(ratio);
    DrawPanelBox(frame, art, ratio, c.X(kPanelX), c.Y(kPanelY), c.W(kPanelW), c.H(kPanelH));
    for (u32 i = 0u; i < kMenuPageCount; ++i) {
        const Vec4 color = i == static_cast<u32>(m_menu_page) ? kSelectedColor : kTextColor;
        Label(frame, c.X(kTextX), c.Y(kTextStartY + static_cast<f32>(i) * kTextStepY), c.H(kTextHeight),
              kMenuPageNames[i], color);
    }
    Label(frame, c.X(kTextX + kPanelW * 0.5f), c.Y(kTextStartY), c.H(kTextHeight),
          std::format("{}z", session.inventory.currency), kTextColor);
    frame.location = "field_menu";
}

void MenusAndWorldController::RenderWorldMap(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio,
                                             const GameContent& content) const {
    frame.clear_color = kWorldBgColor;
    const ViewportCanvas c = MakeViewportCanvas(ratio);
    DrawPanelBox(frame, art, ratio, c.X(kPanelX), c.Y(kPanelY), c.W(kPanelW), c.H(kPanelH));
    const Str label = !content.areas.empty() ? content.areas[m_world_map_cursor % content.areas.size()].area_id
                                             : Str(kDefaultStartAreaId);
    Label(frame, c.X(kTextX), c.Y(kTextStartY), c.H(kTextHeight), label, kSelectedColor);
    frame.location = "world_map";
}

void MenusAndWorldController::RenderCamp(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art,
                                         f32 ratio) const {
    const ViewportCanvas c = MakeViewportCanvas(ratio);
    DrawPanelBox(frame, art, ratio, c.X(kPanelX), c.Y(kPanelY), c.W(kPanelW), c.H(kPanelH));
    for (u32 i = 0u; i < kCampActionCount; ++i) {
        Label(frame, c.X(kTextX), c.Y(kTextStartY + static_cast<f32>(i) * kTextStepY), c.H(kTextHeight),
              kCampActionNames[i], i == static_cast<u32>(m_camp_action) ? kSelectedColor : kTextColor);
    }
    frame.location = "camp";
}

void MenusAndWorldController::RenderShop(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio,
                                         const RuntimeSessionState& session) const {
    const ViewportCanvas c = MakeViewportCanvas(ratio);
    DrawPanelBox(frame, art, ratio, c.X(kPanelX), c.Y(kPanelY), c.W(kPanelW), c.H(kPanelH));
    for (u32 i = 0u; i < kShopActionCount; ++i) {
        Label(frame, c.X(kTextX), c.Y(kTextStartY + static_cast<f32>(i) * kTextStepY), c.H(kTextHeight),
              kShopActionNames[i], i == static_cast<u32>(m_shop_action) ? kSelectedColor : kTextColor);
    }
    Label(frame, c.X(kTextX), c.Y(kTextStartY + kTextStepY * kShopZennyRowOffset), c.H(kTextHeight),
          std::format("Zenny: {}", session.inventory.currency), kTextColor);
    frame.location = "shop";
}

void MenusAndWorldController::RenderInn(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art,
                                        f32 ratio) const {
    const ViewportCanvas c = MakeViewportCanvas(ratio);
    DrawPanelBox(frame, art, ratio, c.X(kPanelX), c.Y(kPanelY), c.W(kPanelW), c.H(kPanelH));
    Str line = "Rested!";
    if (m_inn_phase == InnPhase::Prompt) {
        line = std::format("Stay at {} ({}z)?", m_inn.title, m_inn.base_cost);
    } else if (m_inn_phase == InnPhase::Resting) {
        line = "Resting...";
    }
    Label(frame, c.X(kTextX), c.Y(kTextStartY), c.H(kTextHeight), line, kTextColor);
    frame.location = "inn";
}

void MenusAndWorldController::RenderGameOver(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art,
                                             f32 ratio) const {
    frame.clear_color = kGameOverBgColor;
    const ViewportCanvas c = MakeViewportCanvas(ratio);
    DrawPanelBox(frame, art, ratio, c.X(kPanelX), c.Y(kPanelY), c.W(kPanelW), c.H(kPanelH));
    Label(frame, c.X(kTextX), c.Y(kTextStartY), c.H(kTextHeight), "Game Over", kSelectedColor);
    for (u32 i = 0u; i < kGameOverOptionCount; ++i) {
        Label(frame, c.X(kTextX), c.Y(kTextStartY + static_cast<f32>(i + 2u) * kTextStepY), c.H(kTextHeight),
              kGameOverNames[i], i == static_cast<u32>(m_gameover_option) ? kSelectedColor : kTextColor);
    }
    frame.location = "game_over";
}

} // namespace bof3
