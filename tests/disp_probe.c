// Trace the display callback: which functions run under func_80027B98, with BP=hex arming a breakpoint.
#include "libray64.h"
#include <stdio.h>
#include <stdlib.h>
RAY64_API void ray64_trace_under(uint32_t fn);
RAY64_API void ray64_trace_bp(uint32_t fn);
RAY64_API void ray64_debug_dump(const char* path);
static uint8_t* slurp(const char* p, size_t* n) {
    FILE* f = fopen(p, "rb"); if (!f) { printf("cannot open %s\n", p); exit(1); }
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b;
}
static void lg(const char* m) { printf("%s\n", m); }
int main(int argc, char** argv) {
    size_t rn, sn;
    uint8_t* rom = slurp("recomp/roms/rayman2.us.z64", &rn);
    uint8_t* st = slurp("tests/learn10_a.bin", &sn);
    ray64_register_debug_print_function(lg);
    if (!ray64_global_init(rom, rn, st, sn, NULL)) return 1;
    int id = ray64_rayman_create(0, 0, 0);
    Ray64Inputs in = {0}; Ray64State s;
    for (int i = 0; i < 20; i++) ray64_rayman_tick(id, &in, &s, NULL);
    ray64_trace_under(strtoul(argc > 1 ? argv[1] : "80027B98", 0, 16));
    if (getenv("BP")) ray64_trace_bp(strtoul(getenv("BP"), 0, 16));
    ray64_trace_reset();
    for (int i = 0; i < 10; i++) ray64_rayman_tick(id, &in, &s, NULL);
    ray64_trace_dump("tests/trace_disp.txt");
    ray64_debug_dump("tests/disp_dump.bin");
    return 0;
}
