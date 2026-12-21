#include <bof3/field_controls.hpp>
#include <bof3/field_requests.hpp>
#include <bof3/types.hpp>

#include "session_field.h"
#include "session_field_requests.h"

namespace {

struct SwitchProvider {
    bof3::i32 (*can_switch)(void);
};

bool query_leader_switch(void* context) noexcept {
    const auto* provider = static_cast<const SwitchProvider*>(context);
    return provider->can_switch && provider->can_switch() != 0;
}

} // namespace

bof3::i32 session_field_requests_can_accept(bof3::u32 flags, bof3::u32 walk_flags, bof3::u32 party_size,
                                            bof3::u32 second_mode, bof3::u32 third_mode) {
    const auto& requests = session_field_controls().requests;
    return requests.can_accept({flags, walk_flags, party_size, second_mode, third_mode}) ? 1 : 0;
}

bof3::i32 session_field_requests_leader_switch(bof3::u32 party_size, bof3::u32 flags, bof3::u32 walk_flags,
                                               bof3::i32 pressed, bof3::i32 (*can_switch)(void)) {
    const auto& requests = session_field_controls().requests;
    SwitchProvider provider{can_switch};
    const bool allowed =
        requests.leader_switch({party_size, flags, walk_flags, pressed != 0, &provider, &query_leader_switch});
    return allowed ? 1 : 0;
}

bof3::i32 session_field_requests_menu(bof3::i32 pressed, bof3::u32 flags) {
    const auto& requests = session_field_controls().requests;
    return requests.menu_request({pressed != 0, flags}) ? 1 : 0;
}

bof3::i32 session_field_requests_camera_look(bof3::i32 view_held, bof3::u32 flags) {
    const auto& requests = session_field_controls().requests;
    return requests.camera_look({view_held != 0, flags}) ? 1 : 0;
}

bof3::i32 session_field_requests_scene_camera(bof3::i32 start_pressed, bof3::u32 flags, bof3::u32 request_flags) {
    const auto& requests = session_field_controls().requests;
    return requests.scene_camera({start_pressed != 0, flags, request_flags}) ? 1 : 0;
}
