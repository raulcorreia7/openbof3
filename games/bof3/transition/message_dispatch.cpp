#include <bof3/message_dispatch.hpp>

#include <array>

extern "C" {

struct SessionSceneFrame {
    bof3::i8 scenario_id;
};

SessionSceneFrame* session_scene_frame(void);
bof3::u8* UI_MessageGetText(bof3::u32 resource_id);
void UI_MessageReset(void);

extern bof3::u8 g_UIMessageState[];
extern bof3::u8 g_UIPanelTasks[];
extern bof3::message::CallbackFn g_UIMessageStateStepHandlers[bof3::message::kMessageStepHandlerCount];
extern bof3::message::CallbackFn* const g_ScenarioRunHandlers[];

void UI_MessageRequest(bof3::i32 request_id) {
    bof3::message::request_message(g_UIMessageState, request_id, &UI_MessageGetText, &UI_MessageReset);
}

void UI_MessageResumeScript(void) {
    bof3::message::resume_script(g_UIPanelTasks, g_UIMessageState);
}

void UI_MessageDispatchState(void) {
    std::array<bof3::message::CallbackFn, bof3::message::kMessageStepHandlerCount> handlers{};
    for (std::size_t i = 0u; i < handlers.size(); ++i) {
        handlers[i] = g_UIMessageStateStepHandlers[i];
    }
    bof3::message::dispatch_state(handlers, g_UIMessageState);
}

void Scene_RunScenario(bof3::i32 handler_index) {
    bof3::message::run_scenario(g_ScenarioRunHandlers, session_scene_frame()->scenario_id, handler_index);
}

} // extern "C"
