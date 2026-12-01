// librayman64 core: state image, ROM, call helpers, global init and the per-frame driver.
//
// Like libjim64, librayman64 does not boot the game. It resumes from a state image taken between two
// frames of the real game (an 8 MB RDRAM dump in the recomp's word-native layout, tools/r2mem.py dump)
// and calls the game's own per-frame code directly on a single thread.
#include "ray64_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

Ray64Global g_ray64;

void ray64_log(const char* fmt, ...) {
    char buf[1024];
    va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    if (g_ray64.log) g_ray64.log(buf); else { fputs(buf, stderr); fputc('\n', stderr); }
}

#define RD (g_ray64.rdram)
uint32_t ray64_r32(uint32_t a) { return *(uint32_t*)(RD + (a & 0xFFFFFC)); }
void ray64_w32(uint32_t a, uint32_t v) { *(uint32_t*)(RD + (a & 0xFFFFFC)) = v; }
float ray64_rf(uint32_t a) { float f; memcpy(&f, RD + (a & 0xFFFFFC), 4); return f; }
void ray64_wf(uint32_t a, float f) { memcpy(RD + (a & 0xFFFFFC), &f, 4); }
uint16_t ray64_r16(uint32_t a) { return *(uint16_t*)(RD + ((a ^ 2) & 0xFFFFFE)); }
void ray64_w16(uint32_t a, uint16_t v) { *(uint16_t*)(RD + ((a ^ 2) & 0xFFFFFE)) = v; }
uint8_t ray64_r8(uint32_t a) { return RD[(a ^ 3) & 0xFFFFFF]; }
void ray64_w8(uint32_t a, uint8_t v) { RD[(a ^ 3) & 0xFFFFFF] = v; }

recomp_func_t* get_function(int32_t vram);

static int g_depth;
void ray64_call_args(uint32_t vram, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {
    recomp_context* ctx = &g_ray64.ctx;
    gpr sp = ctx->r29, ra = ctx->r31;
    if (g_depth == 0) ctx->r29 = (gpr)(int32_t)RAY64_STACK_TOP;
    else ctx->r29 = (gpr)(int32_t)(((uint32_t)ctx->r29 - 0x40) & ~7u);
    ctx->r4 = (gpr)(int32_t)a0; ctx->r5 = (gpr)(int32_t)a1; ctx->r6 = (gpr)(int32_t)a2; ctx->r7 = (gpr)(int32_t)a3;
    ctx->r31 = 0;
    g_depth++;
    get_function((int32_t)vram)(g_ray64.rdram, ctx);
    g_depth--;
    if (g_depth) { ctx->r29 = sp; ctx->r31 = ra; }
}
void ray64_call(uint32_t vram) { ray64_call_args(vram, 0, 0, 0, 0); }

static void ctx_reset(void) {
    memset(&g_ray64.ctx, 0, sizeof g_ray64.ctx);
    g_ray64.ctx.f_odd = &g_ray64.ctx.f0.u32h;
    g_ray64.ctx.status_reg = 0x3400FF01;
    g_ray64.ctx.mips3_float_mode = 0;
}

static int load_rom(const uint8_t* rom, size_t size) {
    if (size < 0x1000000) { ray64_log("rom too small"); return 0; }
    g_ray64.rom = (uint8_t*)malloc(size); g_ray64.rom_size = (uint32_t)size;
    uint32_t magic = (uint32_t)rom[0] << 24 | rom[1] << 16 | rom[2] << 8 | rom[3];
    for (size_t i = 0; i < size; i += 4) {
        uint8_t* o = g_ray64.rom + i; const uint8_t* s = rom + i;
        if (magic == 0x80371240) { o[0] = s[0]; o[1] = s[1]; o[2] = s[2]; o[3] = s[3]; }
        else if (magic == 0x37804012) { o[0] = s[1]; o[1] = s[0]; o[2] = s[3]; o[3] = s[2]; }
        else if (magic == 0x40123780) { o[0] = s[3]; o[1] = s[2]; o[2] = s[1]; o[3] = s[0]; }
        else { ray64_log("unknown rom format"); return 0; }
    }
    if (memcmp(g_ray64.rom + 0x20, "Rayman 2", 8) && memcmp(g_ray64.rom + 0x20, "RAYMAN 2", 8))
        ray64_log("warning: rom title is not Rayman 2 (%.20s)", g_ray64.rom + 0x20);
    return 1;
}

RAY64_API void ray64_register_debug_print_function(Ray64DebugPrintFunc f) { g_ray64.log = f; }
// The callbacks are copied: the host may pass a temporary struct.
static Ray64Collision g_col_copy;
RAY64_API void ray64_set_collision(const Ray64Collision* col, void* user) {
    if (col) { g_col_copy = *col; g_ray64.col = &g_col_copy; } else g_ray64.col = 0;
    g_ray64.col_user = user;
}

void ray64_engine_init(void);
void ray64_render_init(uint8_t* texture_out);
void ray64_collision_init(void);

RAY64_API int ray64_global_init(const uint8_t* rom, size_t rom_size, const uint8_t* state, size_t state_size,
                                uint8_t* texture_out) {
    if (g_ray64.initialized) ray64_global_terminate();
    if (state_size != RAY64_GAME_RAM_SIZE) { ray64_log("state image must be 8 MB (got %zu)", state_size); return 0; }
    if (!load_rom(rom, rom_size)) return 0;
    g_ray64.rdram = (uint8_t*)calloc(1, RAY64_RDRAM_SIZE);
    memcpy(g_ray64.rdram, state, RAY64_GAME_RAM_SIZE);
    g_ray64.state_copy = (uint8_t*)malloc(RAY64_GAME_RAM_SIZE);
    memcpy(g_ray64.state_copy, state, RAY64_GAME_RAM_SIZE);
    ctx_reset();
    g_ray64.initialized = 1;
    ray64_engine_init();
    ray64_render_init(texture_out);
    ray64_collision_init();
    { void ray64_audio_init(void); ray64_audio_init(); }
    return 1;
}

RAY64_API void ray64_global_terminate(void) {
    free(g_ray64.rdram); free(g_ray64.rom); free(g_ray64.state_copy);
    Ray64DebugPrintFunc log = g_ray64.log;
    memset(&g_ray64, 0, sizeof g_ray64);
    g_ray64.log = log;
}
