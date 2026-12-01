// Record an animation clip of Rayman for preview cards: clip_dump <out.clip> <warm ticks> <record ticks> <stick_y>
// Each frame is Rayman's triangles relative to his position, turned so he faces +Z. Format (little endian):
//   "CLIP" u32 ntex, ntex x {u16 w,h, u8 wrap_s,wrap_t, w*h RGBA}, u32 nframes,
//   nframes x {u32 ntris, ntris x {i16 tex, 3 x {f32 pos[3], col[3], st[2]}}}
#include "libray64.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
static uint8_t* slurp(const char* p, size_t* n) {
    FILE* f = fopen(p, "rb"); if (!f) { printf("cannot open %s\n", p); exit(1); }
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t* b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b;
}
static void lg(const char* m) { (void)m; }
int main(int argc, char** argv) {
    if (argc < 5) { printf("usage: clip_dump out warm record stick_y\n"); return 1; }
    size_t rn, sn;
    uint8_t* rom = slurp("recomp/roms/rayman2.us.z64", &rn);
    uint8_t* st = slurp(getenv("STATE") ? getenv("STATE") : "tests/learn10_pow.bin", &sn);
    static uint8_t atlas[RAY64_TEXTURE_WIDTH * RAY64_TEXTURE_HEIGHT * 4];
    ray64_register_debug_print_function(lg);
    if (!ray64_global_init(rom, rn, st, sn, atlas)) return 1;
    int id = ray64_rayman_create(0, 0, 0);
    static float pos[RAY64_MAX_TRIANGLES * 9], nrm[RAY64_MAX_TRIANGLES * 9], col[RAY64_MAX_TRIANGLES * 9], uv[RAY64_MAX_TRIANGLES * 6], tst[RAY64_MAX_TRIANGLES * 6];
    static int16_t ti[RAY64_MAX_TRIANGLES];
    Ray64GeometryBuffers g = {pos, nrm, col, uv, NULL, NULL, NULL, 0};
    g.tex_index = ti; g.tex_st = tst;
    Ray64Inputs in = {0}; Ray64State s;
    int warm = atoi(argv[2]), rec = atoi(argv[3]); float sy = (float)atof(argv[4]);
    FILE* f = fopen(argv[1], "wb");
    uint32_t nt = 0, nf = (uint32_t)rec;
    for (int i = 0; i < warm; i++) { in.stick_y = sy; in.cam_look_z = -1; ray64_rayman_tick(id, &in, &s, &g); }
    fwrite("CLIP", 1, 4, f);
    nt = (uint32_t)ray64_texture_count(); fwrite(&nt, 4, 1, f);
    for (uint32_t t = 0; t < nt; t++) {
        Ray64TextureInfo ti_; ray64_texture_info((int)t, &ti_);
        uint16_t w = (uint16_t)ti_.width, h = (uint16_t)ti_.height; uint8_t ws = (uint8_t)ti_.wrap_s, wt = (uint8_t)ti_.wrap_t;
        fwrite(&w, 2, 1, f); fwrite(&h, 2, 1, f); fwrite(&ws, 1, 1, f); fwrite(&wt, 1, 1, f);
        for (int y = 0; y < h; y++) fwrite(atlas + ((size_t)(ti_.atlas_y + y) * RAY64_TEXTURE_WIDTH + ti_.atlas_x) * 4, 4, w, f);
    }
    fwrite(&nf, 4, 1, f);
    for (int i = 0; i < rec; i++) {
        in.stick_y = sy; in.cam_look_z = -1;
        ray64_rayman_tick(id, &in, &s, &g);
        const float a = s.face_angle, ca = cosf(a), sa = sinf(a);
        uint32_t n = (uint32_t)g.num_triangles; fwrite(&n, 4, 1, f);
        for (uint32_t t = 0; t < n; t++) {
            int16_t tx = ti[t]; fwrite(&tx, 2, 1, f);
            for (int k = 0; k < 3; k++) {
                const float* p = pos + (t * 3 + k) * 3;
                float x = p[0] - s.position[0], y = p[1] - s.position[1], z = p[2] - s.position[2];
                // rotate by -face_angle about Y so his forward (sin a, cos a) becomes +Z
                float o[8] = {x * ca - z * sa, y, x * sa + z * ca, col[(t * 3 + k) * 3], col[(t * 3 + k) * 3 + 1], col[(t * 3 + k) * 3 + 2],
                              tst[(t * 3 + k) * 2], tst[(t * 3 + k) * 2 + 1]};
                fwrite(o, 4, 8, f);
            }
        }
    }
    fclose(f);
    printf("wrote %d frames, %u textures, last %d tris, pos %.2f %.2f %.2f\n", rec, nt, g.num_triangles, s.position[0], s.position[1], s.position[2]);
    return 0;
}
