// TELE="x y z" teleport target (library units) after 40 ticks; prints tris/pos/camera every 10 ticks.
#include "libray64.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "crash_handler.h"
static uint8_t* slurp(const char* p, size_t* n) { FILE* f = fopen(p, "rb"); fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET); uint8_t* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b; }
RAY64_API uint8_t* ray64_debug_rdram(void);
static float fy = 0;
static float ff(void* u, float x, float y, float z, float n[3], int* s) { n[0] = 0; n[1] = 1; n[2] = 0; *s = 0; return y >= fy - 1 ? fy : -10000; }
static float fc(void* u, float x, float y, float z) { return 10000; }
static int rw(void* u, float p[3], float r, float n[3]) { return 0; }
static float fw(void* u, float x, float z) { return -10000; }
static float rdf(uint8_t* r, uint32_t a) { uint32_t v = *(uint32_t*)(r + (a - 0x80000000u)); float f; memcpy(&f, &v, 4); return f; }
static uint32_t rdw(uint8_t* r, uint32_t a) { return *(uint32_t*)(r + (a - 0x80000000u)); }
int main(void) {
    install_crash_handler(); setvbuf(stdout, NULL, _IONBF, 0);
    size_t rn, sn; uint8_t* rom = slurp("recomp/roms/rayman2.us.z64", &rn); uint8_t* st = slurp(getenv("STATE") ? getenv("STATE") : "tests/learn10_pow.bin", &sn);
    static uint8_t atlas[1024 * 1024 * 4];
    ray64_global_init(rom, rn, st, sn, atlas);
    static const Ray64Collision col = { ff, fc, rw, fw }; 
    int id = ray64_rayman_create(0, 0, 0); Ray64Inputs in = {0}; Ray64State s;
    in.cam_look_z = -1;
    static float P[4096 * 9], N[4096 * 9], C[4096 * 9], U[4096 * 6], ST[4096 * 6]; static int16_t T[4096];
    Ray64GeometryBuffers g = { P, N, C, U, T, ST, NULL, 0 };
    float tx = 0, ty = 0, tz = 0; if (getenv("TELE")) sscanf(getenv("TELE"), "%f %f %f", &tx, &ty, &tz);
    int use_col = getenv("COL") != NULL;
    uint8_t* r = ray64_debug_rdram();
    for (int t = 0; t < 400; t++) {
        if (t == 40) { if (use_col) { fy = ty; ray64_set_collision(&col, NULL); } ray64_rayman_set_position(id, tx, ty, tz); }
        if (t > 200 && t < 260) in.stick_y = 1; else in.stick_y = 0;
        ray64_rayman_tick(id, &in, &s, &g);
        if (t % 10 == 0 || (getenv("ALL") && t >= 200 && t < 270)) { uint32_t cso = rdw(r, 0x800E5FF8u), cm = cso ? rdw(r, cso + 0x20) : 0;
            printf("%3d pos %.2f %.2f %.2f state %08x tris %u cam %.2f %.2f %.2f\n", t, s.position[0], s.position[1], s.position[2], s.action, g.num_triangles,
                cm ? rdf(r, cm + 4) : 0, cm ? rdf(r, cm + 0xC) : 0, cm ? -rdf(r, cm + 8) : 0); }
    }
    return 0;
}
