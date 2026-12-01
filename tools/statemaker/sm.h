// State maker: boots a recompiled N64 game from its ROM on the host and saves its RDRAM as a state image.
#pragma once
#include "recomp.h"
#include <stdint.h>
#include <stddef.h>

// The game may use all 8 MB, so the OS layer keeps its own things above that. The recompiled code gets
// 16 MB of RDRAM.
#define SM_RDRAM_SIZE      0x1000000u
#define SM_PIHANDLE_ADDR   0x80800000u
#define SM_BOOT_THREAD     0x80800100u

typedef struct { uint32_t vram; recomp_func_t* func; } SmFuncEntry;
extern const SmFuncEntry* sm_func_table;
extern size_t sm_func_count;
// When set, the OS layer looks functions up here instead of in sm_func_table (games with overlays).
extern recomp_func_t* (*sm_lookup)(uint32_t vram);
// When set, the idle thread (priority 0) is parked once it starts the thread with this entry point.
extern uint32_t sm_idle_park_entry;
// When set, port 1 reports a Controller Pak (an empty one kept in memory).
extern int sm_pak_present;

typedef struct { uint16_t buttons; int8_t stick_x, stick_y; } SmPad;
typedef struct {
    uint8_t* rdram;                    // recomp layout (native-endian words)
    uint8_t* rom; uint32_t rom_size;   // big-endian z64
    SmPad pad;
    uint32_t frame;                    // vertical retraces delivered
    uint64_t count;                    // fake CP0 Count (46.875 MHz)
    uint32_t gfx_tasks;                // graphics tasks the game has sent
} SmGlobal;
extern SmGlobal g_sm;

void sm_log(const char* fmt, ...);
void sm_os_init(void);
void sm_os_boot(uint32_t entry, uint32_t sp);  // runs the game's entry on the first game thread
void sm_os_retrace(void);                      // one vertical retrace: VI event, timers, run threads until idle
void sm_os_run(void);
int sm_mq_send(uint32_t mq, uint32_t msg);
uint32_t sm_current_thread(void);
void sm_spin_yield(void);
void sm_spin_at(uint32_t where);
void sm_debug_threads(void);

// Shared helpers (sm_main.c)
int sm_rom_sha1_is(const char* hex);   // checks the loaded ROM's SHA-1 (lower-case hex); logs and returns 0 if it differs
int sm_load(const char* rom_path, const char* name, const char* code4);   // reads + byte-swaps the ROM, allocates RDRAM
void sm_ipl3(uint32_t entry, uint32_t mem_size);                         // what the boot code leaves in memory
uint32_t sm_r32(uint32_t a); void sm_w32(uint32_t a, uint32_t v);
uint16_t sm_r16(uint32_t a); uint8_t sm_r8(uint32_t a);
void sm_w8(uint32_t a, uint8_t v); void sm_w16(uint32_t a, uint16_t v);
int sm_save(const char* path, uint32_t keep_below);                     // N64 byte order; zero above keep_below
int sm_save_native(const char* path, uint32_t size);                     // the recompiled code's own layout
