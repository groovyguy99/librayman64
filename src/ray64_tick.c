// librayman64 public per-Rayman API: input mapping, frame step, state readout.
#include <stdlib.h>
#include "ray64_internal.h"
#include <math.h>
#include <string.h>

static void rebase(void);
void ray64_engine_frame(void);
uint32_t ray64_main_actor(void);
void ray64_render_rayman(Ray64GeometryBuffers* geo);

RAY64_API int ray64_rayman_create(float x, float y, float z) {
    if (!g_ray64.initialized || g_ray64.alive) return -1;
    g_ray64.alive = 1;
    ray64_rayman_set_position(0, x, y, z);
    return 0;
}
RAY64_API void ray64_rayman_set_position(int id, float x, float y, float z);
void ray64_collision_moved(void);
RAY64_API void ray64_rayman_delete(int id) { if (id == 0) g_ray64.alive = 0; }

// N64 buttons
#define BTN_A 0x8000
#define BTN_B 0x4000
#define BTN_Z 0x2000
#define BTN_START 0x1000
#define BTN_L 0x0020
#define BTN_R 0x0010
#define BTN_CU 0x0008

static int8_t stick(float v) { v = v < -1 ? -1 : v > 1 ? 1 : v; return (int8_t)lrintf(v * 80.0f); }

void ray64_read_state(Ray64State* out) {
    memset(out, 0, sizeof *out);
    uint32_t so = ray64_main_actor();
    if (!so) return;
    uint32_t m = ray64_r32(so + 0x20);
    if (m) {
        // game (right-handed, Z up) -> library (right-handed, Y up): (gx, gz, -gy)
        const float* o = g_ray64.off;
        out->position[0] = ray64_rf(m + 4) + o[0]; out->position[1] = ray64_rf(m + 0xC) + o[2]; out->position[2] = -(ray64_rf(m + 8) + o[1]);
        // facing: Rayman's forward is -row1 of his matrix (game XY) -> library (x, z) = (-r1x, r1y)
        float fx = -ray64_rf(m + 0x1C), fz = ray64_rf(m + 0x20);
        out->face_angle = atan2f(fx, fz);
    }
    static float last[3]; static int have;
    if (have) for (int k = 0; k < 3; k++) out->velocity[k] = out->position[k] - last[k];   // per tick
    memcpy(last, out->position, 12); have = 1;
    uint32_t perso = ray64_r32(so + 4), sg = perso ? ray64_r32(perso + 4) : 0, d3 = perso ? ray64_r32(perso) : 0;
    if (sg) { out->health = ray64_r8(sg + 0x1D); out->max_health = ray64_r8(sg + 0x1E); }
    if (d3) { out->action = (int32_t)ray64_r32(d3 + 4); out->anim = (int32_t)ray64_r32(d3 + 8); }   // current / previous state
    out->flags = ray64_r32(so + 0x30);
}

static void camera_leash(void);
RAY64_API void ray64_rayman_tick(int id, const Ray64Inputs* in, Ray64State* out, Ray64GeometryBuffers* geo) {
    if (id != 0 || !g_ray64.alive) return;
    uint16_t b = 0;
    if (in->button_a) b |= BTN_A;
    if (in->button_b) b |= BTN_B;
    if (in->button_z) b |= BTN_Z;
    if (in->button_r) b |= BTN_R;
    if (in->button_l) b |= BTN_L;
    if (in->button_start) b |= BTN_START;
    g_ray64.pad.buttons = b;
    float sx = in->stick_x, sy = in->stick_y;
    float hl = sqrtf(in->cam_look_x * in->cam_look_x + in->cam_look_z * in->cam_look_z);
    uint32_t cso = ray64_r32(0x800E5FF8u), cm = cso ? ray64_r32(cso + 0x20) : 0;
    if (hl > 1e-4f && cm) {
        // Rayman walks relative to the game's camera (forward = -row1, in the ground plane). Turn the host's
        // camera-relative stick into a world direction, then express it in the game camera's frame.
        float hf[2] = {in->cam_look_x / hl, -in->cam_look_z / hl};            // host forward, game XY
        float hr[2] = {hf[1], -hf[0]};                                         // right = fwd x up
        float d[2] = {sy * hf[0] + sx * hr[0], sy * hf[1] + sx * hr[1]};
        float gf[2] = {-ray64_rf(cm + 0x1C), -ray64_rf(cm + 0x20)};
        float gl = sqrtf(gf[0] * gf[0] + gf[1] * gf[1]);
        if (gl > 1e-4f) {
            gf[0] /= gl; gf[1] /= gl;
            float gr[2] = {gf[1], -gf[0]};
            sy = d[0] * gf[0] + d[1] * gf[1];
            sx = d[0] * gr[0] + d[1] * gr[1];
        }
    }
    g_ray64.pad.stick_x = stick(sx);
    g_ray64.pad.stick_y = stick(sy);
    camera_leash();
    ray64_engine_frame();
    // The geometry comes from the display list this frame drew, i.e. from positions before the rebase
    // below; turn it into world space with the offset that matched them, or on a rebase tick the whole
    // model is drawn shifted by the rebase step (several units ahead of where Rayman really is).
    if (geo) ray64_render_rayman(geo);
    rebase();
    { void ray64_audio_after_game_tick(void); ray64_audio_after_game_tick(); }
    if (out) ray64_read_state(out);
}

// Teleport. Rayman 2 keeps his position in several places (superobject global/local matrix, the dynamics
// base block's current/previous matrices, the collision report, sector info, a position history), all of
// them inside his perso's allocation; every copy of the old position is replaced so none pulls him back.
// Copies are matched near the old position (g_move_tol): while Rayman runs, the dynamics keep the last
// and next positions too, a fraction of a unit apart; each match is shifted by the same delta.
static float g_move_tol = 1e-3f;
static void move_copies(uint32_t lo, uint32_t hi, const float o[3], const float n[3]) {
    if (lo < 0x80000000u || lo >= 0x80800000u) return;
    if (hi > 0x80800000u) hi = 0x80800000u;   // the scan window never leaves RDRAM
    if (o[0] == n[0] && o[1] == n[1] && o[2] == n[2]) return;
    const float t = g_move_tol, d[3] = {n[0] - o[0], n[1] - o[1], n[2] - o[2]};
    for (uint32_t a = lo; a + 12 <= hi; a += 4) {
        float x = ray64_rf(a);
        if (!(fabsf(x - o[0]) <= t)) continue;
        float y = ray64_rf(a + 4), z = ray64_rf(a + 8);
        if (!(fabsf(y - o[1]) <= t) || !(fabsf(z - o[2]) <= t)) continue;
        if (getenv("RAY64_MOVELOG")) ray64_log("move %08X (+%X) lo %08X", a, a - lo, lo);
        ray64_wf(a, x + d[0]); ray64_wf(a + 4, y + d[1]); ray64_wf(a + 8, z + d[2]); a += 8;
    }
}
static uint32_t env_hex(const char* e, uint32_t d) { const char* v = getenv(e); return v ? (uint32_t)strtoul(v, 0, 16) : d; }
static void move_object_n(uint32_t so, const float d[3], uint32_t scan) {
    uint32_t m = ray64_r32(so + 0x20), perso = ray64_r32(so + 4);
    if (!m || !perso) return;
    float o[3] = {ray64_rf(m + 4), ray64_rf(m + 8), ray64_rf(m + 0xC)};
    float n[3] = {o[0] + d[0], o[1] + d[1], o[2] + d[2]};
    move_copies(perso, perso + scan, o, n);   // the perso and its own blocks; further on lie other objects (anim channels) that crashed when rewritten
    move_copies(so + 0x20, so + 0x80, o, n);
    move_copies(m, m + 0x1000, o, n);   // the matrices and the dynamics blocks allocated with them
}
static void move_object(uint32_t so, const float d[3]) { move_object_n(so, d, env_hex("RAY64_SCAN", 0x8000)); }
static void move_camera(uint32_t so, const float d[3]) { move_object_n(so, d, env_hex("RAY64_CSCAN", 0x8000)); }
// The game only draws Rayman when its camera sees him, so the camera is kept with him: it moves along on a
// teleport, and is pulled back within reach when it trails too far (it collides with Rayman 2's own level,
// which is not the host's world).
static void camera_leash(void) {
    uint32_t so = ray64_main_actor(), cso = ray64_r32(0x800E5FF8u);
    if (!so || !cso) return;
    uint32_t m = ray64_r32(so + 0x20), cm = ray64_r32(cso + 0x20);
    if (!m || !cm) return;
    float d[3], len = 0;
    for (int k = 0; k < 3; k++) { d[k] = ray64_rf(cm + 4 + 4 * k) - ray64_rf(m + 4 + 4 * k); len += d[k] * d[k]; }
    len = sqrtf(len);
    const float reach = 12.f;
    if (len <= reach) return;
    float mv[3]; for (int k = 0; k < 3; k++) mv[k] = d[k] * (reach / len) - d[k];
    move_camera(cso, mv);
}
RAY64_API void ray64_rayman_set_position(int id, float x, float y, float z) {
    if (id != 0 || !g_ray64.alive) return;
    uint32_t so = ray64_main_actor(); if (!so) return;
    uint32_t m = ray64_r32(so + 0x20);
    // library (x, y up, z) -> game (x, -z, y). Rayman goes back to the anchor; the host position lands in off.
    const float g[3] = {x, -z, y};
    if (!g_ray64.have_anchor) { for (int k = 0; k < 3; k++) g_ray64.anchor[k] = ray64_rf(m + 4 + 4 * k); g_ray64.have_anchor = 1; }
    float d[3];
    for (int k = 0; k < 3; k++) { d[k] = g_ray64.anchor[k] - ray64_rf(m + 4 + 4 * k); g_ray64.off[k] = g[k] - g_ray64.anchor[k]; }
    uint32_t cso = ray64_r32(0x800E5FF8u);
    if (cso) move_camera(cso, d);
    move_object(so, d);
    ray64_collision_moved();
}

// Rayman wanders off the anchor as he moves: once he is a few units away he, the camera and his fists are
// shifted back and the shift goes into off, so the host sees no jump and the game stays in its sectors.
static int is_fist(uint32_t so);
static int ok_ptr(uint32_t p);
static void rebase(void) {
    // Only in a host world (collision callbacks set): standing in Rayman 2's own level, he must stay where
    // its sectors and collision put him.
    if (!g_ray64.have_anchor || !g_ray64.col) return;
    uint32_t so = ray64_main_actor(); if (!so) return;
    uint32_t m = ray64_r32(so + 0x20); if (!m) return;
    float d[3], len2 = 0;
    for (int k = 0; k < 3; k++) { d[k] = g_ray64.anchor[k] - ray64_rf(m + 4 + 4 * k); len2 += d[k] * d[k]; }
    if (len2 < 4.0f * 4.0f) return;
    uint32_t cso = ray64_r32(0x800E5FF8u);
    g_move_tol = 1.5f;
    if (cso) move_camera(cso, d);
    move_object(so, d);
    uint32_t w = ray64_r32(0x800F5C40u);
    if (ok_ptr(w)) { int guard = 0;
        for (uint32_t c = ray64_r32(w + 8); ok_ptr(c) && guard < 600; c = ray64_r32(c + 0x14), guard++) if (is_fist(c)) move_object(c, d); }
    g_move_tol = 1e-3f;
    for (int k = 0; k < 3; k++) g_ray64.off[k] -= d[k];
    ray64_collision_moved();
}

// ---- attacks ---------------------------------------------------------------------------------------
static int ok_ptr(uint32_t p) { return p >= 0x80000000u && p < 0x80800000u; }
static int is_fist(uint32_t so) {
    if (ray64_r32(so) != 2) return 0;
    uint32_t pe = ray64_r32(so + 4); if (!ok_ptr(pe)) return 0;
    uint32_t sg = ray64_r32(pe + 4); if (!ok_ptr(sg)) return 0;
    return ray64_r32(sg + 4) >= 0x10000u && (ray64_r32(sg) & 0xFFFF) == 0x8005;   // always object, Rayman's shot family
}
int ray64_is_character_object(uint32_t so) { return so && (so == ray64_main_actor() || is_fist(so)); }
RAY64_API int ray64_get_attacks(int id, Ray64Attack* out, int max) {
    if (id != 0 || !g_ray64.alive || !out) return 0;
    uint32_t w = ray64_r32(0x800F5C40u); if (!ok_ptr(w)) return 0;
    int n = 0, guard = 0;
    for (uint32_t c = ray64_r32(w + 8); ok_ptr(c) && n < max && guard < 600; c = ray64_r32(c + 0x14), guard++) {
        if (!is_fist(c)) continue;
        uint32_t m = ray64_r32(c + 0x20); if (!ok_ptr(m)) continue;
        const float* o = g_ray64.off;
        out[n].position[0] = ray64_rf(m + 4) + o[0]; out[n].position[1] = ray64_rf(m + 0xC) + o[2]; out[n].position[2] = -(ray64_rf(m + 8) + o[1]);
        out[n].radius = 0.8f; out[n].handle = c; out[n].kind = RAY64_ATTACK_FIST; n++;
    }
    return n;
}
RAY64_API void ray64_attack_hit(int id, uint32_t handle) { (void)id; (void)handle; }
RAY64_API void ray64_rayman_set_health(int id, int hp) {
    if (id != 0 || !g_ray64.alive) return;
    uint32_t so = ray64_main_actor(); if (!so) return;
    uint32_t pe = ray64_r32(so + 4), sg = pe ? ray64_r32(pe + 4) : 0; if (!sg) return;
    int mx = ray64_r8(sg + 0x1E); if (hp < 0) hp = 0; if (hp > mx) hp = mx;
    ray64_w8(sg + 0x1D, (uint8_t)hp);
}
