#include <bof3/field_controls.hpp>
#include <bof3/field_requests.hpp>

#include "session_field.h"
#include "session_field_requests.h"

namespace {

struct SwitchProvider {
    int (*can_switch)(void);
};

bool query_leader_switch(void* context) noexcept {
    const auto* provider = static_cast<const SwitchProvider*>(context);
    return provider->can_switch && provider->can_switch() != 0;
}

} // namespace

int session_field_requests_can_accept(unsigned flags, unsigned walk_flags, unsigned party_size, unsigned second_mode,
                                      unsigned third_mode) {
    const auto& requests = session_field_controls().requests;
    return requests.can_accept({flags, walk_flags, party_size, second_mode, third_mode}) ? 1 : 0;
}

int session_field_requests_leader_switch(unsigned party_size, unsigned flags, unsigned walk_flags, int pressed,
                                         int (*can_switch)(void)) {
    const auto& requests = session_field_controls().requests;
    SwitchProvider provider{can_switch};
    const bool allowed =
        requests.leader_switch({party_size, flags, walk_flags, pressed != 0, &provider, &query_leader_switch});
    return allowed ? 1 : 0;
}

int session_field_requests_menu(int pressed, unsigned flags) {
    const auto& requests = session_field_controls().requests;
    return requests.menu_request({pressed != 0, flags}) ? 1 : 0;
}

int session_field_requests_camera_look(int view_held, unsigned flags) {
    const auto& requests = session_field_controls().requests;
    return requests.camera_look({view_held != 0, flags}) ? 1 : 0;
}

int session_field_requests_scene_camera(int start_pressed, unsigned flags, unsigned request_flags) {
    const auto& requests = session_field_controls().requests;
    return requests.scene_camera({start_pressed != 0, flags, request_flags}) ? 1 : 0;
}
