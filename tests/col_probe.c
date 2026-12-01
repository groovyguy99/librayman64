// Host collision probe: give Rayman a big flat floor 2 units under him (+ a wall ahead) and check he
// lands on it and stops at the wall.
#include "libray64.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t* slurp(const char* p, size_t* n) {
    FILE* f = fopen(p, "rb"); if (!f) { printf("cannot open %s\n", p); exit(1); }
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b;
}
static void lg(const char* m) { puts(m); }
int main(int argc, char** argv) {
    size_t rn, sn;
    uint8_t* rom = slurp("recomp/roms/rayman2.us.z64", &rn);
    uint8_t* st = slurp("tests/learn10_a.bin", &sn);
    ray64_register_debug_print_function(lg);
    if (!ray64_global_init(rom, rn, st, sn, NULL)) return 1;
    int id = ray64_rayman_create(0, 0, 0);
    Ray64Inputs in = {0}; Ray64State s;
    ray64_rayman_tick(id, &in, &s, NULL);
    float x = s.position[0], y = s.position[1], z = s.position[2];
    float fy = y - (argc > 1 ? atof(argv[1]) : 2.0f), W = 200;
    Ray64Surface sf[4] = {0};
    // floor (CCW seen from above in Y-up = normal +Y)
    float f0[3][3] = {{x - W, fy, z - W}, {x - W, fy, z + W}, {x + W, fy, z + W}};
    float f1[3][3] = {{x - W, fy, z - W}, {x + W, fy, z + W}, {x + W, fy, z - W}};
    memcpy(sf[0].vertices, f0, sizeof f0); memcpy(sf[1].vertices, f1, sizeof f1);
    int n = 2;
    if (argc > 2) {  // wall along X at z0 = z + d facing -Z
        float d = atof(argv[2]), wz = z + d;
        float w0[3][3] = {{x - W, fy, wz}, {x + W, fy, wz}, {x + W, fy + 20, wz}};
        float w1[3][3] = {{x - W, fy, wz}, {x + W, fy + 20, wz}, {x - W, fy + 20, wz}};
        if (d > 0) { float t[3]; memcpy(t, w0[1], 12); memcpy(w0[1], w0[2], 12); memcpy(w0[2], t, 12); memcpy(t, w1[1], 12); memcpy(w1[1], w1[2], 12); memcpy(w1[2], t, 12); }
        memcpy(sf[2].vertices, w0, sizeof w0); memcpy(sf[3].vertices, w1, sizeof w1); n = 4;
    }
    ray64_static_surfaces_load(sf, n);
    for (int i = 0; i < 160; i++) {
        in.stick_x = 0; in.stick_y = (i >= 60) ? (argc > 3 ? atof(argv[3]) : 0) : 0;
        in.button_a = i >= 120 && i < 130;
        if (getenv("BP") && i == 70) ray64_trace_bp((uint32_t)strtoul(getenv("BP"), 0, 16));
        ray64_rayman_tick(id, &in, &s, NULL);
        if (i % 10 == 0) printf("%3d pos %.2f %.2f %.2f (floor %.2f)\n", i, s.position[0], s.position[1], s.position[2], fy);
    }
    return 0;
}
