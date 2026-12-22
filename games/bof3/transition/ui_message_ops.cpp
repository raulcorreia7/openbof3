#include <bof3/domain/ui/choice_motion.hpp>
#include <bof3/domain/ui/message_lifecycle.hpp>

namespace {

namespace ui = bof3::domain::ui;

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
    return static_cast<bof3::i8>(Port_HookValue(ui::kHookChoiceSelection, static_cast<bof3::i64>(selection),
                                                static_cast<unsigned>(step_id), static_cast<int>(last_row)));
}

bof3::u8* const* hooked_area_loads() {
    return static_cast<bof3::u8* const*>(
        Port_HookTableBase("area_loads", static_cast<const volatile void*>(g_AreaLoads)));
}

} // namespace

extern "C" {

void UI_MessageClosePanel(void) {
    ui::close_message_panel(g_UIMessageState, g_UIPanelTasks, &UI_PanelOpenTask);
}

void UI_MessageOpenChoice(void) {
    ui::open_message_choice(g_UIMessageState, g_UIPanelTasks, &UI_PanelOpenTask);
}

void UI_MessageEndAfterChoice(void) {
    ui::end_message_after_choice(g_UIMessageState, g_UIPanelTasks);
}

void UI_MessageNextChoice(void) {
    ui::step_choice_down(g_UIMessageState);
}

void UI_MessagePrevChoice(void) {
    ui::step_choice_up(g_UIMessageState);
}

void UI_MessageTickChoiceTimer(void) {
    ui::tick_choice_timer(g_UIMessageState);
}

void UI_MessageTickBoxEnd(void) {
    ui::tick_box_end(g_UIMessageState, g_UIPanelTasks);
}

void UI_MessageUpdateChoice(void) {
    ui::update_choice_motion(g_UIMessageState, &UI_MessageNextChoice, &UI_MessagePrevChoice);
}

bof3::i32 UI_MessageUpdateLayout(void) {
    return ui::update_message_layout(g_UIMessageState, g_UIPanelTasks, &UI_MessageDispatchState,
                                     &UI_MessageDispatchChoiceMode, &UI_MessageDrawScript);
}

void UI_MessageDispatchAnswerStep(void) {
    ui::dispatch_answer_step(g_UIMessageState, g_UIPanelTasks, g_GameArea, &hook_choice_selection, &hooked_area_loads,
                             &UI_MessageDispatchStep);
}

void UI_MessageUpdateStepCloseChoice(void) {
    ui::close_choice_after_step(g_UIMessageState, g_UIPanelTasks, g_GameArea, &hook_choice_selection,
                                &hooked_area_loads, &UI_MessageDispatchStep);
}

void UI_MessageWaitEndInput(void) {
    ui::wait_message_end_input(g_UIMessageState, g_UIPanelTasks, g_PadStates);
}

void UI_MessageConfirmWhenClosed(void) {
    ui::confirm_message_closed(g_UIMessageState, g_UIPanelTasks);
}

void UI_MessageUpdateEnd(void) {
    ui::update_message_end(g_UIMessageState, &UI_MessageWaitEndInput, &UI_MessageConfirmWhenClosed);
}

void UI_MessageReset(void) {
    ui::reset_message(g_UIMessageState, g_UIPanelTasks, &UI_PanelOpenTask);
}

} // extern "C"
