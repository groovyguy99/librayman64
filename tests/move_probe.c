#include <string.h>
#include "libray64.h"
#include <stdio.h>
#include <stdlib.h>
RAY64_API uint8_t* ray64_debug_rdram(void);
static uint8_t* slurp(const char* p, size_t* n) {
    FILE* f = fopen(p, "rb"); fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b;
}
static float rf(uint32_t a) { float f; uint8_t* r = ray64_debug_rdram(); f = *(float*)(r + (a - 0x80000000u)); return f; }
static uint32_t rw(uint32_t a) { return *(uint32_t*)(ray64_debug_rdram() + (a - 0x80000000u)); }
static void lg(const char* m) { (void)m; }
int main(int argc, char** argv) {
    size_t rn, sn; uint8_t* rom = slurp("recomp/roms/rayman2.us.z64", &rn); uint8_t* st = slurp("tests/learn10_a.bin", &sn);
    ray64_register_debug_print_function(lg);
    ray64_global_init(rom, rn, st, sn, NULL);
    int id = ray64_rayman_create(0, 0, 0);
    Ray64Inputs in = {0}; Ray64State s;
    for (int i = 0; i < 10; i++) ray64_rayman_tick(id, &in, &s, NULL);
    uint32_t cso = rw(0x800E5FF8), cm = rw(cso + 0x20);
    printf("cam pos %.2f %.2f %.2f type %u\n", rf(cm+4), rf(cm+8), rf(cm+12), rw(cm));
    for (int r = 0; r < 3; r++) printf("  %.3f %.3f %.3f\n", rf(cm+0x10+r*12), rf(cm+0x14+r*12), rf(cm+0x18+r*12));
    if (getenv("TP")) {
        uint32_t so = rw(0x800F6070), m = rw(so + 0x20); uint8_t* r = ray64_debug_rdram();
        printf("before tp %.2f %.2f %.2f\n", s.position[0], s.position[1], s.position[2]);
        (void)r; (void)m; ray64_rayman_set_position(id, s.position[0] + 3, s.position[1], s.position[2]);
        for (int i = 0; i < 5; i++) { ray64_rayman_tick(id, &in, &s, NULL); printf("after tp %.2f %.2f %.2f\n", s.position[0], s.position[1], s.position[2]); }
    }
    float sx = argc > 1 ? atof(argv[1]) : 0, sy = argc > 2 ? atof(argv[2]) : 1;
    float p0[3] = {s.position[0], s.position[1], s.position[2]};
    for (int i = 0; i < 40; i++) { in.stick_x = sx; in.stick_y = sy; if (getenv("LOOK")) { in.cam_look_x = atof(getenv("LOOK")); in.cam_look_z = atof(strchr(getenv("LOOK"), ',') + 1); } ray64_rayman_tick(id, &in, &s, NULL); }
    printf("stick %.0f,%.0f moved lib %.2f %.2f %.2f\n", sx, sy, s.position[0]-p0[0], s.position[1]-p0[1], s.position[2]-p0[2]);
    cso = rw(0x800E5FF8); cm = rw(cso + 0x20);
    printf("cam pos %.2f %.2f %.2f\n", rf(cm+4), rf(cm+8), rf(cm+12));
    for (int r = 0; r < 3; r++) printf("  %.3f %.3f %.3f\n", rf(cm+0x10+r*12), rf(cm+0x14+r*12), rf(cm+0x18+r*12));
    return 0;
}
