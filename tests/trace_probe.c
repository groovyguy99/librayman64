// Trace which game functions run inside Rayman's own update: idle / walking / jumping phases.
#include "libray64.h"
#include <stdio.h>
#include <stdlib.h>
static uint8_t* slurp(const char* p, size_t* n) {
    FILE* f = fopen(p, "rb"); if (!f) { printf("cannot open %s\n", p); exit(1); }
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b;
}
static void lg(const char* m) { if (m[0]=='b' && m[1]=='p') puts(m); }
int main(int argc, char** argv) {
    size_t rn, sn;
    uint8_t* rom = slurp("recomp/roms/rayman2.us.z64", &rn);
    uint8_t* st = slurp(argc > 1 ? argv[1] : "tests/learn10_a.bin", &sn);
    ray64_register_debug_print_function(lg);
    if (!ray64_global_init(rom, rn, st, sn, NULL)) return 1;
    int id = ray64_rayman_create(0, 0, 0);
    Ray64Inputs in = {0}; Ray64State s;
    ray64_trace_only_main(argc > 2 ? atoi(argv[2]) : 1);
    if (argc > 4) ray64_trace_bp((uint32_t)strtoul(argv[4], 0, 16));
    if (argc > 3) ray64_trace_under((uint32_t)strtoul(argv[3], 0, 16));
    const char* names[] = {"tests/trace_idle.txt", "tests/trace_walk.txt", "tests/trace_jump.txt"};
    for (int ph = 0; ph < 3; ph++) {
        ray64_trace_reset();
        for (int i = 0; i < 30; i++) {
            in.stick_y = ph == 1 ? 1.0f : 0.0f; in.button_a = ph == 2 && i < 15;
            ray64_rayman_tick(id, &in, &s, NULL);
        }
        ray64_trace_dump(names[ph]);
    }
    if (getenv("DUMPOUT")) { extern void ray64_debug_dump(const char*); ray64_debug_dump(getenv("DUMPOUT")); }
    printf("pos %.2f %.2f %.2f\n", s.position[0], s.position[1], s.position[2]);
    return 0;
}
