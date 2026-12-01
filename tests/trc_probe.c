// Function-call counts: 30 idle frames vs 30 frames after a B press (STATE env).
#include "libray64.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
RAY64_API void ray64_trace_under(uint32_t fn); RAY64_API void ray64_trace_reset(void); RAY64_API void ray64_trace_dump(const char* path);
static uint8_t* slurp(const char* p, size_t* n) { FILE* f = fopen(p, "rb"); fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET); uint8_t* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b; }
static void lg(const char* m) { if (getenv("V")) puts(m); }
int main(int argc, char** argv) {
    size_t rn, sn; uint8_t* rom = slurp("recomp/roms/rayman2.us.z64", &rn); uint8_t* st = slurp(getenv("STATE") ? getenv("STATE") : "tests/learn10_a.bin", &sn);
    ray64_register_debug_print_function(lg); ray64_global_init(rom, rn, st, sn, NULL);
    int id = ray64_rayman_create(0, 0, 0); if (getenv("UNDER")) ray64_trace_under(strtoul(getenv("UNDER"), 0, 16)); Ray64Inputs in = {0}; Ray64State s; in.cam_look_z = -1;
    for (int i = 0; i < 40; i++) ray64_rayman_tick(id, &in, &s, NULL);
    ray64_trace_reset(); for (int i = 0; i < 30; i++) ray64_rayman_tick(id, &in, &s, NULL); ray64_trace_dump("tests/trc_idle.txt");
    ray64_trace_reset(); for (int i = 0; i < 30; i++) { in.button_b = i < 3 && !getenv("NOSHOT"); ray64_rayman_tick(id, &in, &s, NULL); } ray64_trace_dump("tests/trc_shot.txt");
    return 0;
}
