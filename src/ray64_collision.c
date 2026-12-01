// librayman64 host collision.
//
// Rayman 2 collides a character's zone spheres (dynamic GEO object) against the static geometry of
// every IPO in the sector tree: func_800C3E7C walks the tree and calls func_800C46F8(dynGeo, ...,
// staticGeo, matrix, ipoSo, ...) for each IPO it touches; that runs the real sphere-vs-triangle code
// (800C51C0 -> 800C4AB4/800C64B0 -> 800BB610 collision table) the mechanics then use.
//
// When the host has loaded surfaces, the top-level walk for the main actor is replaced by one call
// against a GEO object librayman64 builds every frame from the host triangles near Rayman, in the
// game's own N64 layout (same as the level's IPO geometry):
//   GEO   +0 points  +4 point normals  +C element types  +10 elements  +14 octree (0 = none)
//         +34 nb points  +38 nb elements  +40 (0)
//   TRIS  +0 game material  +4 nb faces  +C faces (3 x s32 point index)  +14 face normals
//         +1C used-point list  +20 nb used points
#include "ray64_internal.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define COL_BASE      0x80880000u
#define COL_MAT       (COL_BASE + 0x000)  // identity POS matrix (type 1)
#define COL_SO        (COL_BASE + 0x080)  // fake IPO superobject
#define COL_GEO       (COL_BASE + 0x100)
#define COL_TYPES     (COL_BASE + 0x200)
#define COL_ELPTRS    (COL_BASE + 0x220)
#define COL_EL        (COL_BASE + 0x240)
#define COL_GMT       (COL_BASE + 0x300)  // materials, 0x40 each
#define COL_POINTS    (COL_BASE + 0x1000)
#define MAX_FACES     2048
#define COL_PNORM     (COL_POINTS + MAX_FACES * 36)
#define COL_FACES     (COL_PNORM + MAX_FACES * 36)
#define COL_FNORM     (COL_FACES + MAX_FACES * 12)
#define COL_USED      (COL_FNORM + MAX_FACES * 12)

#define LEVEL_GROUND_GMT 0x80615A9Cu        // a plain ground material of the bundled learn_10 state

static Ray64Surface* g_surf; static uint32_t g_nsurf;
static float (*g_box)[6];                   // per-surface AABB in game coordinates
uint32_t g_ray64_col_faces;

// library (x, y up, z) <-> game (x, y, z up): game = (x, -z, y)
static void to_game(const float* l, float* g) { g[0] = l[0] - g_ray64.off[0]; g[1] = -l[2] - g_ray64.off[1]; g[2] = l[1] - g_ray64.off[2]; }

RAY64_API void ray64_static_surfaces_load(const Ray64Surface* s, uint32_t n) {
    free(g_surf); free(g_box); g_surf = NULL; g_box = NULL; g_nsurf = 0;
    if (!n) return;
    g_surf = (Ray64Surface*)malloc(sizeof *s * n); memcpy(g_surf, s, sizeof *s * n);
    g_box = malloc(sizeof *g_box * n); g_nsurf = n;
    for (uint32_t i = 0; i < n; i++) {
        float* b = g_box[i];
        for (int k = 0; k < 3; k++) { b[k] = 1e30f; b[k + 3] = -1e30f; }
        for (int v = 0; v < 3; v++) {
            float gp[3]; to_game(s[i].vertices[v], gp);
            for (int k = 0; k < 3; k++) { if (gp[k] < b[k]) b[k] = gp[k]; if (gp[k] > b[k + 3]) b[k + 3] = gp[k]; }
        }
    }
    ray64_log("librayman64: %u static surfaces", n);
}
int ray64_host_collision_active(void) { return g_ray64.initialized && g_surf && g_nsurf; }

void ray64_collision_init(void) {
    for (uint32_t i = 0; i < 0x58; i += 4) ray64_w32(COL_MAT + i, 0);
    ray64_w32(COL_MAT, 1);
    for (int k = 0; k < 3; k++) { ray64_wf(COL_MAT + 0x10 + k * 16, 1.0f); ray64_wf(COL_MAT + 0x34 + k * 16, 1.0f); }
    for (uint32_t i = 0; i < 0x40; i += 4) ray64_w32(COL_SO + i, 0);
    ray64_w32(COL_SO + 0x00, 8); ray64_w32(COL_SO + 0x20, COL_MAT); ray64_w32(COL_SO + 0x24, COL_MAT);
    ray64_w32(COL_SO + 0x28, 0xFFFFFFFF); ray64_w32(COL_SO + 0x2C, 0xFFFFFFFF); ray64_w32(COL_SO + 0x30, 0x14);
    for (int m = 0; m < 4; m++)
        for (uint32_t i = 0; i < 0x40; i += 4) ray64_w32(COL_GMT + m * 0x40 + i, ray64_r32(LEVEL_GROUND_GMT + i));
}

static uint32_t build_mesh(const float c[3], float r) {
    uint32_t nf = 0;
    for (uint32_t i = 0; i < g_nsurf && nf < MAX_FACES; i++) {
        const float* b = g_box[i];
        if (b[0] > c[0] + r || b[3] < c[0] - r || b[1] > c[1] + r || b[4] < c[1] - r || b[2] > c[2] + r || b[5] < c[2] - r) continue;
        float p[3][3];
        for (int v = 0; v < 3; v++) to_game(g_surf[i].vertices[v], p[v]);
        float u[3] = {p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2]};
        float w[3] = {p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2]};
        float n[3] = {u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0]};
        float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (l < 1e-6f) continue;
        for (int k = 0; k < 3; k++) n[k] /= l;
        for (int v = 0; v < 3; v++) {
            uint32_t pi = nf * 3 + v;
            for (int k = 0; k < 3; k++) { ray64_wf(COL_POINTS + pi * 12 + k * 4, p[v][k]); ray64_wf(COL_PNORM + pi * 12 + k * 4, n[k]); }
            ray64_w32(COL_FACES + nf * 12 + v * 4, pi);
            ray64_w32(COL_USED + pi * 4, pi);
        }
        for (int k = 0; k < 3; k++) ray64_wf(COL_FNORM + nf * 12 + k * 4, n[k]);
        nf++;
    }
    for (uint32_t i = 0; i < 0x30; i += 4) ray64_w32(COL_EL + i, 0);
    ray64_w32(COL_EL + 0x00, COL_GMT);
    ray64_w32(COL_EL + 0x04, nf);
    ray64_w32(COL_EL + 0x0C, COL_FACES);
    ray64_w32(COL_EL + 0x14, COL_FNORM);
    ray64_w32(COL_EL + 0x1C, COL_USED);
    ray64_w32(COL_EL + 0x20, nf * 3);
    ray64_w32(COL_TYPES, 1);
    ray64_w32(COL_ELPTRS, COL_EL);
    for (uint32_t i = 0; i < 0x60; i += 4) ray64_w32(COL_GEO + i, 0);
    ray64_w32(COL_GEO + 0x00, COL_POINTS);
    ray64_w32(COL_GEO + 0x04, COL_PNORM);
    ray64_w32(COL_GEO + 0x0C, COL_TYPES);
    ray64_w32(COL_GEO + 0x10, COL_ELPTRS);
    ray64_wf(COL_GEO + 0x28, r);
    ray64_wf(COL_GEO + 0x2C, r * 4);
    ray64_w32(COL_GEO + 0x30, 0xFFFF0001);
    ray64_w32(COL_GEO + 0x34, nf * 3);
    ray64_w32(COL_GEO + 0x38, nf ? 1 : 0);
    ray64_w32(COL_GEO + 0x44, 1); ray64_w32(COL_GEO + 0x48, 1); ray64_w32(COL_GEO + 0x4C, 1);
    return nf;
}

// ---- collision from the host's query callbacks (hosts that cannot hand over their triangles) -----------
// Around Rayman: a floor height grid (two triangles per cell), wall quads where resolve_walls pushes a probe,
// and a ceiling plate. Rebuilt when he has moved a little from the last build.
#define CB_MAX 1024
static Ray64Surface g_cb[CB_MAX]; static float g_cb_box[CB_MAX][6]; static uint32_t g_ncb;
static float g_cb_center[3] = {1e30f, 1e30f, 1e30f};
static void cb_add(const float a[3], const float b[3], const float c[3]) {
    if (g_ncb >= CB_MAX) return;
    Ray64Surface* s = &g_cb[g_ncb]; memset(s, 0, sizeof *s);
    memcpy(s->vertices[0], a, 12); memcpy(s->vertices[1], b, 12); memcpy(s->vertices[2], c, 12);
    float* bx = g_cb_box[g_ncb];
    for (int k = 0; k < 3; k++) { bx[k] = 1e30f; bx[k + 3] = -1e30f; }
    for (int v = 0; v < 3; v++) { float gp[3]; to_game(s->vertices[v], gp);
        for (int k = 0; k < 3; k++) { if (gp[k] < bx[k]) bx[k] = gp[k]; if (gp[k] > bx[k + 3]) bx[k + 3] = gp[k]; } }
    g_ncb++;
}
static void build_from_callbacks(const float lib[3]) {
    const Ray64Collision* cb = g_ray64.col; void* u = g_ray64.col_user;
    g_ncb = 0;
    enum { N = 10 }; const float step = 0.6f;
    static float h[N][N];
    for (int i = 0; i < N; i++) for (int j = 0; j < N; j++) {
        float x = lib[0] + (i - (N - 1) / 2.0f) * step, z = lib[2] + (j - (N - 1) / 2.0f) * step, nrm[3]; int sf = 0;
        h[i][j] = cb->find_floor ? cb->find_floor(u, x, lib[1] + 1.2f, z, nrm, &sf) : -10000.0f;
    }
    for (int i = 0; i + 1 < N; i++) for (int j = 0; j + 1 < N; j++) {
        float a = h[i][j], b = h[i + 1][j], c = h[i][j + 1], d = h[i + 1][j + 1];
        if (a <= -9000 || b <= -9000 || c <= -9000 || d <= -9000) continue;
        float mn = fminf(fminf(a, b), fminf(c, d)), mx = fmaxf(fmaxf(a, b), fmaxf(c, d));
        if (mx - mn > 0.9f) continue;
        float x0 = lib[0] + (i - (N - 1) / 2.0f) * step, z0 = lib[2] + (j - (N - 1) / 2.0f) * step;
        float p00[3] = {x0, a, z0}, p10[3] = {x0 + step, b, z0}, p01[3] = {x0, c, z0 + step}, p11[3] = {x0 + step, d, z0 + step};
        cb_add(p00, p01, p10); cb_add(p10, p01, p11);   // counter-clockwise seen from above (normal +Y)
    }
    if (cb->resolve_walls) {
        float planes[32][4]; int np = 0;
        for (int hgt = 0; hgt < 2; hgt++) for (int dir = 0; dir < 8; dir++) {
            float ang = dir * 0.785398f, dx = cosf(ang), dz = sinf(ang);
            float p[3] = {lib[0] + dx * 0.9f, lib[1] + (hgt ? 1.2f : 0.45f), lib[2] + dz * 0.9f}, n[3] = {0, 0, 0};
            if (!cb->resolve_walls(u, p, 1.0f, n)) continue;
            float hl = sqrtf(n[0] * n[0] + n[2] * n[2]); if (hl < 0.5f) continue;
            n[0] /= hl; n[2] /= hl;
            float q[3] = {p[0] - n[0] * 1.0f, p[1], p[2] - n[2] * 1.0f};   // touching point on the wall
            float dist = q[0] * n[0] + q[2] * n[2];
            int dup = 0;
            for (int k = 0; k < np; k++) if (planes[k][0] * n[0] + planes[k][2] * n[2] > 0.97f && fabsf(planes[k][3] - dist) < 0.15f) dup = 1;
            if (dup || np >= 32) continue;
            planes[np][0] = n[0]; planes[np][1] = 0; planes[np][2] = n[2]; planes[np][3] = dist; np++;
            float t[3] = {-n[2], 0, n[0]}, w = 1.6f, y0 = lib[1] - 0.3f, y1 = lib[1] + 3.0f;
            float a[3] = {q[0] - t[0] * w, y0, q[2] - t[2] * w}, b[3] = {q[0] + t[0] * w, y0, q[2] + t[2] * w};
            float c[3] = {q[0] + t[0] * w, y1, q[2] + t[2] * w}, d[3] = {q[0] - t[0] * w, y1, q[2] - t[2] * w};
            // facing +n: (d-a) x (b-a) = up x t = n
            cb_add(a, d, b); cb_add(b, d, c);
        }
    }
    if (cb->find_ceiling) {
        float cy = cb->find_ceiling(u, lib[0], lib[1] + 0.5f, lib[2]);
        if (cy < lib[1] + 4.0f && cy > lib[1] + 0.5f) {
            float a[3] = {lib[0] - 2, cy, lib[2] - 2}, b[3] = {lib[0] + 2, cy, lib[2] - 2}, c[3] = {lib[0] + 2, cy, lib[2] + 2}, d[3] = {lib[0] - 2, cy, lib[2] + 2};
            cb_add(a, b, c); cb_add(a, c, d);            // facing down
        }
    }
    memcpy(g_cb_center, lib, 12);
}
// the virtual origin moved: the cached host triangles are in old internal coordinates
void ray64_collision_moved(void) { g_cb_center[0] = g_cb_center[1] = g_cb_center[2] = 1e30f; }
static uint32_t build_mesh_callbacks(const float game_c[3], float r) {
    const float* o = g_ray64.off;
    float lib[3] = {game_c[0] + o[0], game_c[2] + o[2], -(game_c[1] + o[1])};
    float dx = lib[0] - g_cb_center[0], dy = lib[1] - g_cb_center[1], dz = lib[2] - g_cb_center[2];
    if (dx * dx + dy * dy + dz * dz > 0.3f * 0.3f) build_from_callbacks(lib);
    Ray64Surface* ss = g_surf; float (*sb)[6] = g_box; uint32_t sn = g_nsurf;
    g_surf = g_cb; g_box = g_cb_box; g_nsurf = g_ncb;
    uint32_t nf = build_mesh(game_c, r);
    g_surf = ss; g_box = sb; g_nsurf = sn;
    return nf;
}

uint32_t ray64_main_actor(void);
void ray64_orig_func_800C3E7C(uint8_t* rdram, recomp_context* ctx);
void func_800C46F8(uint8_t* rdram, recomp_context* ctx);
static int g_walk_depth;
static int g_host_walk_done;

// func_800C3E7C(actorSo, sectorNode, dynGeo, a3, stack+0x10)
RECOMP_FUNC void func_800C3E7C(uint8_t* rdram, recomp_context* ctx) {
    uint32_t actor = (uint32_t)ctx->r4;
    int use_cb = !ray64_host_collision_active() && g_ray64.col && g_ray64.initialized;
    if (g_walk_depth == 0 && (ray64_host_collision_active() || use_cb) && actor == ray64_main_actor()) {
        uint32_t dyn = (uint32_t)ctx->r6, a3 = (uint32_t)ctx->r7, s4 = ray64_r32((uint32_t)ctx->r29 + 0x10);
        uint32_t m = ray64_r32(actor + 0x24);
        float c[3] = {ray64_rf(m + 4), ray64_rf(m + 8), ray64_rf(m + 0xC)};
        g_ray64_col_faces = use_cb ? build_mesh_callbacks(c, 6.0f) : build_mesh(c, 6.0f);
        { static uint32_t last = 0xFFFFFFFF, calls; if (getenv("RAY64_COLLOG") && (++calls % 20) == 0) ray64_log("col call %u faces %u at %.2f %.2f %.2f", calls, g_ray64_col_faces, c[0], c[1], c[2]); if (g_ray64_col_faces != last) { last = g_ray64_col_faces; ray64_log("col mesh: %u faces at %.2f %.2f %.2f", last, c[0], c[1], c[2]); } }
        g_host_walk_done = 1;
        if (!g_ray64_col_faces) return;
        gpr sp = ctx->r29, ra = ctx->r31;
        uint32_t nsp = ((uint32_t)sp - 0x40) & ~7u;
        ctx->r29 = (gpr)(int32_t)nsp;
        ray64_w32(nsp + 0x10, COL_MAT); ray64_w32(nsp + 0x14, COL_SO);
        ray64_w32(nsp + 0x18, 0); ray64_w32(nsp + 0x1C, 4);  // ipo flags & 4, as the real walk passes
        ray64_w32(nsp + 0x20, ray64_r32(actor + 0x30) & 8);
        ctx->r4 = (gpr)(int32_t)dyn; ctx->r5 = (gpr)(int32_t)a3; ctx->r6 = (gpr)(int32_t)s4; ctx->r7 = (gpr)(int32_t)COL_GEO;
        func_800C46F8(rdram, ctx);
        ctx->r29 = sp; ctx->r31 = ra;
        return;
    }
    g_walk_depth++;
    ray64_orig_func_800C3E7C(rdram, ctx);
    g_walk_depth--;
}

// func_800C3AB8(actorSo, a1, a2, a3): the per-actor static collision pass. It walks the actor's sector and its
// neighbours only when the actor is inside the level's sector graph, which Rayman never is in a host world, so
// for the main actor with host collision the host geometry is walked once here and the level's is skipped.
void ray64_orig_func_800C3AB8(uint8_t* rdram, recomp_context* ctx);
void func_8002F148(uint8_t* rdram, recomp_context* ctx);
void func_800C3E7C(uint8_t* rdram, recomp_context* ctx);
RECOMP_FUNC void func_800C3AB8(uint8_t* rdram, recomp_context* ctx) {
    uint32_t actor = (uint32_t)ctx->r4;
    int host = (ray64_host_collision_active() || (g_ray64.col && g_ray64.initialized)) && actor == ray64_main_actor();
    if (!host) { ray64_orig_func_800C3AB8(rdram, ctx); return; }
    // Run the original for its bookkeeping (it clears and finalises the collision report around the walks),
    // with the walk override counting how often it reached the host geometry.
    g_host_walk_done = 0;
    recomp_context save = *ctx;
    ray64_orig_func_800C3AB8(rdram, ctx);
    if (g_host_walk_done) return;
    // The sector gate skipped every walk: repeat the pass's walk call ourselves. 800C3AB8 hands the walk
    // (actor, sector, 8002F148(1, actor), a2, stack: a3).
    recomp_context c = save;
    uint32_t nsp = ((uint32_t)save.r29 - 0x80) & ~7u;
    c.r29 = (gpr)(int32_t)nsp;
    c.r4 = 1; c.r5 = (gpr)(int32_t)actor;
    func_8002F148(rdram, &c);
    uint32_t dyn = (uint32_t)c.r2;
    c = save; c.r29 = (gpr)(int32_t)nsp;
    ray64_w32(nsp + 0x10, (uint32_t)save.r7);
    c.r4 = (gpr)(int32_t)actor; c.r5 = 0; c.r6 = (gpr)(int32_t)dyn; c.r7 = save.r6;
    func_800C3E7C(rdram, &c);
}
