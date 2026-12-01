// Function-call counts under Rayman's draw: 6 standing frames vs 6 helicopter frames (STATE env).
#include "libray64.h"
#include <stdio.h>
#include <stdlib.h>
RAY64_API void ray64_trace_under(uint32_t fn); RAY64_API void ray64_trace_reset(void); RAY64_API void ray64_trace_dump(const char* path); RAY64_API void ray64_trace_bp(uint32_t fn);
static uint8_t* slurp(const char* p, size_t* n) { FILE* f = fopen(p, "rb"); fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET); uint8_t* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b; }
static void lg(const char* m) { if (getenv("V")) puts(m); }
int main(void) {
    size_t rn, sn; uint8_t* rom = slurp("recomp/roms/rayman2.us.z64", &rn); uint8_t* st = slurp(getenv("STATE") ? getenv("STATE") : "tests/learn10_pow.bin", &sn);
    static uint8_t atlas[RAY64_TEXTURE_WIDTH * RAY64_TEXTURE_HEIGHT * 4];
    ray64_register_debug_print_function(lg); ray64_global_init(rom, rn, st, sn, atlas);
    int id = ray64_rayman_create(0, 0, 0); ray64_trace_under(getenv("UNDER") ? strtoul(getenv("UNDER"), 0, 16) : 0x800A865C);
    Ray64Inputs in = {0}; Ray64State s;
    for (int i = 0; i < 71; i++) {
        in.stick_y = i < 30 ? 1.0f : 0; in.button_a = i == 50 || i > 56;
        if (i == 40 || i == 64) ray64_trace_reset();
        if (i == 68 && getenv("BP")) ray64_trace_bp(strtoul(getenv("BP"), 0, 16));
        ray64_rayman_tick(id, &in, &s, NULL);
        if (i == 45) ray64_trace_dump("tests/trc_stand.txt");
        if (i == 69) { ray64_trace_dump("tests/trc_heli.txt"); printf("act %08X\n", (unsigned)s.action); }
    }
    return 0;
}
