#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "libray64.h"
static unsigned char* slurp(const char* p, size_t* n) { FILE* f = fopen(p, "rb"); fseek(f, 0, 2); *n = ftell(f); fseek(f, 0, 0); unsigned char* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b; }
RAY64_API void ray64_trace_watch(uint32_t addr);
RAY64_API void ray64_trace_bp(uint32_t fn);
int main(void) {
    int watch = getenv("WATCH") != 0;
    size_t rn, sn; unsigned char* rom = slurp("recomp/roms/rayman2.us.z64", &rn); unsigned char* st = slurp(getenv("STATE") ? getenv("STATE") : "tests/learn10_pow.bin", &sn);
    static unsigned char atlas[1024 * 1024 * 4];
    ray64_global_init(rom, rn, st, sn, atlas); int id = ray64_rayman_create(0, 0, 0);
    if (getenv("BP")) ray64_trace_bp(strtoul(getenv("BP"), 0, 16));
    if (watch) ray64_trace_watch(strtoul(getenv("WATCH"), 0, 16));
    Ray64Inputs in = {0}; Ray64State s; static Ray64GeometryBuffers g; static float p[4096*9], n[4096*9], c[4096*9], uv[4096*6], ts[4096*6]; static int16_t ti[4096]; static float al[4096*3];
    g.position = p; g.normal = n; g.color = c; g.uv = uv; g.tex_index = ti; g.tex_st = ts; g.alpha = al;
    for (int i = 0; i < 10; i++) ray64_rayman_tick(id, &in, &s, &g);
    int cnt[64] = {0}; for (int i = 0; i < g.num_triangles; i++) if (ti[i] >= 0 && ti[i] < 64) cnt[ti[i]]++;
    for (int t = 0; t < ray64_texture_count(); t++) { Ray64TextureInfo inf; ray64_texture_info(t, &inf); printf("tex %d %dx%d at %d,%d tris %d\n", t, inf.width, inf.height, inf.atlas_x, inf.atlas_y, cnt[t]); }
    return 0;
}
