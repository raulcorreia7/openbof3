#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum { MAP_NONE, MAP_ENTER, MAP_SPOT, MAP_BANNER, MAP_CAMP, MAP_GUIDE };
enum { CAMP_BLOCKED, CAMP_REGION, CAMP_DESERT, CAMP_DESERT_EVENT };
unsigned session_map_action(int enabled, int enter, int banner, int camp, int guide, int cell, int crossing);
unsigned session_map_banner(unsigned current);
unsigned session_camp_route(int locked, int unavailable_form, int desert, int event);

#ifdef __cplusplus
}
#endif
