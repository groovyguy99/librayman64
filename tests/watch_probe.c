// Find which functions write Rayman's position: watch matrix words during walk + jump.
#include "libray64.h"
#include <stdio.h>
#include <stdlib.h>
static uint8_t* slurp(const char* p, size_t* n) {
    FILE* f = fopen(p, "rb"); if (!f) { printf("cannot open %s\n", p); exit(1); }
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b;
}
static void lg(const char* m) { puts(m); }
uint32_t ray64_debug_r32(uint32_t a);
int main(int argc, char** argv) {
    size_t rn, sn;
    uint8_t* rom = slurp("recomp/roms/rayman2.us.z64", &rn);
    uint8_t* st = slurp("tests/learn10_a.bin", &sn);
    ray64_register_debug_print_function(lg);
    if (!ray64_global_init(rom, rn, st, sn, NULL)) return 1;
    int id = ray64_rayman_create(0, 0, 0);
    Ray64Inputs in = {0}; Ray64State s;
    uint32_t addr = (uint32_t)strtoul(argv[1], 0, 16);
    int phase = atoi(argv[2]);
    for (int i = 0; i < 40; i++) {
        in.stick_y = phase == 1 ? 1.0f : 0; in.button_a = phase == 2 && i >= 20 && i < 30;
        if (i == 19) ray64_trace_watch(addr);
        ray64_rayman_tick(id, &in, &s, NULL);
    }
    return 0;
}
