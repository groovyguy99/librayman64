// BP=<hex fn>: walk from f20, jump at f40/f100; print breakpoint hits with frame numbers.
#include "libray64.h"
#include <stdio.h>
#include <stdlib.h>
RAY64_API void ray64_trace_bp(uint32_t fn);
RAY64_API void ray64_trace_reset(void);
RAY64_API void ray64_trace_watch(uint32_t addr);
RAY64_API void ray64_trace_dump(const char* path);
static uint8_t* slurp(const char* p, size_t* n) {
    FILE* f = fopen(p, "rb"); if (!f) { printf("cannot open %s\n", p); exit(1); }
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b;
}
static int frame;
static void lg(const char* m) { printf("f%d %s\n", frame, m); }
int main(int argc, char** argv) {
    size_t rn, sn;
    uint8_t* rom = slurp("recomp/roms/rayman2.us.z64", &rn);
    uint8_t* st = slurp(getenv("STATE") ? getenv("STATE") : "tests/learn10_a.bin", &sn);
    ray64_register_debug_print_function(lg);
    if (!ray64_global_init(rom, rn, st, sn, NULL)) return 1;
    int id = ray64_rayman_create(0, 0, 0);
    if (getenv("WATCH")) ray64_trace_watch(strtoul(getenv("WATCH"), 0, 16));
    if (getenv("BP")) ray64_trace_bp(strtoul(getenv("BP"), 0, 16));
    Ray64Inputs in = {0}; Ray64State s; static int16_t pcm[8192];
    int n = argc > 1 ? atoi(argv[1]) : 160;
    ray64_trace_reset();
    for (frame = 0; frame < n; frame++) {
        in.stick_y = (frame > 20 && !getenv("IDLE")) ? 1.0f : 0.0f;
        in.button_a = (frame == 40 || frame == 100) && !getenv("IDLE");
        ray64_rayman_tick(id, &in, &s, NULL);
        ray64_audio_tick(0, 735, pcm);
    }
    if (getenv("DUMP")) ray64_trace_dump(getenv("DUMP"));
    return 0;
}
