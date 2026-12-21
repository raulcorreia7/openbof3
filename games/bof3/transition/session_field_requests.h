#pragma once

#ifdef __cplusplus
extern "C" {
#endif

int session_field_requests_can_accept(unsigned flags, unsigned walk_flags, unsigned party_size, unsigned second_mode,
                                      unsigned third_mode);
int session_field_requests_leader_switch(unsigned party_size, unsigned flags, unsigned walk_flags, int pressed,
                                         int (*can_switch)(void));
int session_field_requests_menu(int pressed, unsigned flags);
int session_field_requests_camera_look(int view_held, unsigned flags);
int session_field_requests_scene_camera(int start_pressed, unsigned flags, unsigned request_flags);

#ifdef __cplusplus
}
#endif
