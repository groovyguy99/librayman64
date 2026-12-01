// librayman64 engine driver: one game frame per tick on a single thread.
//
// The game's main loop (func_80026B08) calls func_80026A8C once a frame while the level plays. That
// calls four callbacks stored at 0x800C6DB0..BC: input (80029658 -> IPT read 80082E5C), the engine
// frame (80027718: every object's brain/dynamics/anim through 80026C68), and the display build
// (80027B98). The controller thread and the VI are not run; their results are written straight into
// RAM before each frame (pad at 0x800CF590, the "controllers read" flags the frame waits on, the
// retrace counter).
#include "ray64_internal.h"
#include <string.h>

#define ADDR_PAD_RAW        0x800CF590u  // OSContPad[4] the controller thread fills
#define ADDR_VI_COUNT       0x800C8C3Cu
#define ADDR_CONT_BUSY      0x800CE2C4u  // 0 = controller thread idle
#define ADDR_CONT_DONE      0x800EFE70u  // 1 = controllers read this frame
#define ADDR_CONT_STATE     0x800C8D10u
#define ADDR_MODE           0x800E5D40u
#define ADDR_MAIN_ACTOR_SO  0x800F6070u
#define FN_FRAME            0x80026A8Cu

void ray64_engine_init(void) {
    ray64_log("librayman64: level %.12s mode %u main actor %08X", "", ray64_r32(ADDR_MODE),
              ray64_r32(ADDR_MAIN_ACTOR_SO));
}

static void write_pad(void) {
    const Ray64Pad* p = &g_ray64.pad;
    for (int port = 0; port < 4; port++) {
        uint32_t a = ADDR_PAD_RAW + port * 6;
        ray64_w16(a, port ? 0 : p->buttons);
        ray64_w8(a + 2, port ? 0 : (uint8_t)p->stick_x);
        ray64_w8(a + 3, port ? 0 : (uint8_t)p->stick_y);
        ray64_w8(a + 4, port ? 8 : 0);
        ray64_w8(a + 5, 0);
    }
}

void ray64_runtime_advance_frame(void);
// Material variant selector (byte 0x800C8DB2): materials that list several textures without animation timing
// draw entry [selector]. Rayman 2 sets it through func_80091CC4 (selector = a1 - 1) when Rayman has the Golden
// Fist power: his gloves (and fist) switch from white to gold. The library keeps the regular white gloves
// unless the host turns the golden look on with ray64_set_golden_fist.
#define ADDR_MATERIAL_VARIANT 0x800C8DB2u
static int g_golden_fist = 0;
void ray64_orig_func_80091CC4(uint8_t* rdram, recomp_context* ctx);
RECOMP_FUNC void func_80091CC4(uint8_t* rdram, recomp_context* ctx) {
    ray64_orig_func_80091CC4(rdram, ctx);
    if (!g_golden_fist) ray64_w8(ADDR_MATERIAL_VARIANT, 0);
}
RAY64_API void ray64_set_golden_fist(int on) { g_golden_fist = on != 0; ray64_w8(ADDR_MATERIAL_VARIANT, on ? 1 : 0); }
void ray64_engine_frame(void) {
    if (!g_golden_fist) ray64_w8(ADDR_MATERIAL_VARIANT, 0);
    ray64_runtime_advance_frame();
    write_pad();
    ray64_w32(ADDR_CONT_BUSY, 0);
    ray64_w32(ADDR_CONT_DONE, 1);
    ray64_w8(ADDR_CONT_STATE, 0);
    ray64_w32(ADDR_VI_COUNT, ray64_r32(ADDR_VI_COUNT) + 2);
    ray64_call(FN_FRAME);
    g_ray64.frame++;
}

uint32_t ray64_main_actor(void) { return ray64_r32(ADDR_MAIN_ACTOR_SO); }

// ---- per-object update wrapper ---------------------------------------------------------------------
void ray64_orig_func_80026C68(uint8_t* rdram, recomp_context* ctx);
uint32_t g_ray64_cur_so;      // superobject being updated (for tracing)
int g_ray64_trace_only_main;  // trace: count only inside the main actor's update
int g_ray64_trace_enabled = 1;
RECOMP_FUNC void func_80026C68(uint8_t* rdram, recomp_context* ctx) {
    uint32_t so = (uint32_t)ctx->r4, prev = g_ray64_cur_so;
    // Rayman 2's own level characters (purple lums, rings, enemies of the saved level) have no place in a
    // host game, and Rayman reacts to them: a lum hanging above the start point caught him on every
    // standing jump. Park them far below the level and stop updating them. Rayman (model 0x8001), the
    // engine's standard objects (0x8000 and up) and always objects (fists, effects) keep running.
    if (so >= 0x80000000u && so < 0x80800000u && ray64_r32(so) == 2 && !getenv("RAY64_KEEP_LEVEL")) {
        const uint32_t pe = ray64_r32(so + 4), sg = pe >= 0x80000000u && pe < 0x80800000u ? ray64_r32(pe + 4) : 0;
        const uint32_t model = sg >= 0x80000000u && sg < 0x80800000u ? ray64_r32(sg + 4) : 0x8000;
        if (model < 0x8000u) {
            const uint32_t m = ray64_r32(so + 0x20);
            if (m >= 0x80000000u && m < 0x80800000u) ray64_wf(m + 12, -100000.f);
            return;
        }
    }
    g_ray64_cur_so = so;
    ray64_orig_func_80026C68(rdram, ctx);
    g_ray64_cur_so = prev;
}
