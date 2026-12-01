#include "libray64.h"
#include <stdio.h>
#include <stdlib.h>
RAY64_API uint8_t* ray64_debug_rdram(void);
static uint8_t* slurp(const char* p, size_t* n) { FILE* f = fopen(p, "rb"); fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET); uint8_t* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b; }
static uint32_t rw(uint32_t a) { return *(uint32_t*)(ray64_debug_rdram() + (a - 0x80000000u)); }
static float rf(uint32_t a) { return *(float*)(ray64_debug_rdram() + (a - 0x80000000u)); }
static void lg(const char* m) { (void)m; }
int main(void) {
    size_t rn, sn; uint8_t* rom = slurp("recomp/roms/rayman2.us.z64", &rn); uint8_t* st = slurp("tests/learn10_a.bin", &sn);
    ray64_register_debug_print_function(lg); ray64_global_init(rom, rn, st, sn, NULL);
    int id = ray64_rayman_create(0, 0, 0); Ray64Inputs in = {0}; Ray64State s;
    float dirs[4][2] = {{1,0},{0,1},{-1,0},{0,-1}};
    in.cam_look_x = 0; in.cam_look_z = -1;
    for (int d = 0; d < 4; d++) {
        for (int i = 0; i < 40; i++) { in.stick_x = dirs[d][0]; in.stick_y = dirs[d][1]; ray64_rayman_tick(id, &in, &s, NULL); }
        uint32_t so = rw(0x800F6070), m = rw(so + 0x20), p3d = rw(rw(so + 4));
        printf("stick %g,%g pos %.2f %.2f %.2f\n", dirs[d][0], dirs[d][1], s.position[0], s.position[1], s.position[2]);
        for (int r = 0; r < 3; r++) printf("  %.2f %.2f %.2f\n", rf(m+0x10+r*12), rf(m+0x14+r*12), rf(m+0x18+r*12));
        printf("  3d: "); for (int k = 0; k < 16; k++) printf("%08x ", rw(p3d + k*4)); printf("\n");
    }
    return 0;
}
