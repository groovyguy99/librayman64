#pragma once
#include "recomp.h"
#include "../include/libray64.h"
#include <stdint.h>
#include <stddef.h>

// Rayman 2 uses the whole 8 MB Expansion Pak RDRAM, so librayman64 gives the recompiled code a 16 MB
// RDRAM and keeps its own private area (PI handle, stack, scratch, display lists) above 0x80800000.
#define RAY64_RDRAM_SIZE    0x1000000u
#define RAY64_GAME_RAM_SIZE 0x800000u
#define RAY64_PIHANDLE_ADDR 0x80800000u
#define RAY64_ADDR_SCRATCH  0x80800200u
#define RAY64_ADDR_DL       0x80810000u   // private display list buffer (render)
#define RAY64_FRAMEBUFFER   0x80C00000u
#define RAY64_STACK_TOP     0x80FFFF00u

typedef struct { uint32_t vram; recomp_func_t* func; } Ray64FuncEntry;
extern const Ray64FuncEntry ray64_func_table[];
extern const size_t ray64_func_count;
void ray64_missing_function(uint8_t* rdram, recomp_context* ctx);

typedef struct {
    uint16_t buttons; int8_t stick_x, stick_y;
} Ray64Pad;

typedef struct {
    uint8_t* rdram;                    // recomp layout (native-endian words), 16 MB
    uint8_t* rom; uint32_t rom_size;   // big-endian z64
    recomp_context ctx;
    Ray64Pad pad;
    const Ray64Collision* col;
    void* col_user;
    Ray64DebugPrintFunc log;
    int initialized;
    uint8_t* state_copy;               // pristine state image (recomp layout, 8 MB)
    int alive;
    // Virtual origin (game coordinates): Rayman runs inside Rayman 2's own level near anchor, where its
    // sectors keep drawing and updating him; the host's world position is internal + off.
    float off[3], anchor[3]; int have_anchor;
    uint32_t frame;
} Ray64Global;
extern Ray64Global g_ray64;

void ray64_log(const char* fmt, ...);
int ray64_mq_send(uint8_t* rdram, uint32_t mq, uint32_t msg);
void ray64_call(uint32_t vram);
void ray64_call_args(uint32_t vram, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3);

uint32_t ray64_r32(uint32_t a); void ray64_w32(uint32_t a, uint32_t v);
float ray64_rf(uint32_t a); void ray64_wf(uint32_t a, float f);
static inline uint32_t ray64_fbits(float f) { union { float f; uint32_t u; } v; v.f = f; return v.u; }
uint16_t ray64_r16(uint32_t a); void ray64_w16(uint32_t a, uint16_t v);
uint8_t ray64_r8(uint32_t a); void ray64_w8(uint32_t a, uint8_t v);
