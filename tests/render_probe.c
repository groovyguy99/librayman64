// Render Rayman: tick N frames (walking if argv[2]), write tests/rayman.obj + tests/atlas.rgba, print bbox vs position.
#include "libray64.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
RAY64_API void ray64_debug_dump(const char* path);
static uint8_t* slurp(const char* p, size_t* n) {
    FILE* f = fopen(p, "rb"); if (!f) { printf("cannot open %s\n", p); exit(1); }
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b;
}
static float floor_cb(void* u, float x, float y, float z, float* n, int* s) { (void)u;(void)x;(void)z; n[0]=0;n[1]=1;n[2]=0; *s=0; return y > -1 ? 0.f : -10000.f; }
static float ceil_cb(void* u, float x, float y, float z) { (void)u;(void)x;(void)y;(void)z; return 10000.f; }
static int walls_cb(void* u, float* p, float r, float* n) { (void)u;(void)p;(void)r;(void)n; return 0; }
static float water_cb(void* u, float x, float z) { (void)u;(void)x;(void)z; return -10000.f; }
static void lg(const char* m) { printf("%s\n", m); }
__declspec(dllimport) extern int g_ray64_render_debug;
int main(int argc, char** argv) {
    size_t rn, sn;
    uint8_t* rom = slurp("recomp/roms/rayman2.us.z64", &rn);
    uint8_t* st = slurp(getenv("STATE") ? getenv("STATE") : "tests/learn10_a.bin", &sn);
    static uint8_t atlas[RAY64_TEXTURE_WIDTH * RAY64_TEXTURE_HEIGHT * 4];
    ray64_register_debug_print_function(lg); g_ray64_render_debug = getenv("RDBG") ? atoi(getenv("RDBG")) : 0;
    if (!ray64_global_init(rom, rn, st, sn, atlas)) return 1;
    // COL=1: flat floor at y 0 through host collision callbacks (as in the game)
    if (getenv("COL")) { Ray64Collision c = {0}; c.find_floor = floor_cb; c.find_ceiling = ceil_cb; c.resolve_walls = walls_cb; c.find_water = water_cb; ray64_set_collision(&c, 0); }
    // SURF=1: one flat 400x400 floor as host static surfaces (replaces the level's own collision, as in a host game)
    if (getenv("SURF")) { static Ray64Surface f[2] = {
        {0, 0, {{-20, -0.02f, -20}, {-20, -0.02f, 20}, {20, -0.02f, 20}}}, {0, 0, {{-20, -0.02f, -20}, {20, -0.02f, 20}, {20, -0.02f, -20}}} };
        ray64_static_surfaces_load(f, 2); }
    int id = ray64_rayman_create(0, 0, 0);
    static float pos[RAY64_MAX_TRIANGLES * 9], nrm[RAY64_MAX_TRIANGLES * 9], col[RAY64_MAX_TRIANGLES * 9], uv[RAY64_MAX_TRIANGLES * 6], tst[RAY64_MAX_TRIANGLES * 6];
    static int16_t ti[RAY64_MAX_TRIANGLES];
    Ray64GeometryBuffers g = {pos, nrm, col, uv, NULL, NULL, NULL, 0};
    g.tex_index = ti; g.tex_st = tst;
    Ray64Inputs in = {0}; Ray64State s;
    int frames = argc > 1 ? atoi(argv[1]) : 30;
    for (int i = 0; i < frames; i++) {
        in.stick_y = argc > 2 && !(getenv("STICKEND") && i >= atoi(getenv("STICKEND"))) ? (float)atof(argv[2]) : 0; in.button_b = getenv("SHOOT") && i == atoi(getenv("SHOOT"));
        // HELI=frame: press A there (jump) and keep holding it, so Rayman helicopters down
        if (getenv("APRESS")) { const char* q = getenv("APRESS"); in.button_a = 0;   // APRESS="a-b,c-d": A held on those frames
            while (*q) { int a = atoi(q), b = a; const char* d = strchr(q, '-'); const char* cm = strchr(q, ',');
                if (d && (!cm || d < cm)) b = atoi(d + 1); if (i >= a && i <= b) in.button_a = 1; if (!cm) break; q = cm + 1; } }
        else in.button_a = getenv("HELI") && i >= atoi(getenv("HELI")) && (i == atoi(getenv("HELI")) || i > atoi(getenv("HELI")) + 6);
        ray64_rayman_tick(id, &in, &s, &g);
        if (i % (getenv("EVERY") ? atoi(getenv("EVERY")) : 10) == 0 || i == frames - 1) {
            float mn[3] = {1e9, 1e9, 1e9}, mx[3] = {-1e9, -1e9, -1e9};
            for (int k = 0; k < g.num_triangles * 3; k++) for (int j = 0; j < 3; j++) {
                float v = pos[k * 3 + j]; if (v < mn[j]) mn[j] = v; if (v > mx[j]) mx[j] = v; }
            printf("act %08X ", (unsigned)s.action); printf("f%d tris %d pos %.2f %.2f %.2f bbox [%.2f %.2f %.2f]..[%.2f %.2f %.2f]\n", i, g.num_triangles,
                   s.position[0], s.position[1], s.position[2], mn[0], mn[1], mn[2], mx[0], mx[1], mx[2]);
        }
    }
    ray64_debug_dump("tests/render_dump.bin");
    FILE* f = fopen("tests/rayman.obj", "w");
    for (int k = 0; k < g.num_triangles * 3; k++) fprintf(f, "v %f %f %f %f %f %f\nvt %f %f\n", pos[k*3], pos[k*3+1], pos[k*3+2], col[k*3], col[k*3+1], col[k*3+2], uv[k*2], 1 - uv[k*2+1]);
    for (int t = 0; t < g.num_triangles; t++) fprintf(f, "f %d/%d %d/%d %d/%d\n", t*3+1, t*3+1, t*3+2, t*3+2, t*3+3, t*3+3);
    fclose(f);
    f = fopen("tests/rayman_st.txt", "w");   // per triangle: texture index, then s t for each corner (texels)
    for (int t = 0; t < g.num_triangles; t++) fprintf(f, "%d %f %f %f %f %f %f\n", ti[t], tst[t*6], tst[t*6+1], tst[t*6+2], tst[t*6+3], tst[t*6+4], tst[t*6+5]);
    for (int i = 0; i < ray64_texture_count(); i++) { Ray64TextureInfo in; ray64_texture_info(i, &in);
        fprintf(f, "tex %d %d %d %d %d %d %d\n", i, in.atlas_x, in.atlas_y, in.width, in.height, in.wrap_s, in.wrap_t); }
    fclose(f);
    f = fopen("tests/atlas.rgba", "wb"); fwrite(atlas, 1, sizeof atlas, f); fclose(f);
    printf("textures %d\n", ray64_texture_count());
    return 0;
}
