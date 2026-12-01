#include "libray64.h"
#include <stdio.h>
#include <stdlib.h>
static uint8_t* slurp(const char* p, size_t* n) { FILE* f = fopen(p, "rb"); fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET); uint8_t* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b; }
int main(void) {
    size_t rn, sn; uint8_t* rom = slurp("recomp/roms/rayman2.us.z64", &rn); uint8_t* st = slurp("tests/learn10_pow.bin", &sn);
    ray64_global_init(rom, rn, st, sn, NULL); int id = ray64_rayman_create(0, 0, 0);
    Ray64Inputs in = {0}; Ray64State s; in.cam_look_z = -1; int fails = 0, seen = 0;
    for (int i = 0; i < 80; i++) {
        in.button_b = i >= 20 && i < 22; ray64_rayman_tick(id, &in, &s, NULL);
        Ray64Attack a[8]; int n = ray64_get_attacks(id, a, 8);
        if (n) { seen++; if (i % 4 == 0) printf("%d fist %.2f %.2f %.2f (rayman %.2f %.2f %.2f)\n", i, a[0].position[0], a[0].position[1], a[0].position[2], s.position[0], s.position[1], s.position[2]); }
    }
    ray64_rayman_set_health(id, 10); ray64_rayman_tick(id, &in, &s, NULL);
    printf("frames with fist %d; hp after set %d/%d\n", seen, s.health, s.max_health);
    return !(seen > 5 && s.health == 10);
}
