#include <bof3/ui_message_flow.hpp>

#include <array>
#include <cstddef>

namespace {

template <std::size_t N>
std::array<bof3::message_flow::CallbackFn, N> copy_handlers(const bof3::message_flow::CallbackFn (&src)[N]) noexcept {
    std::array<bof3::message_flow::CallbackFn, N> out{};
    for (std::size_t i = 0u; i < N; ++i) {
        out[i] = src[i];
    }
    return out;
}

} // namespace

extern "C" {

void UI_MessageStartRequest(void);
void UI_MessageTickBoxEnd(void);
void UI_MessageConfirmWhenClosed(void);

extern bof3::u8 g_UIMessageState[];
extern bof3::u8 g_UIPanelTasks[];
extern bof3::message_flow::CallbackFn
    g_UIMessageChoiceModeHandlers[bof3::message_flow::kChoiceModeHandlerCount];
extern bof3::message_flow::CallbackFn g_UIMessageStepHandlers[bof3::message_flow::kStepHandlerCount];
extern bof3::message_flow::CallbackFn
    g_UIMessageChoiceStateStepHandlers[bof3::message_flow::kChoiceStateStepHandlerCount];
extern bof3::message_flow::CallbackFn
    g_UIMessageScrollStateStepHandlers[bof3::message_flow::kScrollStateStepHandlerCount];

void UI_MessageDispatchChoiceMode(void) {
    bof3::message_flow::dispatch_choice_mode(copy_handlers(g_UIMessageChoiceModeHandlers), g_UIMessageState);
}

void UI_MessageDispatchStep(void) {
    bof3::message_flow::dispatch_step(copy_handlers(g_UIMessageStepHandlers), g_UIMessageState);
}

void UI_MessageRunChoice(void) {
    bof3::message_flow::run_choice(copy_handlers(g_UIMessageChoiceStateStepHandlers), g_UIMessageState);
}

void UI_MessageUpdateScrollChoice(void) {
    bof3::message_flow::run_scroll_choice(copy_handlers(g_UIMessageScrollStateStepHandlers), g_UIMessageState);
}

void UI_MessageUpdateBoxEnd(void) {
    bof3::message_flow::run_box_end(&UI_MessageTickBoxEnd, &UI_MessageConfirmWhenClosed, g_UIMessageState);
}

void UI_MessageWaitChoiceOpen(void) {
    bof3::message_flow::wait_choice_open(g_UIPanelTasks, g_UIMessageState);
}

void UI_MessageWaitChoiceReady(void) {
    bof3::message_flow::wait_choice_ready(g_UIPanelTasks, g_UIMessageState);
}

void UI_MessageWaitChoiceClosed(void) {
    bof3::message_flow::wait_choice_closed(g_UIPanelTasks, g_UIMessageState);
}

void UI_MessageRestartRequest(void) {
    bof3::message_flow::restart_request(g_UIPanelTasks, g_UIMessageState, &UI_MessageStartRequest);
}

void UI_MessageToggleChoiceWindow(void) {
    bof3::message_flow::toggle_choice_window(g_UIPanelTasks, g_UIMessageState);
}

} // extern "C"
