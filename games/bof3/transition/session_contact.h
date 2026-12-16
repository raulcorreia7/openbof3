#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum { CONTACT_OTHER, CONTACT_GARR, CONTACT_REI, CONTACT_TEEPO, CONTACT_PECO, CONTACT_PAJAMAS, CONTACT_WHELP };
enum { PUSH_NONE, PUSH_HOLD, PUSH_START };
enum { TALK_IGNORE, TALK_ROUTE, TALK_SILENT, TALK_DIRECT, TALK_ALTERNATE };

int session_personal(unsigned role, int pressed, int on_map);
int session_kick(unsigned role, int straight, int running);
unsigned session_push(unsigned role, int straight, unsigned elapsed);
unsigned session_talk(int scripted, int silent, int on_map, int alternate);
int session_interact(int cooling, int pressed, unsigned facing, int (*actor)(unsigned, int), int (*event)(void),
                     int (*inspect)(unsigned));

#ifdef __cplusplus
}
#endif
