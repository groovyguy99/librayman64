// Callback collision test: flat floor at the start height, a wall 3 units +X. Walk +X: Rayman must stop at the wall.
#include "libray64.h"
#include <stdio.h>
#include <stdlib.h>
static uint8_t* slurp(const char* p, size_t* n) {
    FILE* f = fopen(p, "rb"); fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b;
}
static float floor_y, wall_x;
static float ff(void* u, float x, float y, float z, float n[3], int* s) { n[0]=0;n[1]=1;n[2]=0;*s=0; return y >= floor_y ? floor_y : -10000; }
static float fc(void* u, float x, float y, float z) { return 20000; }
static int rw(void* u, float p[3], float r, float n[3]) { if (p[0] + r > wall_x) { p[0] = wall_x - r; n[0]=-1;n[1]=0;n[2]=0; return 1; } return 0; }
static float fw(void* u, float x, float z) { return -10000; }
RAY64_API void ray64_trace_bp(uint32_t fn);
static void lg(const char* m) { if (getenv("V")) puts(m); }
int main(void) {
    size_t rn, sn; uint8_t* rom = slurp("recomp/roms/rayman2.us.z64", &rn); uint8_t* st = slurp("tests/learn10_a.bin", &sn);
    ray64_register_debug_print_function(lg);
    ray64_global_init(rom, rn, st, sn, NULL);
    int id = ray64_rayman_create(0, 0, 0);
    Ray64Inputs in = {0}; Ray64State s;
    ray64_rayman_tick(id, &in, &s, NULL);
    // move him well away from the level's own geometry so only the host floor holds him
    floor_y = 500; ray64_rayman_set_position(id, 1000, floor_y + 0.5f, 1000); wall_x = 1003;
    Ray64Collision c = { ff, fc, rw, fw }; ray64_set_collision(&c, NULL);
    if (getenv("BP")) ray64_trace_bp(strtoul(getenv("BP"), 0, 16));
    int N = getenv("N") ? atoi(getenv("N")) : 300;
    for (int i = 0; i < N; i++) {
        in.stick_x = 0; in.stick_y = 0; in.cam_look_x = 0; in.cam_look_z = -1;
        if (i > 60) in.stick_x = 1;                  // right = +X
        in.button_a = (i == 200);
        if (N > 300 && i > 300) { int ph = (i / 45) % 8; in.stick_x = (ph & 1) ? 1 : -0.5f; in.stick_y = (ph & 2) ? 1 : -1; in.button_a = (i % 70) < 12; in.button_b = (i % 50) == 7; }
        ray64_rayman_tick(id, &in, &s, NULL);
        if ((N > 300 ? i % 200 == 0 : i % 20 == 0) || (i > 200 && i < 240 && i % 5 == 0)) printf("f%d pos %.2f %.2f %.2f\n", i, s.position[0], s.position[1], s.position[2]);
    }
    return 0;
}
