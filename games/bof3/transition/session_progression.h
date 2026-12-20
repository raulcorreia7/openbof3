#pragma once

#ifdef __cplusplus
extern "C" {
#endif

int session_progression_add_capped_stat(unsigned short* value, int delta, unsigned provider_cap);
int session_progression_add_stat(unsigned short* value, int change, unsigned provider_cap);
unsigned short session_progression_gain_hp(unsigned short current, int gain, unsigned provider_cap);
unsigned short session_progression_gain_ap(unsigned short current, int gain, unsigned provider_cap);
unsigned short session_progression_gain_stat(unsigned short current, int gain, unsigned provider_cap);
unsigned short session_progression_scale_stat(int stat, int percent, unsigned provider_cap);
unsigned short session_progression_clamp_stat(unsigned value, unsigned provider_cap);

#ifdef __cplusplus
}
#endif
