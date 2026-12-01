// List the dynamic world's children each few frames around a B press: does the fist object appear?
#include "libray64.h"
#include <stdio.h>
#include <stdlib.h>
RAY64_API uint8_t* ray64_debug_rdram(void);
static uint8_t* slurp(const char* p, size_t* n) { FILE* f = fopen(p, "rb"); fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET); uint8_t* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b; }
static uint32_t rw(uint32_t a) { return *(uint32_t*)(ray64_debug_rdram() + (a - 0x80000000u)); }
static float rf(uint32_t a) { return *(float*)(ray64_debug_rdram() + (a - 0x80000000u)); }
static void lg(const char* m) { (void)m; }
static void list(int f) {
    uint32_t w = rw(0x800F5C40), c = rw(w + 8); int n = 0;
    printf("f%d:", f);
    while (c && n < 200) { uint32_t pe = rw(c + 4), sg = pe ? rw(pe + 4) : 0, m = rw(c + 0x20);
        if (sg && (rw(sg) & 0xFFFF) != 0x13 ) printf(" %08X(%x/%x %.1f,%.1f,%.1f fl%x)", c, rw(sg) & 0xFFFF, rw(sg + 4) & 0xFFFF, rf(m+4), rf(m+8), rf(m+0xC), rw(c+0x30));
        c = rw(c + 0x14); n++; }
    printf(" [%d]\n", n);
}
int main(void) {
    size_t rn, sn; uint8_t* rom = slurp("recomp/roms/rayman2.us.z64", &rn); uint8_t* st = slurp(getenv("STATE") ? getenv("STATE") : "tests/learn10_pow.bin", &sn);
    ray64_register_debug_print_function(lg); ray64_global_init(rom, rn, st, sn, NULL);
    int id = ray64_rayman_create(0, 0, 0); Ray64Inputs in = {0}; Ray64State s; in.cam_look_z = -1;
    for (int i = 0; i < 60; i++) { in.button_b = (i >= 20 && i < 23); ray64_rayman_tick(id, &in, &s, NULL); if (i % 4 == 0 || (i > 19 && i < 30)) list(i); }
    return 0;
}
