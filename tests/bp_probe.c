// BP env = func to break on; STATE env; seq argv[1] (like moves_probe)
#include "libray64.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
RAY64_API void ray64_trace_bp(uint32_t fn);
static uint8_t* slurp(const char* p, size_t* n) { FILE* f = fopen(p, "rb"); fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET); uint8_t* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b; }
static void lg(const char* m) { if (!strstr(m, "osRecv")) puts(m); }
int main(int argc, char** argv) {
    size_t rn, sn; uint8_t* rom = slurp("recomp/roms/rayman2.us.z64", &rn); uint8_t* st = slurp(getenv("STATE") ? getenv("STATE") : "tests/learn10_pow.bin", &sn);
    ray64_register_debug_print_function(lg); ray64_global_init(rom, rn, st, sn, NULL);
    int id = ray64_rayman_create(0, 0, 0); Ray64Inputs in = {0}; Ray64State s; in.cam_look_z = -1; uint32_t last = 0;
    const char* q = argc > 1 ? argv[1] : "nnnnbnnnnn";
    if (getenv("BP")) ray64_trace_bp(strtoul(getenv("BP"), 0, 16));
    for (int i = 0; q[i]; i++) for (int t = 0; t < 10; t++) {
        memset(&in.button_a, 0, 7); in.stick_x = in.stick_y = 0; char c = q[i];
        if (c == 'b') in.button_b = t < 2; if (c == 'B') in.button_b = 1; if (c == 'f') in.stick_y = 1;
        ray64_rayman_tick(id, &in, &s, NULL);
        if (s.action != last) { printf("%d state %08x\n", i * 10 + t, s.action); last = s.action; }
    }
    return 0;
}
