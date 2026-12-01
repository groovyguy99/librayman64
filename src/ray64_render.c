// librayman64 renderer. Rayman 2 draws each character with func_800A865C(ctx, superobject, sector, mask)
// into the frame's F3DEX display list (write pointer at 0x800C8C2C). librayman64 wraps that call, keeps the
// range of the list written for the main actor, and interprets it on the CPU into world-space triangles,
// like libsm64 hands out Mario's geometry. The game multiplies its camera into every modelview on the CPU
// (list units are 32 per world unit), so the camera's view (object at 0x800CF2E0: translation +0x10,
// rotation rows +0x1C) is taken back out. Textures go through an emulated 4 KB TMEM into one RGBA atlas.
#include "ray64_internal.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>


// ---- texture atlas ---------------------------------------------------------------------------------------
typedef struct { uint32_t hash; uint16_t x, y, w, h; uint8_t cms, cmt; } AtlasEntry;
static uint8_t* g_atlas;          // RAY64_TEXTURE_WIDTH * HEIGHT * 4
static uint8_t* g_atlas_out;      // host copy (may be NULL)
static AtlasEntry g_entries[256];
static int g_entry_count;
static int g_shelf_x, g_shelf_y, g_shelf_h;
static int g_atlas_gen;
#define WHITE_X 0
#define WHITE_Y 0

static void atlas_reset(void) {
    memset(g_atlas, 0, RAY64_TEXTURE_WIDTH * RAY64_TEXTURE_HEIGHT * 4);
    for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) memset(g_atlas + (y * RAY64_TEXTURE_WIDTH + x) * 4, 0xFF, 4);
    g_entry_count = 0;
    g_shelf_x = 6; g_shelf_y = 0; g_shelf_h = 4;
}

static const AtlasEntry* atlas_add(uint32_t hash, int w, int h, const uint8_t* rgba) {
    for (int i = 0; i < g_entry_count; i++)
        if (g_entries[i].hash == hash && g_entries[i].w == w && g_entries[i].h == h) return &g_entries[i];
    if (g_entry_count >= 256) return NULL;
    int pw = w + 2, ph = h + 2;  // 1px clamp border
    if (g_shelf_x + pw > RAY64_TEXTURE_WIDTH) { g_shelf_x = 0; g_shelf_y += g_shelf_h; g_shelf_h = 0; }
    if (g_shelf_y + ph > RAY64_TEXTURE_HEIGHT) return NULL;
    AtlasEntry* e = &g_entries[g_entry_count++];
    e->hash = hash; e->w = (uint16_t)w; e->h = (uint16_t)h;
    e->x = (uint16_t)(g_shelf_x + 1); e->y = (uint16_t)(g_shelf_y + 1);
    for (int y = -1; y <= h; y++) for (int x = -1; x <= w; x++) {
        int sx = x < 0 ? 0 : x >= w ? w - 1 : x, sy = y < 0 ? 0 : y >= h ? h - 1 : y;
        memcpy(g_atlas + ((e->y + y) * RAY64_TEXTURE_WIDTH + e->x + x) * 4, rgba + (sy * w + sx) * 4, 4);
    }
    g_shelf_x += pw; if (ph > g_shelf_h) g_shelf_h = ph;
    g_atlas_gen++;
    if (g_atlas_out) memcpy(g_atlas_out, g_atlas, RAY64_TEXTURE_WIDTH * RAY64_TEXTURE_HEIGHT * 4);
    return e;
}

// ---- RDP state ---------------------------------------------------------------------------------------------
typedef struct { uint8_t fmt, siz, pal, cms, cmt, masks, maskt, shifts, shiftt; uint16_t line, tmem, uls, ult, lrs, lrt; } Tile;
static uint8_t g_tmem[4096];
static Tile g_tiles[8];
static uint32_t g_timg_addr; static uint8_t g_timg_siz; static uint16_t g_timg_w;
static uint32_t g_segments[16];

static uint32_t seg_addr(uint32_t a) {
    if (a >= 0x80000000u && a < 0x80800000u) return a;
    uint32_t s = (a >> 24) & 0x0F;
    return 0x80000000u | ((g_segments[s] + (a & 0x00FFFFFF)) & 0x007FFFFF);
}
static uint8_t rb(uint32_t a) { return ray64_r8(a); }

static void load_block(int tile, uint32_t lrs, uint32_t dxt) {
    Tile* t = &g_tiles[tile];
    uint32_t bytes = ((lrs + 1) << g_timg_siz) >> 1;
    if (g_timg_siz == 3) bytes = (lrs + 1) * 4;
    uint32_t dst = t->tmem * 8;
    for (uint32_t i = 0; i < bytes && dst + i < 4096; i++) {
        uint32_t word = i / 8, line = dxt ? (word * dxt) >> 11 : 0;
        uint32_t d = dst + i;
        if (line & 1) d ^= 4;  // odd lines are stored 32-bit swapped
        if (d < 4096) g_tmem[d] = rb(g_timg_addr + i);
    }
}
static void load_tile(int tile, uint32_t uls, uint32_t ult, uint32_t lrs, uint32_t lrt) {
    Tile* t = &g_tiles[tile];
    uint32_t x0 = uls >> 2, y0 = ult >> 2, x1 = lrs >> 2, y1 = lrt >> 2;
    uint32_t src_stride = (g_timg_w << g_timg_siz) >> 1, row_bytes = ((x1 - x0 + 1) << g_timg_siz) >> 1;
    for (uint32_t y = y0; y <= y1; y++)
        for (uint32_t i = 0; i < row_bytes; i++) {
            uint32_t d = t->tmem * 8 + (y - y0) * t->line * 8 + i;
            if ((y - y0) & 1) d ^= 4;
            if (d < 4096) g_tmem[d] = rb(g_timg_addr + y * src_stride + ((x0 << g_timg_siz) >> 1) + i);
        }
}
static void load_tlut(int tile, uint32_t count) {
    Tile* t = &g_tiles[tile];
    for (uint32_t i = 0; i < (count + 1) * 2; i++) {
        uint32_t d = t->tmem * 8 + i;
        if (d < 4096) g_tmem[d] = rb(g_timg_addr + i);
    }
}

static uint32_t c5to8(uint32_t v) { return (v << 3) | (v >> 2); }
static void rgba16(uint16_t c, uint8_t* o) { o[0] = c5to8(c >> 11); o[1] = c5to8((c >> 6) & 31); o[2] = c5to8((c >> 1) & 31); o[3] = (c & 1) ? 255 : 0; }

// Decode the texture a tile describes out of TMEM. Returns hash.
static uint32_t decode_tile(const Tile* t, int w, int h, uint8_t* out) {
    uint32_t hash = 2166136261u;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        uint32_t rowb = t->tmem * 8 + y * t->line * 8;
        uint8_t* o = out + (y * w + x) * 4;
        uint32_t sw = (y & 1) ? 4 : 0;
        uint8_t px[4] = { 255, 255, 255, 255 };
        switch (t->siz) {
        case 0: { // 4-bit
            uint8_t b = g_tmem[((rowb + x / 2) ^ sw) & 4095];
            uint8_t v = (x & 1) ? (b & 15) : (b >> 4);
            if (t->fmt == 2) { // CI4
                uint32_t p = 0x800 + t->pal * 32 + v * 2;
                rgba16((uint16_t)((g_tmem[p & 4095] << 8) | g_tmem[(p + 1) & 4095]), px);
            } else if (t->fmt == 3) { uint8_t i = (v >> 1) * 255 / 7; px[0] = px[1] = px[2] = i; px[3] = (v & 1) ? 255 : 0; }
            else { uint8_t i = v * 17; px[0] = px[1] = px[2] = px[3] = i; }
            break; }
        case 1: { // 8-bit
            uint8_t v = g_tmem[((rowb + x) ^ sw) & 4095];
            if (t->fmt == 2) {
                uint32_t p = 0x800 + v * 2;
                rgba16((uint16_t)((g_tmem[p & 4095] << 8) | g_tmem[(p + 1) & 4095]), px);
            } else if (t->fmt == 3) { px[0] = px[1] = px[2] = (v >> 4) * 17; px[3] = (v & 15) * 17; }
            else { px[0] = px[1] = px[2] = px[3] = v; }
            break; }
        case 2: { // 16-bit
            uint32_t a = (rowb + x * 2) ^ sw;
            uint16_t v = (uint16_t)((g_tmem[a & 4095] << 8) | g_tmem[(a + 1) & 4095]);
            if (t->fmt == 3) { px[0] = px[1] = px[2] = v >> 8; px[3] = v & 255; }
            else rgba16(v, px);
            break; }
        default: { // 32-bit RGBA: RG in low TMEM half, BA in high half
            uint32_t a = (t->tmem * 8 + y * t->line * 8 / 2 + x * 2) ^ sw;
            px[0] = g_tmem[a & 2047]; px[1] = g_tmem[(a + 1) & 2047];
            px[2] = g_tmem[(a & 2047) + 2048]; px[3] = g_tmem[((a + 1) & 2047) + 2048];
            break; }
        }
        memcpy(o, px, 4);
        for (int k = 0; k < 4; k++) hash = (hash ^ px[k]) * 16777619u;
    }
    return hash;
}

// ---- RSP state ---------------------------------------------------------------------------------------------
typedef struct { float pos[3], nrm[3], col[4], s, t; } Vtx;
// Screen-space TEXRECT sprites (fist shot glow etc.) become billboards at g_spr_p (list eye space).
static int g_spr_on, g_spr_done; static float g_spr_p[3];
static uint32_t g_rect_hi, g_rect_lo, g_rect_st;
#define SPR_FOCAL 208.0f   // 320x240 list, ~60 degree vertical fov
static float g_mtx_stack[10][16];
static int g_mtx_sp;
static float g_mv[16];
// Vertex matrix. Rayman 2 loads each part's model*view with G_MTX (lighting) and then forces the
// combined matrix (gSPForceMatrix: G_MOVEMEM 0x9E/0x98/0x9A/0x9C) whose rotation also carries the
// part's vertex scale k: F = [k*R | T] * P. With P a plain perspective (column 3 = (0,0,-1,0)),
// F[i][3] = -k*R[i][2], so k comes back out and the eye-space vertex matrix is [k*R | T].
static float g_vm[16]; static uint32_t g_force_addr;
static Vtx g_vtx[64];
static uint32_t g_geom_mode;
static float g_tex_scale_s, g_tex_scale_t; static int g_tex_tile, g_tex_on;
static float g_prim[4], g_env[4];
static uint32_t g_dl_limit;
static int g_comb_prim, g_comb_tex = 1;
static const AtlasEntry* g_cur_tex; static int g_cur_tex_valid;
static int g_cur_w, g_cur_h; static float g_cur_uls, g_cur_ult;

static void mtx_read(uint32_t a, float* m) {
    for (int i = 0; i < 16; i++) {
        int16_t ip = (int16_t)ray64_r16(a + i * 2);
        uint16_t fp = ray64_r16(a + 32 + i * 2);
        m[i] = (float)ip + (float)fp / 65536.0f;
    }
}
static void mtx_mul(const float* a, const float* b, float* o) { // o = a * b (row vectors)
    float r[16];
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) {
        float s = 0; for (int k = 0; k < 4; k++) s += a[i * 4 + k] * b[k * 4 + j];
        r[i * 4 + j] = s;
    }
    memcpy(o, r, sizeof r);
}

static int env_ray64_caplog(void) { static int v = -1; if (v < 0) v = getenv("RAY64_CAPLOG") != 0; return v; }
static int env_ray64_dllog(void) { static int v = -1; if (v < 0) v = getenv("RAY64_DLLOG") != 0; return v; }
static int env_ray64_drawcnt(void) { static int v = -1; if (v < 0) v = getenv("RAY64_DRAWCNT") != 0; return v; }
static int env_ray64_drawlog(void) { static int v = -1; if (v < 0) v = getenv("RAY64_DRAWLOG") != 0; return v; }
static int env_ray64_gmlog(void) { static int v = -1; if (v < 0) v = getenv("RAY64_GMLOG") != 0; return v; }
static int texlog_on(void) { static int v = -1; if (v < 0) v = getenv("RAY64_TEXLOG") != 0; return v; }
static Ray64GeometryBuffers* g_out;
static int g_cur_cms, g_cur_cmt;

static int g_lum_alpha;  // set while converting see-through parts
static void update_texture(void) {
    g_cur_tex_valid = 0;
    if (!g_tex_on) return;
    Tile* t = &g_tiles[g_tex_tile];
    int w = ((t->lrs - t->uls) >> 2) + 1, h = ((t->lrt - t->ult) >> 2) + 1;
    // The RDP clamps at the tile size, then wraps at the mask. When the tile is larger than the mask
    // (Rayman 2 sets 32-texel masks on 64+ texel tiles) the clamp never bites and the texture repeats.
    int cms = t->cms, cmt = t->cmt;
    if (t->masks && (1 << t->masks) < w) { w = 1 << t->masks; cms &= ~2; }
    if (t->maskt && (1 << t->maskt) < h) { h = 1 << t->maskt; cmt &= ~2; }
    if (w <= 0 || h <= 0 || w > 256 || h > 256) return;
    static uint8_t buf[256 * 256 * 4];
    uint32_t hash = decode_tile(t, w, h, buf);
    hash ^= (uint32_t)(w * 131 + h);
    // see-through parts (the helicopter hair disc) are blended additively in the game: black adds nothing.
    // Hosts draw Rayman with an alpha test, so give such textures an alpha that follows their brightness.
    if (g_lum_alpha) {
        for (int i = 0; i < w * h; i++) { uint8_t* q = buf + i * 4; uint8_t m = q[0] > q[1] ? q[0] : q[1]; if (q[2] > m) m = q[2]; q[3] = m; }
        hash ^= 0x5A17A1F0u;
    }
    g_cur_tex = atlas_add(hash, w, h, buf);
    if (!g_cur_tex) return;
    ((AtlasEntry*)g_cur_tex)->cms = (uint8_t)cms; ((AtlasEntry*)g_cur_tex)->cmt = (uint8_t)cmt;
    g_cur_cms = cms; g_cur_cmt = cmt;
    g_cur_w = w; g_cur_h = h;
    g_cur_uls = t->uls / 4.0f; g_cur_ult = t->ult / 4.0f;
    g_cur_tex_valid = 1;
    if (texlog_on()) ray64_log("tile lrs %d lrt %d tex %d %dx%d fmt %d siz %d cms %d cmt %d masks %d maskt %d shifts %d shiftt %d uls %d ult %d scale %.3f %.3f",
        t->lrs, t->lrt, (int)(g_cur_tex - g_entries), w, h, t->fmt, t->siz, cms, cmt, t->masks, t->maskt, t->shifts, t->shiftt, t->uls, t->ult, g_tex_scale_s, g_tex_scale_t);
}

static int g_only_in;
static void emit_tri(int a, int b, int c) {
    if (!g_out || g_out->num_triangles >= RAY64_GEO_MAX_TRIANGLES) return;
    { static int o = -1; if (o < 0) o = getenv("RAY64_ONLYDL") != 0; if (o && !g_only_in) return; }
    const int saved_valid = g_cur_tex_valid;
    if (!g_comb_tex) g_cur_tex_valid = 0;
    int idx[3] = { a, b, c };
    int n = g_out->num_triangles;
    // texture coordinates in texels, then shifted so the triangle sits in the first tile repeat
    float u[3], v[3];
    for (int k = 0; k < 3; k++) {
        const Vtx* p = &g_vtx[idx[k]];
        u[k] = p->s * g_tex_scale_s / 32.0f - g_cur_uls;
        v[k] = p->t * g_tex_scale_t / 32.0f - g_cur_ult;
    }
    if (g_cur_tex_valid) {
        float mu = fminf(u[0], fminf(u[1], u[2])), mv = fminf(v[0], fminf(v[1], v[2]));
        // Move the triangle to the first repeat only where the sampler repeats (wrap: period w, mirror: 2w).
        // Clamped axes keep their coordinates: texels past the edge show the edge texel, as on the RDP.
        float pu = (g_cur_cms & 2) ? 0 : (g_cur_cms & 1) ? 2.0f * g_cur_w : (float)g_cur_w;
        float pv = (g_cur_cmt & 2) ? 0 : (g_cur_cmt & 1) ? 2.0f * g_cur_h : (float)g_cur_h;
        float ou = pu > 0 ? floorf(mu / pu) * pu : 0, ov = pv > 0 ? floorf(mv / pv) * pv : 0;
        for (int k = 0; k < 3; k++) { u[k] -= ou; v[k] -= ov; }
    }
    if (texlog_on() && g_cur_tex_valid) ray64_log("tri tex %d u %.1f %.1f %.1f v %.1f %.1f %.1f", (int)(g_cur_tex - g_entries), u[0], u[1], u[2], v[0], v[1], v[2]);
    if (g_out->tex_index) g_out->tex_index[n] = g_cur_tex_valid ? (int16_t)(g_cur_tex - g_entries) : -1;
    for (int k = 0; k < 3; k++) {
        const Vtx* p = &g_vtx[idx[k]];
        int o = (n * 3 + k) * 3;
        if (g_out->tex_st) { g_out->tex_st[(n * 3 + k) * 2] = g_cur_tex_valid ? u[k] : 0; g_out->tex_st[(n * 3 + k) * 2 + 1] = g_cur_tex_valid ? v[k] : 0; }
        memcpy(&g_out->position[o], p->pos, 12);
        memcpy(&g_out->normal[o], p->nrm, 12);
        float col[3];
        for (int i = 0; i < 3; i++) col[i] = p->col[i] * (g_comb_prim ? g_prim[i] : 1.0f);
        memcpy(&g_out->color[o], col, 12);
        if (g_out->alpha) g_out->alpha[n * 3 + k] = p->col[3] * (g_comb_prim ? g_prim[3] : 1.0f);
        int uo = (n * 3 + k) * 2;
        if (g_cur_tex_valid) {
            float uu = fminf(fmaxf(u[k], 0), (float)g_cur_w), vv = fminf(fmaxf(v[k], 0), (float)g_cur_h);
            g_out->uv[uo] = (g_cur_tex->x + uu) / RAY64_TEXTURE_WIDTH;
            g_out->uv[uo + 1] = (g_cur_tex->y + vv) / RAY64_TEXTURE_HEIGHT;
        } else {
            g_out->uv[uo] = (WHITE_X + 2.0f) / RAY64_TEXTURE_WIDTH;
            g_out->uv[uo + 1] = (WHITE_Y + 2.0f) / RAY64_TEXTURE_HEIGHT;
        }
    }
    g_out->num_triangles++;
    g_cur_tex_valid = saved_valid;
}

#define G_LIGHTING 0x00020000u
#define G_TEXTURE_GEN 0x00040000u
static int g_tex_dirty;

static void load_vertices(uint32_t addr, int v0, int n) {
    if (env_ray64_gmlog()) { static uint32_t seen[64]; static int ns; int k = 0; for (; k < ns; k++) if (seen[k] == g_geom_mode) break; if (k == ns && ns < 64) { seen[ns++] = g_geom_mode; ray64_log("geom mode %08X", g_geom_mode); } }
    for (int i = 0; i < n && v0 + i < 64; i++) {
        uint32_t a = addr + i * 16;
        float x = (int16_t)ray64_r16(a), y = (int16_t)ray64_r16(a + 2), z = (int16_t)ray64_r16(a + 4);
        Vtx* o = &g_vtx[v0 + i];
        for (int j = 0; j < 3; j++) o->pos[j] = x * g_vm[j] + y * g_vm[4 + j] + z * g_vm[8 + j] + g_vm[12 + j];
        o->s = (int16_t)ray64_r16(a + 8); o->t = (int16_t)ray64_r16(a + 10);
        uint8_t r = rb(a + 12), g = rb(a + 13), b = rb(a + 14), al = rb(a + 15);
        if (g_geom_mode & G_LIGHTING) {
            float nx = (int8_t)r, ny = (int8_t)g, nz = (int8_t)b, w[3];
            for (int j = 0; j < 3; j++) w[j] = nx * g_mv[j] + ny * g_mv[4 + j] + nz * g_mv[8 + j];
            float l = sqrtf(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]); if (l < 1e-6f) l = 1;
            for (int j = 0; j < 3; j++) o->nrm[j] = w[j] / l;
            for (int j = 0; j < 3; j++) o->col[j] = 1.0f;
            if (g_geom_mode & G_TEXTURE_GEN) {
                // Environment (sphere) mapping, as F3DEX2 texgen: the eye-space normal against the look-at
                // axes, 0..1, scaled by gSPTexture's scale (s,t in 10.5 times scale/65536 = texels). Rayman's
                // gloves, hair and shoe trims are drawn this way (shiny gold); without it they got one
                // stretched corner of the texture.
                const float gx = o->nrm[0], gy = o->nrm[1];
                o->s = (gx * 0.5f + 0.5f) * 32768.0f;
                o->t = (-gy * 0.5f + 0.5f) * 32768.0f;
            }
        } else {
            o->nrm[0] = 0; o->nrm[1] = 1; o->nrm[2] = 0;
            o->col[0] = r / 255.0f; o->col[1] = g / 255.0f; o->col[2] = b / 255.0f;
        }
        o->col[3] = al / 255.0f;
    }
}

static int g_dl_cmds; static int g_dbg_ops[256];
RAY64_API extern int g_ray64_render_debug;
static void run_dl(uint32_t addr, int depth) {
    static int max_depth = -1; if (max_depth < 0) max_depth = getenv("RAY64_DLDEPTH") ? atoi(getenv("RAY64_DLDEPTH")) : 12;
    if (depth > max_depth) return;   // Rayman 2 nests each body part one G_DL deeper; 12 reaches his hair
    for (int guard = 0; guard < 20000; guard++, addr += 8) {
        if (++g_dl_cmds > 200000) return;
        if (depth == 0 && addr >= g_dl_limit) return;
        // Rayman's body lists are chained inside his own buffer and the last one has no end command, so a
        // nested list that reaches the end of what the game wrote this frame is finished too. Without this
        // the walk ran on into the next object's list and drew level pieces during the helicopter.
        if (depth > 0 && addr >= g_dl_limit && addr < g_dl_limit + 0x8000) return;
        if (g_spr_on && g_spr_done) return;
        uint32_t hi = ray64_r32(addr), lo = ray64_r32(addr + 4);
        uint8_t op = hi >> 24; g_dbg_ops[op]++;
        switch (op) {
        case 0x01: { // G_MTX
            uint8_t p = (hi >> 16) & 0xFF;
            if (p & 1) break;  // projection: ignored
            float m[16]; mtx_read(seg_addr(lo), m);
            if (g_ray64_render_debug == 3) ray64_log("mtx p%d %08X: %.2f %.2f %.2f %.2f | %.2f %.2f %.2f %.2f | %.2f %.2f %.2f %.2f | %.2f %.2f %.2f %.2f", p, lo, m[0],m[1],m[2],m[3],m[4],m[5],m[6],m[7],m[8],m[9],m[10],m[11],m[12],m[13],m[14],m[15]);
            if ((p & 4) && g_mtx_sp < 9) memcpy(g_mtx_stack[g_mtx_sp++], g_mv, sizeof g_mv);
            if (p & 2) memcpy(g_mv, m, sizeof m); else mtx_mul(m, g_mv, g_mv);
            memcpy(g_vm, g_mv, sizeof g_vm);
            // The game multiplies the camera into Jim's matrices on the CPU. The first loaded matrix is
            // Jim's model*view; remember it so the camera can be taken back out.
            break; }
        case 0xBD: if (g_mtx_sp > 0) memcpy(g_mv, g_mtx_stack[--g_mtx_sp], sizeof g_mv); memcpy(g_vm, g_mv, sizeof g_vm); break; // G_POPMTX
        case 0x03: { // G_MOVEMEM
            uint8_t idx = (hi >> 16) & 0xFF;
            if (idx == 0x9E) g_force_addr = seg_addr(lo);
            else if (idx == 0x9C && g_force_addr) {
                float f[16]; mtx_read(g_force_addr, f); g_force_addr = 0;
                int bi = 0; for (int i = 1; i < 3; i++) if (fabsf(g_mv[i * 4 + 2]) > fabsf(g_mv[bi * 4 + 2])) bi = i;
                float k = fabsf(g_mv[bi * 4 + 2]) > 1e-6f ? -f[bi * 4 + 3] / g_mv[bi * 4 + 2] : 1.0f;
                for (int i = 0; i < 12; i++) g_vm[i] = g_mv[i] * k;
                for (int i = 12; i < 16; i++) g_vm[i] = g_mv[i];
            }
            break; }
        case 0xB2: { // G_MODIFYVTX (F3DEX): where = (hi >> 16) & 0xFF, vertex = (hi & 0xFFFF) / 2
            int w = (hi >> 16) & 0xFF, vi = (hi & 0xFFFF) / 2;
            if (vi < 64) {
                if (w == 0x14) { g_vtx[vi].s = (int16_t)(lo >> 16); g_vtx[vi].t = (int16_t)(lo & 0xFFFF); }
                else if (w == 0x10) { for (int j = 0; j < 4; j++) g_vtx[vi].col[j] = ((lo >> (24 - 8 * j)) & 0xFF) / 255.0f; }
            }
            break; }
        case 0x04: { int v0 = ((hi >> 16) & 0xFF) / 2, n = (hi & 0xFFFF) >> 10; load_vertices(seg_addr(lo), v0, n); break; }
        case 0xBF: // G_TRI1
            if (g_spr_on) break;
            if (g_tex_dirty) { update_texture(); g_tex_dirty = 0; }
            emit_tri(((lo >> 16) & 0xFF) / 2, ((lo >> 8) & 0xFF) / 2, (lo & 0xFF) / 2); break;
        case 0xB1: // G_TRI2
            if (g_spr_on) break;
            if (g_tex_dirty) { update_texture(); g_tex_dirty = 0; }
            emit_tri(((hi >> 16) & 0xFF) / 2, ((hi >> 8) & 0xFF) / 2, (hi & 0xFF) / 2);
            emit_tri(((lo >> 16) & 0xFF) / 2, ((lo >> 8) & 0xFF) / 2, (lo & 0xFF) / 2); break;
        case 0x06: { // G_DL
            if (env_ray64_dllog()) ray64_log("dl d%d %08X -> %08X timg %08X", depth, addr, seg_addr(lo), g_timg_addr);
            { static uint32_t skip = 1; if (skip == 1) skip = getenv("RAY64_SKIPDL") ? (uint32_t)strtoul(getenv("RAY64_SKIPDL"), 0, 16) : 0;
              if (skip && seg_addr(lo) == skip) break;
              static uint32_t skip2 = 1; if (skip2 == 1) skip2 = getenv("RAY64_SKIPDL2") ? (uint32_t)strtoul(getenv("RAY64_SKIPDL2"), 0, 16) : 0;
              if (skip2 && seg_addr(lo) == skip2) break; }
            { int t0 = g_out ? g_out->num_triangles : 0;
              static uint32_t only = 1; if (only == 1) only = getenv("RAY64_ONLYDL") ? (uint32_t)strtoul(getenv("RAY64_ONLYDL"), 0, 16) : 0;
              const int was = g_only_in; if (only && seg_addr(lo) == only) g_only_in = 1;
              run_dl(seg_addr(lo), depth + 1);
              g_only_in = was;
              if (env_ray64_dllog() && g_out && g_out->num_triangles != t0) ray64_log("  dl d%d %08X -> %08X added %d tris", depth, addr, seg_addr(lo), g_out->num_triangles - t0); }
            if (((hi >> 16) & 0xFF) == 1) return;
            break; }
        case 0xB8: return; // G_ENDDL
        case 0xBC: if ((hi & 0xFF) == 6) g_segments[((hi >> 8) & 0xFFFF) / 4 & 15] = lo & 0x00FFFFFF; break; // G_MOVEWORD segment
        case 0xBB: // G_TEXTURE
            g_tex_scale_s = (lo >> 16) / 65536.0f; g_tex_scale_t = (lo & 0xFFFF) / 65536.0f;
            g_tex_tile = (hi >> 8) & 7; g_tex_on = hi & 0xFF; g_tex_dirty = 1; break;
        case 0xB7: g_geom_mode |= lo; break;   // G_SETGEOMETRYMODE
        case 0xB6: g_geom_mode &= ~lo; break;  // G_CLEARGEOMETRYMODE
        case 0xFA: for (int i = 0; i < 4; i++) g_prim[i] = ((lo >> (24 - 8 * i)) & 0xFF) / 255.0f; break;
        case 0xFB: for (int i = 0; i < 4; i++) g_env[i] = ((lo >> (24 - 8 * i)) & 0xFF) / 255.0f; break;
        case 0xFC: { // G_SETCOMBINE: does the colour cycle use PRIMITIVE (3) as input a/b/d or c (3)?
            uint32_t a0 = (hi >> 20) & 15, c0 = (hi >> 15) & 31, b0 = (lo >> 28) & 15, d0 = (lo >> 15) & 7;
            g_comb_prim = (a0 == 3 || c0 == 3 || b0 == 3 || d0 == 3);
            // Does the colour cycle sample the texture at all (TEXEL0/TEXEL1 or their alpha)? Jim's suit,
            // collar and gloves are drawn PRIMITIVE*SHADE with texturing still enabled; giving those
            // triangles the last loaded texture tinted the suit with Jim's skin.
            g_comb_tex = (a0 == 1 || a0 == 2 || b0 == 1 || b0 == 2 || c0 == 1 || c0 == 2 || c0 == 8 || c0 == 9 || d0 == 1 || d0 == 2);
            break; }
        case 0xFD: if (env_ray64_dllog()) ray64_log("timg %08X at %08X w %d", seg_addr(lo), addr, (hi & 0xFFF) + 1); g_timg_addr = seg_addr(lo); g_timg_siz = (hi >> 19) & 3; g_timg_w = (hi & 0xFFF) + 1; break;
        case 0xF5: { Tile* t = &g_tiles[(lo >> 24) & 7];
            t->fmt = (hi >> 21) & 7; t->siz = (hi >> 19) & 3; t->line = (hi >> 9) & 0x1FF; t->tmem = hi & 0x1FF;
            t->pal = (lo >> 20) & 15; t->cmt = (lo >> 18) & 3; t->maskt = (lo >> 14) & 15; t->shiftt = (lo >> 10) & 15;
            t->cms = (lo >> 8) & 3; t->masks = (lo >> 4) & 15; t->shifts = lo & 15; g_tex_dirty = 1; break; }
        case 0xE4: g_rect_hi = hi; g_rect_lo = lo; break;  // G_TEXRECT (followed by B4/B3 halves)
        case 0xB4: g_rect_st = lo; break;
        case 0xB3: if (g_spr_on && g_rect_hi) {
            float lrx = ((g_rect_hi >> 12) & 0xFFF) / 4.0f, lry = (g_rect_hi & 0xFFF) / 4.0f;
            float ulx = ((g_rect_lo >> 12) & 0xFFF) / 4.0f, uly = (g_rect_lo & 0xFFF) / 4.0f;
            int tile = (g_rect_lo >> 24) & 7;
            float depth = fabsf(g_spr_p[2]); if (depth < 1) depth = 1;
            float hw = (lrx - ulx) * 0.5f * depth / SPR_FOCAL, hh = (lry - uly) * 0.5f * depth / SPR_FOCAL;
            float s0 = (int16_t)(g_rect_st >> 16) / 32.0f, t0 = (int16_t)(g_rect_st & 0xFFFF) / 32.0f;
            float dsdx = (int16_t)(lo >> 16) / 1024.0f, dtdy = (int16_t)(lo & 0xFFFF) / 1024.0f;
            float s1 = s0 + dsdx * (lrx - ulx), t1 = t0 + dtdy * (lry - uly);
            int save_tile = g_tex_tile, save_on = g_tex_on; float ss = g_tex_scale_s, st = g_tex_scale_t;
            g_tex_tile = tile; g_tex_on = 1; g_tex_scale_s = g_tex_scale_t = 1.0f; update_texture(); g_tex_dirty = 1;
            static const float cx[4] = {-1, 1, 1, -1}, cy[4] = {1, 1, -1, -1};
            for (int k = 0; k < 4; k++) {
                Vtx* v = &g_vtx[60 + k];
                v->pos[0] = g_spr_p[0] + cx[k] * hw; v->pos[1] = g_spr_p[1] + cy[k] * hh; v->pos[2] = g_spr_p[2];
                v->nrm[0] = 0; v->nrm[1] = 1; v->nrm[2] = 0;
                for (int j = 0; j < 4; j++) v->col[j] = g_env[j];
                v->s = (cx[k] < 0 ? s0 : s1) * 32.0f; v->t = (cy[k] > 0 ? t0 : t1) * 32.0f;
            }
            int sp = g_comb_prim; g_comb_prim = 0;
            emit_tri(60, 61, 62); emit_tri(60, 62, 63);
            g_comb_prim = sp; g_tex_tile = save_tile; g_tex_on = save_on; g_tex_scale_s = ss; g_tex_scale_t = st;
            g_rect_hi = 0; g_spr_done = 1; return;
        } break;
        case 0xF2: { Tile* t = &g_tiles[(lo >> 24) & 7];
            t->uls = (hi >> 12) & 0xFFF; t->ult = hi & 0xFFF; t->lrs = (lo >> 12) & 0xFFF; t->lrt = lo & 0xFFF; g_tex_dirty = 1; break; }
        case 0xF3: load_block((lo >> 24) & 7, (lo >> 12) & 0xFFF, lo & 0xFFF); g_tex_dirty = 1; break;
        case 0xF4: load_tile((lo >> 24) & 7, (hi >> 12) & 0xFFF, hi & 0xFFF, (lo >> 12) & 0xFFF, lo & 0xFFF); g_tex_dirty = 1; break;
        case 0xF0: load_tlut((lo >> 24) & 7, (lo >> 14) & 0x3FF); g_tex_dirty = 1; break;
        default: break; // syncs, othermode, scissor, fog...: not needed for geometry
        }
    }
}


// ---- capture ------------------------------------------------------------------------------------------------
#define ADDR_DL_HEAD   0x800C8C28u  // display list write pointer (0x800C8C34: matrix pointer)
#define ADDR_CAMERA    0x800CF2E0u
#define LIST_UNITS     32.0f
uint32_t ray64_main_actor(void);
void ray64_orig_func_800A865C(uint8_t* rdram, recomp_context* ctx);
static uint32_t g_cap_start, g_cap_end; static int g_cap_frame_ok;
// extra captured lists this frame: Rayman's always objects (fist shots, effects)
#define CAP_MAX 16
static uint32_t g_cap_s[CAP_MAX], g_cap_e[CAP_MAX], g_cap_so[CAP_MAX], g_cap_vi; static int g_cap_n;
static int is_always_obj(uint32_t so) {
    if (ray64_r32(so) != 2) return 0;
    uint32_t pe = ray64_r32(so + 4); if (pe < 0x80000000u || pe >= 0x80800000u) return 0;
    uint32_t sg = ray64_r32(pe + 4); if (sg < 0x80000000u || sg >= 0x80800000u) return 0;
    return ray64_r32(sg + 4) >= 0x10000u;  // model type >= GAM_C_AlwaysObjectType
}
static float g_cap_r[3][3], g_cap_t[3]; static int g_cap_cam;
uint32_t g_ray64_draw_so;  // superobject being drawn
static uint32_t g_after_mine;
RAY64_API int g_ray64_render_debug;

RECOMP_FUNC void func_800A865C(uint8_t* rdram, recomp_context* ctx) {
    uint32_t so = (uint32_t)ctx->r5;
    int mine = so && so == ray64_main_actor();
    int extra = so && !mine && is_always_obj(so);
    // an always object's draw continues past this call (its POs are drawn by 800AAA48 afterwards):
    // its segment runs up to the start of the next object's draw
    { static int pend = -1; if (pend >= 0 && pend < g_cap_n && g_cap_vi == ray64_r32(0x800C8C3C)) g_cap_e[pend] = ray64_r32(ADDR_DL_HEAD); pend = -1;
      if (extra) pend = g_cap_n; }
    { uint32_t vi = ray64_r32(0x800C8C3C); if (vi != g_cap_vi) { g_cap_vi = vi; g_cap_n = 0; } }
    if (g_after_mine && getenv("RAY64_GAPLOG")) ray64_log("gap after rayman: %u bytes (next so %08X)", ray64_r32(ADDR_DL_HEAD) - g_after_mine, so);
    g_after_mine = 0;
    if (env_ray64_drawcnt() && so) {
        static uint32_t lastvi, cnt, lastcnt; uint32_t vi = ray64_r32(0x800C8C3C);
        if (vi != lastvi) { if (cnt != lastcnt) ray64_log("drawcnt vi %u: %u", lastvi, cnt); lastcnt = cnt; cnt = 0; lastvi = vi; }
        cnt++;
        if (ray64_r32(so) != 2 || cnt > 40) ray64_log("odd draw so %08X type %u", so, ray64_r32(so));
    }
    if (env_ray64_drawlog() && so) {
        static uint32_t seen[512]; static int ns;
        int k = 0; while (k < ns && seen[k] != so) k++;
        if (k == ns && ns < 512) { seen[ns++] = so;
            uint32_t pe = ray64_r32(so + 4), sg = (ray64_r32(so) == 2 && pe) ? ray64_r32(pe + 4) : 0;
            { uint32_t m = ray64_r32(so + 0x20); ray64_log("newdraw so %08X type %u perso %08X fam %08X mod %08X vi %u at %.2f %.2f %.2f", so, ray64_r32(so), pe, sg ? ray64_r32(sg) : 0, sg ? ray64_r32(sg + 4) : 0, ray64_r32(0x800C8C3C), ray64_rf(m + 4), ray64_rf(m + 8), ray64_rf(m + 12)); } }
    }
    uint32_t start = ray64_r32(ADDR_DL_HEAD), prev = g_ray64_draw_so;
    if (mine) {
        uint32_t cam = ray64_r32(ADDR_CAMERA);
        g_cap_cam = cam >= 0x80000000u && cam < 0x80800000u;
        if (g_cap_cam) for (int i = 0; i < 3; i++) {
            g_cap_t[i] = ray64_rf(cam + 0x10 + i * 4) * LIST_UNITS;
            for (int j = 0; j < 3; j++) g_cap_r[i][j] = ray64_rf(cam + 0x1C + i * 0xC + j * 4);
        }
    }
    g_ray64_draw_so = so;
    static uint8_t* snap; static int snapped;
    if (mine && g_ray64_render_debug == 2 && !snapped) { snap = malloc(0x800000); memcpy(snap, rdram, 0x800000); }
    ray64_orig_func_800A865C(rdram, ctx);
    if (mine && g_ray64_render_debug == 2 && !snapped) {
        snapped = 1; uint32_t run0 = 0, last = 0; int nr = 0;
        for (uint32_t o = 0; o < 0x800000; o += 4) if (memcmp(snap + o, rdram + o, 4)) {
            if (o != last + 4 || !run0) { if (run0 && nr < 200) { ray64_log("chg %08X..%08X", 0x80000000u + run0, 0x80000004u + last); nr++; } run0 = o ? o : 4; }
            last = o; }
        if (run0) ray64_log("chg %08X..%08X", 0x80000000u + run0, 0x80000004u + last);
        free(snap);
    }
    g_ray64_draw_so = prev;
    if (mine) { g_cap_start = start; g_cap_end = ray64_r32(ADDR_DL_HEAD); g_cap_frame_ok = 1; }
    if (mine && getenv("RAY64_GAPLOG")) { ray64_log("rayman dl %u bytes", g_cap_end - start); g_after_mine = g_cap_end; }
    if (extra && env_ray64_caplog()) { ray64_log("extra so %08X dl %08X..%08X vi %u", so, start, ray64_r32(ADDR_DL_HEAD), g_cap_vi); for (uint32_t a = start; a < ray64_r32(ADDR_DL_HEAD) && a < start + 0x100; a += 8) ray64_log("   %08X %08X", ray64_r32(a), ray64_r32(a + 4)); }
    if (extra && g_cap_n < CAP_MAX) { g_cap_s[g_cap_n] = start; g_cap_e[g_cap_n] = ray64_r32(ADDR_DL_HEAD); g_cap_so[g_cap_n] = so; g_cap_n++; }
    if (g_ray64_render_debug && mine) ray64_log("draw so %08X dl %08X..%08X cam %d  w28 %08X w30 %08X w34 %08X w38 %08X", so, start, ray64_r32(ADDR_DL_HEAD), g_cap_cam, ray64_r32(0x800C8C28), ray64_r32(0x800C8C30), ray64_r32(0x800C8C34), ray64_r32(0x800C8C38));
}

// Rayman's body parts are child objects (type 8) drawn by 800AAA48 inside his own draw. A part whose material
// is see-through is not drawn there: the game queues it in the sorted transparent list (the buffer at
// 0x800C8C30) and draws it after all objects. His helicopter hair is such a part (one blurred quad that
// replaces the ponytail while he helicopters), so remember those parts here and pick their entries out of
// the transparent list when converting.
#define DEFER_MAX 8
static uint32_t g_def_dl[DEFER_MAX], g_def_vi, g_def_buf; static int g_def_n, g_def_busy;
void ray64_orig_func_800AAA48(uint8_t* rdram, recomp_context* ctx);
RECOMP_FUNC void func_800AAA48(uint8_t* rdram, recomp_context* ctx) {
    const uint32_t so = (uint32_t)ctx->r5, main = ray64_main_actor();
    int ours = 0;
    if (main && !g_def_busy && so >= 0x80000000u && so < 0x80800000u && ray64_r32(so) == 8) {
        uint32_t p = so;
        for (int k = 0; k < 8 && p >= 0x80000000u && p < 0x80800000u; k++) { p = ray64_r32(p + 0x1C); if (p == main) { ours = 1; break; } }
    }
    { uint32_t vi = ray64_r32(0x800C8C3C); if (vi != g_def_vi) { g_def_vi = vi; g_def_n = 0; } }
    const uint32_t start = ray64_r32(ADDR_DL_HEAD);
    if (ours) g_def_busy = 1;
    ray64_orig_func_800AAA48(rdram, ctx);
    if (!ours) return;
    g_def_busy = 0;
    if (ray64_r32(ADDR_DL_HEAD) != start) return;   // drawn in place: already part of his list
    // physical object -> element -> element display list (+0x18, then +0xC)
    uint32_t po = ray64_r32(so + 4), el = po >= 0x80000000u && po < 0x80800000u ? ray64_r32(po + 0x18) : 0;
    uint32_t dl = el >= 0x80000000u && el < 0x80800000u ? ray64_r32(el + 0xC) : 0;
    if (getenv("RAY64_DEFERLOG")) ray64_log("deferred part so %08X po %08X dl %08X vi %u", so, po, dl, g_def_vi);
    if (dl >= 0x80000000u && dl < 0x80800000u && g_def_n < DEFER_MAX) { if (!g_def_n) g_def_buf = ray64_r32(0x800C8C30); g_def_dl[g_def_n++] = dl; }
}

// Convert the transparent-list entries that draw one of Rayman's deferred parts. An entry starts with its
// modelview G_MTX and ends with the G_DL of the part; walk just that span.
static void run_deferred(void) {
    // 0x800C8C30 is that list's write pointer: where it stood while Rayman was drawn is where the list
    // starts, and where it stands now is its end.
    const uint32_t buf = g_def_buf, end = ray64_r32(0x800C8C30);
    if (buf < 0x80000000u || end > 0x80800000u || end <= buf || end - buf > 0x20000) return;
    for (int k = 0; k < g_def_n; k++) {
        const uint32_t want = g_def_dl[k] & 0x00FFFFFF;
        for (uint32_t a = buf; a + 8 <= end; a += 8) {
            if (ray64_r32(a) != 0x06000000u || (ray64_r32(a + 4) & 0x00FFFFFF) != want) continue;
            uint32_t m = 0;
            for (uint32_t b = a; b > a - 0x200 && b >= buf; b -= 8) if ((ray64_r32(b) >> 24) == 0x01) { m = b; break; }
            if (!m) break;
            memset(g_segments, 0, sizeof g_segments);
            memset(g_mv, 0, sizeof g_mv); g_mv[0] = g_mv[5] = g_mv[10] = g_mv[15] = 1; memcpy(g_vm, g_mv, sizeof g_vm); g_force_addr = 0;
            g_mtx_sp = 0; g_geom_mode = 0; g_tex_on = 0; g_tex_dirty = 1; g_comb_prim = 0; g_comb_tex = 1;
            for (int i = 0; i < 4; i++) g_prim[i] = g_env[i] = 1;
            g_dl_limit = a + 8;
            const int t0 = g_out->num_triangles;
            g_lum_alpha = 1; run_dl(m, 0); g_lum_alpha = 0;
            if (getenv("RAY64_DEFERLOG")) ray64_log("deferred entry %08X..%08X -> %d tris", m, a, g_out->num_triangles - t0);
            break;
        }
    }
}

void ray64_render_init(uint8_t* texture_out) {
    if (!g_atlas) g_atlas = (uint8_t*)malloc(RAY64_TEXTURE_WIDTH * RAY64_TEXTURE_HEIGHT * 4);
    g_atlas_out = texture_out;
    atlas_reset();
    if (g_atlas_out) memcpy(g_atlas_out, g_atlas, RAY64_TEXTURE_WIDTH * RAY64_TEXTURE_HEIGHT * 4);
}


void ray64_render_rayman(Ray64GeometryBuffers* out) {
    out->num_triangles = 0;
    if (!g_cap_frame_ok || !g_cap_cam) return;
    g_cap_frame_ok = 0;
    uint32_t start = g_cap_start, end = g_cap_end;
    if (g_ray64_render_debug == 5) { start = ray64_r32(0x800E71EC); end = ray64_r32(0x800C8C2C); }
    if (g_ray64_render_debug == 6) { start = g_cap_end; end = ray64_r32(ADDR_DL_HEAD); }
    if (end <= start || end - start > 0x40000 || start < 0x80000000u || end >= 0x80800000u) return;
    g_out = out;
    memset(g_segments, 0, sizeof g_segments);
    memset(g_mv, 0, sizeof g_mv); g_mv[0] = g_mv[5] = g_mv[10] = g_mv[15] = 1; memcpy(g_vm, g_mv, sizeof g_vm); g_force_addr = 0;
    g_mtx_sp = 0; g_geom_mode = 0;
    g_tex_on = 0; g_tex_dirty = 1; g_comb_prim = 0; g_comb_tex = 1;
    for (int i = 0; i < 4; i++) g_prim[i] = g_env[i] = 1;
    g_dl_cmds = 0; g_dl_limit = end;
    memset(g_dbg_ops, 0, sizeof g_dbg_ops);
    run_dl(start, 0);
    if (g_def_vi == g_cap_vi) run_deferred();
    for (int k = 0; k < g_cap_n; k++) {
        if (g_cap_e[k] <= g_cap_s[k] || g_cap_e[k] - g_cap_s[k] > 0x40000) continue;
        memset(g_segments, 0, sizeof g_segments);
        memset(g_mv, 0, sizeof g_mv); g_mv[0] = g_mv[5] = g_mv[10] = g_mv[15] = 1; memcpy(g_vm, g_mv, sizeof g_vm); g_force_addr = 0;
        g_mtx_sp = 0; g_geom_mode = 0; g_tex_on = 0; g_tex_dirty = 1; g_comb_prim = 0; g_comb_tex = 1;
        for (int i = 0; i < 4; i++) g_prim[i] = g_env[i] = 1;
        g_dl_limit = g_cap_e[k];
        { uint32_t fe = ray64_r32(0x800C8C2C); if (fe > g_cap_s[k] && fe - g_cap_s[k] < 0x40000) g_dl_limit = fe < g_cap_s[k] + 0x1000 ? fe : g_cap_s[k] + 0x1000; }
        // sprite anchor: the object's world position (game units) -> list eye space (inverse of the transform below)
        { uint32_t m = ray64_r32(g_cap_so[k] + 0x20); float w[3], e[3];
          for (int j = 0; j < 3; j++) w[j] = ray64_rf(m + 4 + j * 4);
          for (int j = 0; j < 3; j++) e[j] = LIST_UNITS * (g_cap_r[0][j] * w[0] + g_cap_r[1][j] * w[1] + g_cap_r[2][j] * w[2]);
          g_spr_p[0] = -(e[0] + g_cap_t[0]); g_spr_p[1] = e[1] + g_cap_t[1]; g_spr_p[2] = -(e[2] + g_cap_t[2]); }
        g_spr_on = 1; g_spr_done = 0; g_rect_hi = 0;
        if (env_ray64_caplog()) ray64_log("extra pass so %08X %08X..%08X spr %.1f %.1f %.1f tris %d", g_cap_so[k], g_cap_s[k], g_cap_e[k], g_spr_p[0], g_spr_p[1], g_spr_p[2], out->num_triangles);
        run_dl(g_cap_s[k], 0);
        g_spr_on = 0;
    }
    g_cap_n = 0;
    if (g_ray64_render_debug == 4) { char b[2000]; int o = 0; for (int i = 0; i < 256; i++) if (g_dbg_ops[i]) o += snprintf(b + o, sizeof b - o, "%02X:%d ", i, g_dbg_ops[i]); ray64_log("ops %s", b); }
    g_out = NULL;
    if (g_ray64_render_debug) ray64_log("render: list %08X..%08X (%u cmds) -> %u tris", start, end, (end - start) / 8, out->num_triangles);
    // eye = w * r + t (row vectors, list units)  ->  w = (eye - t) * r^-1 ; r is a rotation: r^-1 = r^T
    float (*r)[3] = g_cap_r; const float* t = g_cap_t;
    if (g_ray64_render_debug == 3) ray64_log("cam t %.2f %.2f %.2f r %.3f %.3f %.3f / %.3f %.3f %.3f / %.3f %.3f %.3f  v0 %.2f %.2f %.2f", t[0],t[1],t[2], r[0][0],r[0][1],r[0][2],r[1][0],r[1][1],r[1][2],r[2][0],r[2][1],r[2][2], out->position[0], out->position[1], out->position[2]);
    for (int i = 0; i < out->num_triangles * 3; i++) {
        float* p = &out->position[i * 3]; float* nn = &out->normal[i * 3];
        // the list's eye space is the camera's with X and Z flipped: eye = (w * r + t) * diag(-1, 1, -1)
        float e[3] = {-p[0] - t[0], p[1] - t[1], -p[2] - t[2]}, w[3], nw[3], nz[3] = {-nn[0], nn[1], -nn[2]};
        for (int k = 0; k < 3; k++) {
            w[k] = (e[0] * r[k][0] + e[1] * r[k][1] + e[2] * r[k][2]) / LIST_UNITS;
            nw[k] = nz[0] * r[k][0] + nz[1] * r[k][1] + nz[2] * r[k][2];
        }
        // game (x, y, z up) -> library (x, y up, z) = (gx, gz, -gy)
        p[0] = w[0] + g_ray64.off[0]; p[1] = w[2] + g_ray64.off[2]; p[2] = -(w[1] + g_ray64.off[1]);
        nn[0] = nw[0]; nn[1] = nw[2]; nn[2] = -nw[1];
    }
}

RAY64_API const uint8_t* ray64_texture_atlas(int* generation) {
    if (generation) *generation = g_atlas_gen;
    return g_atlas;
}
RAY64_API int ray64_texture_count(void) { return g_entry_count; }
RAY64_API int ray64_texture_info(int index, Ray64TextureInfo* info) {
    if (index < 0 || index >= g_entry_count || !info) return 0;
    const AtlasEntry* e = &g_entries[index];
    info->atlas_x = e->x; info->atlas_y = e->y; info->width = e->w; info->height = e->h;
    info->wrap_s = e->cms; info->wrap_t = e->cmt; info->hash = e->hash;
    return 1;
}
