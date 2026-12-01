// librayman64 audio: runs Rayman 2's own sound engine (its sound player + libultra synthesizer, then the audio
// microcode aspMain recompiled by RSPRecomp) and hands out interleaved stereo s16 PCM, the way libsm64's
// sm64_audio_tick does. Rayman's sounds are triggered by the game code itself.
//
// The game's audio frame (func_800AEEF8, normally run by the scheduler thread each retrace):
//   800AEE00  osAiGetLength -> samples to make (*0x800C9688), osAiSetNextBuffer(previous finished buffer)
//   800AEC88  alAudioFrame in 160-sample chunks; each chunk is an audio task queued at *0x800DF1E4
// The scheduler then starts the head task (func_800AEB04: OSTask at 0x800CF920 -> osSpTaskLoad/StartGo) and,
// when the RSP is done, retires it (func_800AEA20, which also doubles the last chunk's samples).
#include "ray64_internal.h"
#include <string.h>
#include "funcs.h"

int ray64_rsp_run_audio(uint8_t* rdram, const uint32_t* task);
void ray64_rsp_init(void);

#define FN_AUDIO_FRAME   0x800AEEF8u
#define FN_TASK_START    0x800AEB04u
#define FN_TASK_DONE     0x800AEA20u
#define ADDR_TASK_HEAD   0x800DF1E4u
#define ADDR_AUDIO_ON    0x800C9660u

static float g_volume = 1.0f;
static float g_music = 0.0f;               // level music is not part of the character: off unless asked for

// Music: sequence players of the game's music objects (array *0x800CA160, count *0x800E5C88, 0xB4 each,
// seqp at +0x28). Every volume the game sets goes through n_alSeqpSetVol and is scaled here.
#define ADDR_MUSIC_OBJS  0x800CA160u
#define ADDR_MUSIC_COUNT 0x800E5C88u
void ray64_orig_n_alSeqpSetVol(uint8_t* rdram, recomp_context* ctx);
static int16_t g_seq_vol[8]; static uint32_t g_seq_ptr[8];
RECOMP_FUNC void n_alSeqpSetVol(uint8_t* rdram, recomp_context* ctx) {
    uint32_t seqp = (uint32_t)ctx->r4; int16_t v = (int16_t)ctx->r5;
    for (int i = 0; i < 8; i++) if (g_seq_ptr[i] == seqp || !g_seq_ptr[i]) { g_seq_ptr[i] = seqp; g_seq_vol[i] = v; break; }
    ctx->r5 = (gpr)(int32_t)(int16_t)(v * g_music);
    ray64_orig_n_alSeqpSetVol(rdram, ctx);
}

// Sound requests (func_800AD8D0, Rayman 2's SND request: a0 = the object the sound belongs to, or -1 for
// global sounds). Only Rayman and his fist shots are part of the character; level ambience (waterfalls,
// birds, wind, other actors) is refused like a request the engine could not serve (-1).
void ray64_orig_func_800AD8D0(uint8_t* rdram, recomp_context* ctx);
int ray64_is_character_object(uint32_t so);
int g_ray64_all_sounds = 0;
RECOMP_FUNC void func_800AD8D0(uint8_t* rdram, recomp_context* ctx) {
    if (!g_ray64_all_sounds && !ray64_is_character_object((uint32_t)ctx->r4)) { ctx->r2 = (gpr)-1; return; }
    ray64_orig_func_800AD8D0(rdram, ctx);
}
RAY64_API void ray64_set_ambience(int on) { g_ray64_all_sounds = on != 0; }
static int g_music_dirty = 1;
static void apply_music_volume(void) {
    uint32_t objs = ray64_r32(ADDR_MUSIC_OBJS), n = ray64_r32(ADDR_MUSIC_COUNT);
    if (!objs || n > 8) return;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t seqp = ray64_r32(objs + i * 0xB4 + 0x28);
        if (seqp < 0x80000000u || seqp >= 0x80800000u) continue;
        int16_t v = 0x7FFF;
        for (int k = 0; k < 8; k++) if (g_seq_ptr[k] == seqp) v = g_seq_vol[k];
        ray64_call_args(0x80004DF0u, seqp, (uint32_t)(int32_t)v, 0, 0);   // through the hook above
    }
}
RAY64_API void ray64_set_music_volume(float v) { g_music = v < 0 ? 0 : v > 1 ? 1 : v; g_music_dirty = 1; }
static uint32_t g_ai_buf, g_ai_len;      // what the game handed osAiSetNextBuffer this frame
static uint32_t g_queued_bytes;
static int g_ticks_without_audio;
uint32_t g_ray64_ai_freq = 22050;

// ---- libultra hooks (called from ray64_runtime.c) ---------------------------------------------------
void ray64_audio_sp_task(uint32_t task_addr) {
    uint32_t t[16];
    for (int i = 0; i < 16; i++) t[i] = ray64_r32(task_addr + i * 4);
    if (t[0] != 2) return;                       // M_AUDTASK only; graphics are the host's business
    t[4] |= 0x80000000u;                         // ucode text (virtual)
    t[6] |= 0x80000000u;                         // ucode data
    t[12] &= 0x1FFFFFFFu;                        // command list (physical)
    ray64_rsp_run_audio(g_ray64.rdram, t);
}
void ray64_audio_ai_buffer(uint32_t addr, uint32_t len) { g_ai_buf = addr | 0x80000000u; g_ai_len = len; }
uint32_t ray64_audio_ai_length(void) { return g_queued_bytes; }

void ray64_audio_init(void) { ray64_rsp_init(); g_ticks_without_audio = 0; }

static uint32_t run_frame(void) {
    if (!ray64_r32(ADDR_AUDIO_ON)) return 0;
    g_ai_len = 0;
    if (g_music_dirty) { apply_music_volume(); g_music_dirty = 0; }
    ray64_call(FN_AUDIO_FRAME);
    for (int guard = 0; guard < 64 && ray64_r32(ADDR_TASK_HEAD); guard++) {
        ray64_call(FN_TASK_START);              // -> osSpTaskLoad -> ray64_audio_sp_task (runs it now)
        ray64_call(FN_TASK_DONE);
    }
    return g_ai_len / 4;
}

// The game queues sound calls in a fixed array that only an audio frame empties; when the host never asks for
// audio, librayman64 runs the audio frames itself (output dropped) so it cannot overflow.
// Sounds already playing in the state image (looping waterfalls, wind, birds) or requested by other paths:
// every tick, each entry of the engine's playing-sound list (*0x800CF8F0, next at +0x2C, object at +0, voice at
// +0x10, active flag +0x18) that is not Rayman's is stopped and unlinked, as the game's own stop functions do
// (func_800ACC74: func_800B50B4(voice), func_800AC5D8(entry)).
static void stop_foreign_sounds(void) {
    if (g_ray64_all_sounds) return;
    uint32_t e = ray64_r32(0x800CF8F0u);
    for (int guard = 0; e >= 0x80000000u && e < 0x80800000u && guard < 256; guard++) {
        uint32_t next = ray64_r32(e + 0x2C), obj = ray64_r32(e);
        if (!ray64_is_character_object(obj)) {
            if (ray64_r32(e + 0x18)) ray64_call_args(0x800B50B4u, ray64_r32(e + 0x10), 0, 0, 0);
            ray64_call_args(0x800AC5D8u, e, 0, 0, 0);
        }
        e = next;
    }
}
void ray64_audio_after_game_tick(void) {
    stop_foreign_sounds();
    if (++g_ticks_without_audio > 2) { g_queued_bytes = 0; run_frame(); }
}

RAY64_API uint32_t ray64_audio_tick(uint32_t num_queued_samples, uint32_t num_desired_samples, int16_t* out) {
    (void)num_desired_samples;
    if (!g_ray64.alive || !out) return 0;
    g_ticks_without_audio = 0;
    g_queued_bytes = num_queued_samples * 4;
    uint32_t n = run_frame();
    if (n > 4096) n = 4096;
    for (uint32_t i = 0; i < n * 2; i++) {
        float v = (int16_t)ray64_r16(g_ai_buf + i * 2) * g_volume;
        out[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    return n;
}
RAY64_API void ray64_set_volume(float v) { g_volume = v < 0 ? 0 : v > 4 ? 4 : v; }   // above 1 amplifies (clipped)
RAY64_API uint32_t ray64_audio_sample_rate(void) { return g_ray64_ai_freq; }

// Two waits of the game's boot and frame loop. The library never runs them; the state maker gives way to the
// other threads inside them (tools/statemaker/ray_statemaker.c).
void ray64_orig_func_8008EF6C(uint8_t* rdram, recomp_context* ctx);
RECOMP_FUNC void func_8008EF6C(uint8_t* rdram, recomp_context* ctx) { ray64_orig_func_8008EF6C(rdram, ctx); }
void ray64_orig_func_8008FAF8(uint8_t* rdram, recomp_context* ctx);
RECOMP_FUNC void func_8008FAF8(uint8_t* rdram, recomp_context* ctx) { ray64_orig_func_8008FAF8(rdram, ctx); }
