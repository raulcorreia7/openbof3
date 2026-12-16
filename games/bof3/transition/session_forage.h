#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum
#ifdef __cplusplus
    : unsigned char
#endif
{
    FORAGE_WIND_UP,
    FORAGE_PROBE,
    FORAGE_FINISH,
    FORAGE_SELECT,
    FORAGE_WAIT
};

unsigned session_forage_action(unsigned step, unsigned remaining, unsigned result);
unsigned session_forage_coins(unsigned roll);
unsigned session_forage_quantity(void);

typedef void (*ForageSpawn)(unsigned char type, int x, int y);
void session_forage_probe(int x, int y, unsigned multiplier, ForageSpawn spawn);
int party_forage_cell(short x, short y, unsigned scale, ForageSpawn spawn);
void party_forage(unsigned step, unsigned scale, ForageSpawn spawn);

#ifdef __cplusplus
}
#endif
