#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { VITAL_HP, VITAL_AP, VITAL_WILL } VitalGauge;
typedef enum { VITAL_GAIN, VITAL_RESTORE, VITAL_SPEND } VitalAction;
typedef struct {
    unsigned value;
    int applied;
} VitalResult;
VitalResult session_vital_update(VitalGauge gauge, VitalAction action, unsigned current, unsigned maximum, int amount);
int session_vital_low_hp(VitalAction action, unsigned hp, unsigned maximum);
unsigned session_vital_clear(unsigned status, unsigned mask);

struct FieldTick {
    unsigned remaining, damage;
    int expired;
};

struct FloorEffect {
    unsigned hp, ap, status;
};

unsigned session_hazard(int protected_floor, unsigned count, int (*touching)(unsigned));
struct FloorEffect session_floor_damage(unsigned row, struct FloorEffect effect);
struct FieldTick session_field_tick(int poison, unsigned remaining, int start);
int session_field_regeneration(int armor, unsigned item, unsigned copies);

#ifdef __cplusplus
}
#endif
