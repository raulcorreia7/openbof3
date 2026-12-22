#include <bof3/ui_message_ops.hpp>

#include <cstdint>

namespace {

extern "C" {
bof3::i64 Port_HookValue(int id, bof3::i64 value, ...);
void* Port_HookTableBase(const char* name, const volatile void* default_base);

void UI_PanelOpenTask(bof3::u32 panel_index, bof3::u32 mode);
void UI_MessageDispatchState(void);
void UI_MessageDispatchChoiceMode(void);
void UI_MessageDispatchStep(void);
void UI_MessageDrawScript(void);

extern bof3::u8 g_UIMessageState[];
extern bof3::u8 g_UIPanelTasks[];
extern bof3::u8 g_PadStates[];
extern bof3::u8 g_GameArea[];
extern bof3::u8* g_AreaLoads[];
} // extern "C"

bof3::i8 hook_choice_selection(bof3::i8 selection, bof3::u8 step_id, bof3::i8 last_row) {
    return static_cast<bof3::i8>(Port_HookValue(bof3::ui_message_ops::kHookChoiceSelection,
                                                static_cast<bof3::i64>(selection), static_cast<unsigned>(step_id),
                                                static_cast<int>(last_row)));
}

bof3::u8* const* hooked_area_loads() {
    return static_cast<bof3::u8* const*>(Port_HookTableBase("area_loads", g_AreaLoads));
}

} // namespace

extern "C" {

void UI_MessageClosePanel(void) {
    bof3::ui_message_ops::close_panel(g_UIMessageState, g_UIPanelTasks, &UI_PanelOpenTask);
}

void UI_MessageOpenChoice(void) {
    bof3::ui_message_ops::open_choice(g_UIMessageState, g_UIPanelTasks, &UI_PanelOpenTask);
}

void UI_MessageEndAfterChoice(void) {
    bof3::ui_message_ops::end_after_choice(g_UIMessageState, g_UIPanelTasks);
}

void UI_MessageNextChoice(void) {
    bof3::ui_message_ops::next_choice(g_UIMessageState);
}

void UI_MessagePrevChoice(void) {
    bof3::ui_message_ops::prev_choice(g_UIMessageState);
}

void UI_MessageTickChoiceTimer(void) {
    bof3::ui_message_ops::tick_choice_timer(g_UIMessageState);
}

void UI_MessageTickBoxEnd(void) {
    bof3::ui_message_ops::tick_box_end(g_UIMessageState, g_UIPanelTasks);
}

void UI_MessageUpdateChoice(void) {
    bof3::ui_message_ops::update_choice(g_UIMessageState, &UI_MessageNextChoice, &UI_MessagePrevChoice);
}

bof3::i32 UI_MessageUpdateLayout(void) {
    return bof3::ui_message_ops::update_layout(g_UIMessageState, g_UIPanelTasks, &UI_MessageDispatchState,
                                               &UI_MessageDispatchChoiceMode, &UI_MessageDrawScript);
}

void UI_MessageDispatchAnswerStep(void) {
    bof3::ui_message_ops::dispatch_answer_step(g_UIMessageState, g_UIPanelTasks, g_GameArea, &hook_choice_selection,
                                               &hooked_area_loads, &UI_MessageDispatchStep);
}

void UI_MessageUpdateStepCloseChoice(void) {
    bof3::ui_message_ops::update_step_close_choice(g_UIMessageState, g_UIPanelTasks, g_GameArea, &hook_choice_selection,
                                                   &hooked_area_loads, &UI_MessageDispatchStep);
}

void UI_MessageWaitEndInput(void) {
    bof3::ui_message_ops::wait_end_input(g_UIMessageState, g_UIPanelTasks, g_PadStates);
}

void UI_MessageConfirmWhenClosed(void) {
    bof3::ui_message_ops::confirm_when_closed(g_UIMessageState, g_UIPanelTasks);
}

void UI_MessageUpdateEnd(void) {
    bof3::ui_message_ops::update_end(g_UIMessageState, &UI_MessageWaitEndInput, &UI_MessageConfirmWhenClosed);
}

void UI_MessageReset(void) {
    bof3::ui_message_ops::reset_message(g_UIMessageState, g_UIPanelTasks, &UI_PanelOpenTask);
}

} // extern "C"
