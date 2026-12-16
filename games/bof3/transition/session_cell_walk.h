#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct CellNeighbor {
    int x, y;
};
struct CellHeight {
    int rise, active;
};
struct CellFall {
    unsigned facing;
    int height, speed;
};

int cell_open(unsigned facing);
struct CellNeighbor cell_neighbor(unsigned facing);
struct CellHeight cell_height(int x, int y, unsigned facing);
int cell_floor(int x, int y);

unsigned session_cell_facing(unsigned facing, int height);
int session_cell_ledge(unsigned facing, int x, int y, int wide);
struct CellFall session_cell_spin(unsigned facing, int height, int speed);
int session_cell_exit(int floor, int height);

#ifdef __cplusplus
}
#endif
