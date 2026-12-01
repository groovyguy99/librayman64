// MOVES=<seq> one letter per 10 ticks: n none, f forward, a jump(tap), A hold jump, b shoot tap, B hold shoot, z strafe, r look, l
#include "libray64.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t* slurp(const char* p, size_t* n) { FILE* f = fopen(p, "rb"); fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET); uint8_t* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b; }
RAY64_API uint8_t* ray64_debug_rdram(void);
static void lg(const char* m) { if (getenv("V")) puts(m); }
int main(int argc, char** argv) {
    size_t rn, sn; uint8_t* rom = slurp("recomp/roms/rayman2.us.z64", &rn); uint8_t* st = slurp(getenv("STATE") ? getenv("STATE") : "tests/learn10_a.bin", &sn);
    ray64_register_debug_print_function(lg); ray64_global_init(rom, rn, st, sn, NULL);
    int id = ray64_rayman_create(0, 0, 0); Ray64Inputs in = {0}; Ray64State s; int lasta = 0;
    const char* q = argc > 1 ? argv[1] : "nnfffannnAAAAAAAnnbnnnBBBBBBnnzzzz";
    in.cam_look_z = -1;
    if (getenv("BITS")) { uint8_t* r = ray64_debug_rdram(); uint32_t lo = 0xC70B0, hi = 0xC70B0 + 0xC0;
        if (strchr(getenv("BITS"), '-')) { lo = strtoul(getenv("BITS"), 0, 16); hi = strtoul(strchr(getenv("BITS"), '-') + 1, 0, 16); }
        for (uint32_t a = lo; a < hi; a++) r[a ^ 3] = 0xFF; }
    if (getenv("CAPS")) { uint8_t* r = ray64_debug_rdram(); uint32_t so = *(uint32_t*)(r + 0xF6070), pe = *(uint32_t*)(r + (so + 4 - 0x80000000u)), sg = *(uint32_t*)(r + (pe + 4 - 0x80000000u));
        *(uint32_t*)(r + (sg + 0x18 - 0x80000000u)) = (uint32_t)strtoul(getenv("CAPS"), 0, 16); }
    static int16_t pcm[8192];
    for (int i = 0; q[i]; i++) for (int t = 0; t < 10; t++) {
        char c = q[i]; memset(&in.button_a, 0, 7); in.stick_x = in.stick_y = 0;
        if (c == 'f') in.stick_y = 1;
        if (c == 'a') in.button_a = t < 2; if (c == 'A') in.button_a = 1;
        if (c == 'b') in.button_b = t < 2; if (c == 'B') in.button_b = 1;
        if (c == 'z') in.button_z = 1; if (c == 'r') in.button_r = 1; if (c == 'l') in.button_l = 1;
        if (c == 'F') { in.stick_y = 1; in.button_a = 1; }
        ray64_rayman_tick(id, &in, &s, NULL); ray64_audio_tick(0, 735, pcm);
        if (s.action != lasta || t == 0) { printf("%3d %c state %08x prev %08x pos %.2f %.2f %.2f hp %d/%d\n", i*10+t, c, s.action, s.anim, s.position[0], s.position[1], s.position[2], s.health, s.max_health); lasta = s.action; }
    }
    return 0;
}
