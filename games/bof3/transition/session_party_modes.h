#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct SwitchCamera {
    int x, y, height;
};

struct PersonalContext {
    int follower;
    int cancel_input;
    int leader_busy;
    int request_active;
    int walk_locked;
    int x, y;
    int target_x, target_y;
    int target_wide;
};

void session_party_frame(void);
void session_leader_switch(unsigned step);
void session_menu_run(unsigned step);
void session_battle_gather(unsigned step);
void session_personal_action(const struct PersonalContext* context);
int session_follower_resume(int active);

void party_frame_gather(void);
unsigned party_frame_size(void);
int party_frame_locked(unsigned slot);
void party_frame_leader(void);
void party_frame_follower(unsigned slot);

unsigned switch_party_size(void);
unsigned switch_leader_facing(void);
int switch_leader_x(void);
int switch_leader_y(void);
int switch_leader_height(void);
int switch_leader_on_map(void);
unsigned switch_saved_flags(void);
void switch_select_member(unsigned slot);
void switch_select_leader(int reset_state);
unsigned switch_member_mode(unsigned slot);
unsigned switch_member_width(unsigned slot);
unsigned switch_member_facing(unsigned slot);
int switch_member_tint(unsigned slot);
int switch_read_height(int x, int y);
int switch_probe_spot(int x, int y, unsigned width, int height);
void switch_stage_xy(int x, int y);
void switch_stage_height(int height);
int switch_staged_x(void);
int switch_staged_y(void);
unsigned switch_save_and_clear_timer(void);
void switch_restore_timer(unsigned saved);
void switch_mark_switching(unsigned slot);
void switch_advance_step(void);
void switch_set_step(unsigned step);
unsigned switch_spin_leader(int delta);
unsigned switch_leader_timer(void);
void switch_set_member_tint(unsigned slot, int level);
void switch_finish_member(unsigned slot);
void switch_swap_members(unsigned first, unsigned second);
void switch_load_member(unsigned slot, unsigned saved_flags);
void switch_set_follower_facing(unsigned slot, unsigned facing);
void switch_set_member_xy(unsigned slot, int x, int y);
void switch_set_member_height(unsigned slot, int height);
void switch_select_script(unsigned facing);
struct SwitchCamera switch_camera(void);
void switch_apply_camera(unsigned speed, int target_x, int target_y, int height_delta);
void switch_set_leader_timer(unsigned ticks);
int switch_camera_moving(void);
void switch_finish(void);

void menu_request(void);
int menu_open(void);
void menu_close(void);

int battle_gather_is_random(void);
void battle_gather_roll_preemptive(void);
unsigned battle_gather_party_size(int waiting);
void battle_gather_prepare_follower(unsigned slot);
void battle_gather_clear_indicator(void);
void battle_gather_set_wait_step(void);
int battle_gather_indicator_pending(void);
int battle_gather_indicator_done(void);
int battle_gather_follower_ready(unsigned slot);
void battle_gather_start_battle(void);

void personal_clear_mode(void);
void personal_run_handler(void);
int personal_mode_cleared(void);
void personal_finish(int follower);

#ifdef __cplusplus
}
#endif
