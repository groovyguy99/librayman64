// Hold one button (BTN=a/b/z/r/l) from frame 10 to 70 while walking forward (WALK=1): print pos, tris, action.
#include "libray64.h"
#include "crash_handler.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t* slurp(const char* p, size_t* n) { FILE* f = fopen(p, "rb"); if (!f) exit(1); fseek(f, 0, 2); *n = ftell(f); fseek(f, 0, 0); uint8_t* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b; }
static float floor_cb(void* u, float x, float y, float z, float* n, int* s) { (void)u;(void)x;(void)z; n[0]=0;n[1]=1;n[2]=0; *s=0; return y > -1 ? 0.f : -10000.f; }
static float ceil_cb(void* u, float x, float y, float z) { return 10000.f; }
static int walls_cb(void* u, float* p, float r, float* n) { return 0; }
static float water_cb(void* u, float x, float z) { return -10000.f; }
int main(void) {
    install_crash_handler();
    size_t rn, sn; uint8_t* rom = slurp("recomp/roms/rayman2.us.z64", &rn); uint8_t* st = slurp(getenv("STATE") ? getenv("STATE") : "tests/learn10_pow.bin", &sn);
    static uint8_t atlas[RAY64_TEXTURE_WIDTH * RAY64_TEXTURE_HEIGHT * 4];
    if (!ray64_global_init(rom, rn, st, sn, atlas)) return 1;
    if (!getenv("NOCOL")) { Ray64Collision c; memset(&c, 0, sizeof c); c.find_floor = floor_cb; c.find_ceiling = ceil_cb; c.resolve_walls = walls_cb; c.find_water = water_cb; ray64_set_collision(&c, 0); }
    int id = ray64_rayman_create(0, 0, 0);
    static float pos[RAY64_MAX_TRIANGLES * 9], nrm[RAY64_MAX_TRIANGLES * 9], col[RAY64_MAX_TRIANGLES * 9], uv[RAY64_MAX_TRIANGLES * 6];
    Ray64GeometryBuffers g = {pos, nrm, col, uv, NULL, NULL, NULL, 0};
    Ray64Inputs in = {0}; Ray64State s; const char* b = getenv("BTN") ? getenv("BTN") : "";
    for (int i = 0; i < 90; i++) {
        int h = i >= 10 && i < 70;
        in.button_a = h && strchr(b, 'a'); in.button_b = h && strchr(b, 'b'); in.button_z = h && strchr(b, 'z');
        in.button_r = h && strchr(b, 'r'); in.button_l = h && strchr(b, 'l');
        in.stick_y = getenv("WALK") ? 1.f : 0.f; in.cam_look_x = 0; in.cam_look_z = 1;
        ray64_rayman_tick(id, &in, &s, &g);
        if (i % 5 == 0) printf("f%d pos %.2f %.2f %.2f tris %d action %08X anim %d\n", i, s.position[0], s.position[1], s.position[2], g.num_triangles, (unsigned)s.action, (int)s.anim);
    }
    return 0;
}
