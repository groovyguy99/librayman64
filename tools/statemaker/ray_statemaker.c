// Makes librayman64's state image from your own Rayman 2: The Great Escape (USA) ROM.
//
// Usage: ray_statemaker <ROM> <output state image> [max frames]
#include "sm.h"
#include "ray64_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// librayman64 replaces these functions with host versions; the state maker runs the game's own.
#define FORWARD(name) void ray64_orig_##name(uint8_t*, recomp_context*); \
    void name(uint8_t* rdram, recomp_context* ctx) { ray64_orig_##name(rdram, ctx); }
FORWARD(func_800A865C)
FORWARD(func_800AAA48)
FORWARD(func_80026C68)
FORWARD(func_800C3E7C)
FORWARD(func_800C3AB8)
FORWARD(func_800AD8D0)
FORWARD(func_80091CC4)
FORWARD(n_alSeqpSetVol)

// The game waits in a loop for its controller thread to finish a Controller Pak request. Each pass gives way to the
// other threads, as a console's interrupts would.
void ray64_orig_func_8008EF6C(uint8_t*, recomp_context*);
void func_8008EF6C(uint8_t* rdram, recomp_context* ctx) {
    ray64_orig_func_8008EF6C(rdram, ctx);
    if (ctx->r2 != 0) sm_spin_yield();
}

// Each frame the game waits for the controller thread to be idle (0x800CE2C4 == 0) with the controllers read
// (0x800EFE70 == 1). It is the same wait, giving way to the other threads on each pass.
void ray64_orig_func_8008FAF8(uint8_t*, recomp_context*);
void func_8008FAF8(uint8_t* rdram, recomp_context* ctx) {
    while (sm_r32(0x800CE2C4u) != 0 || sm_r32(0x800EFE70u) != 1) sm_spin_yield();
    ray64_orig_func_8008FAF8(rdram, ctx);
}

#define ADDR_MODE       0x800E5D40u
#define ADDR_LEVEL      0x800E5D44u
#define ADDR_NEXT_LEVEL 0x800E5D62u
#define ADDR_MAIN_ACTOR 0x800F6070u

static void level_name(uint32_t a, char* out) {
    for (int i = 0; i < 15; i++) out[i] = (char)sm_r8(a + i);
    out[15] = 0;
}

#define ADDR_POWERS     0x800C70B4u   // progress flags: all set gives every power (fist upgrades, helicopter)
#define ADDR_POWERS_END 0x800C7170u
#define MODE_PLAYING    9
#define TALK_FRAMES     2000           // frames of A presses through the learn level's opening talk

static int level_is(uint32_t a, const char* name) {
    for (int i = 0; name[i] || i == 0; i++) {
        if (sm_r8(a + i) != (uint8_t)name[i]) return 0;
        if (!name[i]) break;
    }
    return sm_r8(a + (uint32_t)strlen(name)) == 0;
}

// What r2mem.py's "go" did on the running game: name the next level and ask for a level change.
static void go_to_level(const char* name) {
    for (uint32_t i = 0; i < 20; i++) sm_w8(ADDR_NEXT_LEVEL + i, i < strlen(name) ? (uint8_t)name[i] : 0);
    sm_w8(ADDR_MODE + 3, 6);
}

int main(int argc, char** argv) {
    if (argc < 3) { fprintf(stderr, "usage: ray_statemaker <ROM> <output state image> [max frames]\n"); return 1; }
    int max_frames = argc > 3 ? atoi(argv[3]) : 12000;
    if (!sm_load(argv[1], "Rayman 2: The Great Escape (USA)", "NY2E")) return 1;
    if (!sm_rom_sha1_is("50558356b059ad3fbaf5fe95380512b9dceaaf52")) return 1;
    sm_func_table = (const SmFuncEntry*)ray64_func_table; sm_func_count = ray64_func_count;
    sm_idle_park_entry = 0x80000854u;   // the game's main thread
    sm_pak_present = 1;                 // the game saves only to a Controller Pak
    sm_ipl3(0x80000400u, 0x800000);
    sm_os_init();
    sm_os_boot(0x80000400u, 0x80400000u);
    int phase = 0, playing = 0, menu_frames = 0;
    for (int f = 0; f < max_frames; f++) {
        // A is pressed now and then through the boot screens (the Controller Pak notice and the menus).
        // Through the boot screens A is pressed now and then (the Controller Pak notice), and after that Start (the
        // title screen).
        g_sm.pad.buttons = 0;
        if (phase == 0 && (f % 60) < 8) g_sm.pad.buttons = 0x8000;
        if (phase == 0 && f > 600 && (f % 60) >= 30 && (f % 60) < 38) g_sm.pad.buttons = 0x1000;
        sm_os_retrace();
        int mode = sm_r8(ADDR_MODE + 3);
        // learn_10 opens with Murfy's talk, which A moves along. After that Rayman is left alone to stand.
        if (phase == 1 && playing > 0 && playing < TALK_FRAMES && playing % 50 == 25) g_sm.pad.buttons = 0x8000;
        // Starting a game from the menu clears the progress flags, and Rayman takes his powers from them as a level
        // loads. So once the first load is done the powers are given and the level is loaded again.
        if (phase == 1 && playing == TALK_FRAMES) {
            for (uint32_t x = ADDR_POWERS; x < ADDR_POWERS_END; x++) sm_w8(x, 0xFF);
            go_to_level("learn_10");
            phase = 3; playing = 0;
            sm_log("powers given at frame %d: loading learn_10 again", f);
        }
        if (phase == 3 && playing > 0 && playing < TALK_FRAMES && playing % 50 == 25) g_sm.pad.buttons = 0x8000;
        if (getenv("SM_LOG") && f % 60 == 0) {
            char lv[16], nx[16]; level_name(ADDR_LEVEL, lv); level_name(ADDR_NEXT_LEVEL, nx);
            sm_log("frame %d phase %d mode %02X level '%s' next '%s' actor %08X", f, phase, mode, lv, nx,
                   sm_r32(ADDR_MAIN_ACTOR));
        }
        if (phase == 0) {
            // In the main menu (reached with Start; without it the game shows its demos), change to the learn level.
            if (level_is(ADDR_LEVEL, "menu") && mode == MODE_PLAYING && ++menu_frames == 120) {
                go_to_level("learn_10");
                phase = 1;
                sm_log("main menu at frame %d: going to learn_10", f);
            }
        } else {
            if (level_is(ADDR_LEVEL, "learn_10") && mode == MODE_PLAYING && sm_r32(ADDR_MAIN_ACTOR)) ++playing;
            else playing = 0;
            if (phase == 3 && playing == TALK_FRAMES + 300) {
                sm_log("Rayman is standing in learn_10 at frame %d", f);
                if (getenv("SM_NOSAVE")) return 0;
                return sm_save_native(argv[2], 0x800000) ? 0 : 1;
            }
        }
    }
    sm_log("Rayman did not reach learn_10 in %d frames", max_frames);
    sm_debug_threads();
    return 1;
}
